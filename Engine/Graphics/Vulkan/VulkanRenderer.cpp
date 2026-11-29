#include "VulkanRenderer.hpp"
#include "Core/Log.hpp"
#include "Core/SystemRegistry.hpp"
#include "Debug/DebugConsole.hpp"
#include "Debug/ImGuiTools.hpp"
#include "Graphics/DebugOverlay.hpp"
#include "Input/IInputSystem.hpp"
#include "Graphics/Scene.hpp"
#include "Platform/IPlatform.hpp"
#include "Platform/SDLPlatform.hpp"
#include "mesh_vert.hpp"
#include "mesh_frag.hpp"
#include "scene_depth_vert.hpp"
#include "ssao_vert.hpp"
#include "ssao_frag.hpp"
#include "ssao_filter_frag.hpp"
#include "ssr_vert.hpp"
#include "ssr_frag.hpp"
#include "shadow_vert.hpp"
#include "point_shadow_vert.hpp"
#include "light_marker_vert.hpp"
#include "light_marker_frag.hpp"
#include "skybox_vert.hpp"
#include "skybox_frag.hpp"
#include "fullscreen_vert.hpp"
#include "bloom_extract_frag.hpp"
#include "bloom_blur_frag.hpp"
#include "bloom_composite_frag.hpp"
#include "exposure_meter_frag.hpp"
#include "ibl_prefilter_frag.hpp"
#include "debug_overlay_vert.hpp"
#include "debug_overlay_frag.hpp"
#include <imgui.h>
#include <array>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <cstring>
#include <string>
#include <utility>

namespace Eugenix
{
    namespace
    {
        constexpr auto SceneColorFormat = RHI::Format::RGBA16_Float;
        constexpr auto ReflectionDataFormat = RHI::Format::RGBA16_Float;
        constexpr auto AmbientVisibilityFormat = RHI::Format::R8_UNorm;
        // Совпадает с размером восьми слоёв, заданным в ibl_atlas.glsl.
        constexpr RHI::Extent2D EnvironmentAtlasExtent{258, 130 * 8};
        constexpr auto ExposureMeterFormat = RHI::Format::RGBA8_UNorm;
        constexpr RHI::Extent2D ExposureMeterExtent{32, 18};
        constexpr std::uint64_t ExposureMeterBytes =
            ExposureMeterExtent.width * ExposureMeterExtent.height * 4;
        constexpr float ExposureLimitEv = 4.0f;

        constexpr RHI::Extent2D DirectionalShadowExtent{2048, 2048};
        constexpr RHI::Extent2D PointShadowGrid{3, 2};
        constexpr RHI::Extent2D PointShadowFaceExtent{512, 512};
        constexpr RHI::Extent2D PointShadowExtent{
            .width = PointShadowGrid.width * PointShadowFaceExtent.width,
            .height = PointShadowGrid.height * PointShadowFaceExtent.height};

        // В std140 столбец mat4 и вектор vec4 занимают по 16 байт.
        struct alignas(16) SceneUniforms
        {
            std::array<float, 16> model;
            std::array<float, 16> view;
            std::array<float, 16> projection;
            std::array<float, 16> lightViewProjection;
            std::array<float, 4> lightDirection;
            std::array<float, 4> surface; // Оттенок RGB и масштаб UV.
            std::array<float, 4> pointLightPositionRange;
            std::array<float, 4> pointLightColorIntensity;
        };

        static_assert(offsetof(SceneUniforms, view) == 64);
        static_assert(offsetof(SceneUniforms, projection) == 128);
        static_assert(offsetof(SceneUniforms, lightViewProjection) == 192);
        static_assert(offsetof(SceneUniforms, lightDirection) == 256);
        static_assert(offsetof(SceneUniforms, surface) == 272);
        static_assert(offsetof(SceneUniforms, pointLightPositionRange) == 288);
        static_assert(offsetof(SceneUniforms, pointLightColorIntensity) == 304);
        static_assert(sizeof(SceneUniforms) == 320);

        struct alignas(16) LightMarkerUniforms
        {
            std::array<float, 16> view;
            std::array<float, 16> projection;
            std::array<float, 4> pointLightPositionRange;
            std::array<float, 4> pointLightColorIntensity;
        };

        static_assert(offsetof(LightMarkerUniforms, pointLightPositionRange) == 128);
        static_assert(offsetof(LightMarkerUniforms, pointLightColorIntensity) == 144);
        static_assert(sizeof(LightMarkerUniforms) == 160);

        struct alignas(16) CameraUniforms
        {
            std::array<float, 16> view;
            std::array<float, 16> projection;
        };

        static_assert(offsetof(CameraUniforms, projection) == 64);
        static_assert(sizeof(CameraUniforms) == 128);

        std::array<float, 4> WithW(const std::array<float, 3>& xyz, float w)
        {
            return {xyz[0], xyz[1], xyz[2], w};
        }

        std::uint16_t PackRadiance(float value)
        {
            if (!std::isfinite(value) || value < 0.0f)
                throw std::invalid_argument("Environment radiance must be finite and nonnegative");
            value = std::min(value, 65504.0f);
            // У RGBA16F пять битов порядка и десять явных битов мантиссы.
            if (value < 0x1p-14f)
                return static_cast<std::uint16_t>(std::lround(std::ldexp(value, 24)));
            int exponent = 0;
            const float fraction = std::frexp(value, &exponent);
            const auto mantissa = std::lround((2.0f * fraction - 1.0f) * 1024.0f);
            return static_cast<std::uint16_t>(((exponent + 14) << 10) + mantissa);
        }

        template <class T> void WriteUniform(RHI::Buffer& buffer, const T& data)
        {
            std::memcpy(buffer.Map(), &data, sizeof(data));
            buffer.Flush(0, sizeof(data));
            buffer.Unmap();
        }

        SceneUniforms MakeSceneUniforms(const RenderInstance& instance, const SceneFrame& scene)
        {
            const auto& transform = instance.transform;
            const float cx = std::cos(transform.pitch);
            const float sx = std::sin(transform.pitch);
            const float cy = std::cos(transform.yaw);
            const float sy = std::sin(transform.yaw);
            const auto& [scaleX, scaleY, scaleZ] = transform.scale;
            std::array<float, 16> model{cy * scaleX,
                                        0,
                                        -sy * scaleX,
                                        0,
                                        sy * sx * scaleY,
                                        cx * scaleY,
                                        cy * sx * scaleY,
                                        0,
                                        sy * cx * scaleZ,
                                        -sx * scaleZ,
                                        cy * cx * scaleZ,
                                        0,
                                        transform.position[0],
                                        transform.position[1],
                                        transform.position[2],
                                        1};
            if (instance.nodeMatrix)
            {
                // Сначала применяем матрицу узла glTF, затем размещение в сцене.
                std::array<float, 16> composed{};
                for (std::size_t column = 0; column < 4; ++column)
                    for (std::size_t row = 0; row < 4; ++row)
                        for (std::size_t k = 0; k < 4; ++k)
                            composed[column * 4 + row] +=
                                model[k * 4 + row] * (*instance.nodeMatrix)[column * 4 + k];
                model = composed;
            }
            return {
                model,
                scene.camera.view,
                scene.camera.projection,
                scene.directionalLight.viewProjection,
                WithW(scene.directionalLight.direction, scene.directionalLight.intensity),
                WithW(instance.tint, instance.uvScale),
                WithW(scene.pointLight.position, scene.pointLight.range),
                WithW(scene.pointLight.color, scene.pointLight.intensity),
            };
        }

        RHI::GraphicsPipelineDesc MakeMeshPipelineDesc(RHI::Shader& vertex,
                                                       RHI::Shader& fragment,
                                                       RHI::Format format,
                                                       RHI::BindingLayout& material,
                                                       RHI::BindingLayout& object,
                                                       RHI::BindingLayout& shadows,
                                                       RHI::BindingLayout& environment)
        {
            RHI::GraphicsPipelineDesc desc;
            desc.vertexShader = &vertex;
            desc.fragmentShader = &fragment;
            desc.colorFormat = format;
            desc.depthFormat = RHI::Format::D32_Float;
            desc.depthCompare = RHI::DepthCompare::LessOrEqual;
            desc.depthWrite = false;
            desc.additionalColorFormats = {ReflectionDataFormat, ReflectionDataFormat};
            desc.vertexBindings = {{0, sizeof(MeshVertex), false}};
            desc.vertexAttributes = {
                {0, 0, RHI::Format::RGB32_Float, offsetof(MeshVertex, position)},
                {1, 0, RHI::Format::RGB32_Float, offsetof(MeshVertex, normal)},
                {2, 0, RHI::Format::RG32_Float, offsetof(MeshVertex, uv)},
                {3, 0, RHI::Format::RGBA32_Float, offsetof(MeshVertex, tangent)},
            };
            desc.bindingLayouts = {&material, &object, &shadows, &environment};
            return desc;
        }

        RHI::GraphicsPipelineDesc MakeDepthPipelineDesc(RHI::Shader& vertex,
                                                        RHI::BindingLayout& object)
        {
            RHI::GraphicsPipelineDesc desc;
            desc.vertexShader = &vertex;
            desc.depthFormat = RHI::Format::D32_Float;
            desc.vertexBindings = {{0, sizeof(MeshVertex), false}};
            desc.vertexAttributes = {
                {0, 0, RHI::Format::RGB32_Float, offsetof(MeshVertex, position)},
            };
            desc.bindingLayouts = {&object};
            return desc;
        }
    } // namespace

    bool VulkanRenderer::Initialize(SystemRegistry& systems)
    {
        auto* platform = dynamic_cast<SDLPlatform*>(&systems.Get<IPlatform>());
        if (!platform || !platform->GetWindow())
            throw std::runtime_error("Vulkan renderer requires an SDL window");
        auto* window = platform->GetWindow();
        windowTitle_ = SDL_GetWindowTitle(window);
        platform_ = platform;
        input_ = systems.TryGet<IInputSystem>();
        console_ = systems.TryGet<DebugConsole>();
        tools_ = systems.TryGet<ImGuiTools>();
        context_ = Vulkan::CreateContext(window);
        scene_ = &systems.Get<IScene>();
        textureLayout_ = context_.device->CreateBindingLayout({0});
        materialLayout_ = context_.device->CreateBindingLayout({.descriptorCount = 3});
        shadowLayout_ = context_.device->CreateBindingLayout({.descriptorCount = 2});
        objectLayout_ = context_.device->CreateBindingLayout(
            {.type = RHI::BindingType::UniformBuffer, .stage = RHI::ShaderStage::Vertex});
        texturePairLayout_ = context_.device->CreateBindingLayout({.descriptorCount = 2});
        reflectionLayout_ = context_.device->CreateBindingLayout({.descriptorCount = 5});
        exposureLayout_ = context_.device->CreateBindingLayout(
            {.type = RHI::BindingType::UniformBuffer, .stage = RHI::ShaderStage::Fragment});
        shadowSampler_ = context_.device->CreateSampler(
            {RHI::Filter::Nearest, RHI::Filter::Nearest, RHI::AddressMode::ClampToEdge});
        postSampler_ =
            context_.device->CreateSampler({.addressMode = RHI::AddressMode::ClampToEdge});
        const auto sceneDepthVertex =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::scene_depth_vert});
        sceneDepthPipeline_ = context_.device->CreateGraphicsPipeline(
            MakeDepthPipelineDesc(*sceneDepthVertex, *objectLayout_));
        const auto shadowShader =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::shadow_vert});
        shadowPipeline_ = context_.device->CreateGraphicsPipeline(
            MakeDepthPipelineDesc(*shadowShader, *objectLayout_));
        const auto pointShadowShader =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::point_shadow_vert});
        pointShadowPipeline_ = context_.device->CreateGraphicsPipeline(
            MakeDepthPipelineDesc(*pointShadowShader, *objectLayout_));

        const auto meshVertex =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::mesh_vert});
        const auto meshFragment =
            context_.device->CreateShader({RHI::ShaderStage::Fragment, Shaders::mesh_frag});
        scenePipeline_ =
            context_.device->CreateGraphicsPipeline(MakeMeshPipelineDesc(*meshVertex,
                                                                         *meshFragment,
                                                                         SceneColorFormat,
                                                                         *materialLayout_,
                                                                         *objectLayout_,
                                                                         *shadowLayout_,
                                                                         *texturePairLayout_));
        const auto markerVertex =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::light_marker_vert});
        const auto markerFragment =
            context_.device->CreateShader({RHI::ShaderStage::Fragment, Shaders::light_marker_frag});
        lightMarkerPipeline_ = context_.device->CreateGraphicsPipeline(
            {.vertexShader = markerVertex.get(),
             .fragmentShader = markerFragment.get(),
             .colorFormat = SceneColorFormat,
             .bindingLayouts = {objectLayout_.get()},
             .depthFormat = RHI::Format::D32_Float,
             .additionalColorFormats = {ReflectionDataFormat, ReflectionDataFormat}});

        const auto fullscreenVertex =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::fullscreen_vert});
        const auto makeFullscreenPipeline = [&](RHI::Shader& vertex,
                                                std::span<const std::uint32_t> bytecode,
                                                std::vector<RHI::BindingLayout*> layouts,
                                                RHI::Format format)
        {
            const auto fragment =
                context_.device->CreateShader({RHI::ShaderStage::Fragment, bytecode});
            return context_.device->CreateGraphicsPipeline({.vertexShader = &vertex,
                                                            .fragmentShader = fragment.get(),
                                                            .colorFormat = format,
                                                            .bindingLayouts = std::move(layouts)});
        };
        const auto ssaoVertex =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::ssao_vert});
        ssaoPipeline_ = makeFullscreenPipeline(*ssaoVertex,
                                               Shaders::ssao_frag,
                                               {textureLayout_.get(), objectLayout_.get()},
                                               AmbientVisibilityFormat);
        ssaoFilterPipeline_ =
            makeFullscreenPipeline(*ssaoVertex,
                                   Shaders::ssao_filter_frag,
                                   {texturePairLayout_.get(), objectLayout_.get()},
                                   AmbientVisibilityFormat);
        const auto ssrVertex =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::ssr_vert});
        ssrPipeline_ = makeFullscreenPipeline(*ssrVertex,
                                              Shaders::ssr_frag,
                                              {reflectionLayout_.get(), objectLayout_.get()},
                                              SceneColorFormat);
        bloomExtractPipeline_ =
            makeFullscreenPipeline(*fullscreenVertex,
                                   Shaders::bloom_extract_frag,
                                   {textureLayout_.get(), exposureLayout_.get()},
                                   SceneColorFormat);
        bloomBlurPipeline_ = makeFullscreenPipeline(
            *fullscreenVertex, Shaders::bloom_blur_frag, {textureLayout_.get()}, SceneColorFormat);
        exposureMeterPipeline_ = makeFullscreenPipeline(*fullscreenVertex,
                                                        Shaders::exposure_meter_frag,
                                                        {textureLayout_.get()},
                                                        ExposureMeterFormat);
        ReplaceSceneAssets(scene_->GetAssets());
        Log(LogLevel::Info, "Vulkan", "Renderer initialized");

        previousFrameTime_ = std::chrono::steady_clock::now();
        exposureEv_ = 0.0f;
        targetExposureEv_ = 0.0f;
        exposureDirection_ = 0;
        autoExposure_ = false;
        UpdateExposureTitle();
        return true;
    }

    void VulkanRenderer::UpdateExposureTitle() const
    {
        char suffix[48];
        const float displayedExposure = std::abs(exposureEv_) < 0.05f ? 0.0f : exposureEv_;
        SDL_snprintf(suffix,
                     sizeof(suffix),
                     " | Exposure %s %+.1f EV",
                     autoExposure_ ? "AUTO" : "MANUAL",
                     displayedExposure);
        const auto title = windowTitle_ + suffix;
        auto* window = platform_->GetWindow();
        if (title != SDL_GetWindowTitle(window))
            SDL_SetWindowTitle(window, title.c_str());
    }

    void VulkanRenderer::UpdateExposureControls(const InputFrame& input, float delta)
    {
        const bool modeChanged = input.WasPressed(InputAction::ToggleExposure);
        if (modeChanged)
        {
            autoExposure_ = !autoExposure_;
            targetExposureEv_ = exposureEv_;
            // Замеры предыдущего автоматического сеанса могли остаться в слотах кадров.
            for (auto& frame : frames_)
                frame.exposureSamplePending = false;
            UpdateExposureTitle();
        }
        if (autoExposure_ || modeChanged)
        {
            exposureDirection_ = 0;
            return;
        }

        const auto active = [&](InputAction action)
        { return input.IsHeld(action) || input.WasPressed(action); };
        const bool brighter = active(InputAction::IncreaseExposure);
        const bool darker = active(InputAction::DecreaseExposure);
        const int direction = static_cast<int>(brighter) - static_cast<int>(darker);
        const float previousExposure = exposureEv_;
        if (active(InputAction::ResetExposure))
            exposureEv_ = 0.0f;
        else if (direction != 0)
        {
            constexpr float tapStep = 1.0f / 3.0f;
            constexpr float evPerSecond = 1.0f;
            const float step = direction == exposureDirection_ ? evPerSecond * delta : tapStep;
            exposureEv_ =
                std::clamp(exposureEv_ + direction * step, -ExposureLimitEv, ExposureLimitEv);
        }
        exposureDirection_ = direction;
        if (exposureEv_ != previousExposure)
            UpdateExposureTitle();
    }

    void VulkanRenderer::UpdateAutoExposure(FrameResources& resources, float delta)
    {
        if (resources.exposureSamplePending)
        {
            // Слот уже дождался GPU в BeginFrame. Чтение замера не требует отдельного ожидания.
            auto& readback = *resources.exposureReadback;
            const auto* pixels = static_cast<const std::uint8_t*>(readback.Map());
            readback.Invalidate(0, ExposureMeterBytes);
            float weightedSum = 0.0f;
            float totalWeight = 0.0f;
            for (std::uint32_t y = 0; y < ExposureMeterExtent.height; ++y)
            {
                const float v = 2.0f * (y + 0.5f) / ExposureMeterExtent.height - 1.0f;
                for (std::uint32_t x = 0; x < ExposureMeterExtent.width; ++x)
                {
                    const auto offset = (y * ExposureMeterExtent.width + x) * 4;
                    const auto code = (std::uint32_t{pixels[offset]} << 8) | pixels[offset + 1];
                    // Шейдер хранит диапазон от −12 до +8 в двух первых каналах.
                    const float logLuminance = std::lerp(-12.0f, 8.0f, code / 65535.0f);
                    const float u = 2.0f * (x + 0.5f) / ExposureMeterExtent.width - 1.0f;
                    const float weight = 1.0f / (1.0f + 2.0f * (u * u + v * v));
                    weightedSum += logLuminance * weight;
                    totalWeight += weight;
                }
            }
            readback.Unmap();
            resources.exposureSamplePending = false;
            constexpr float middleGray = 0.18f;
            targetExposureEv_ = std::clamp(std::log2(middleGray) - weightedSum / totalWeight,
                                           -ExposureLimitEv,
                                           ExposureLimitEv);
        }

        // После яркого кадра экспозиция снижается быстрее, чем растёт после тёмного.
        const float speed = targetExposureEv_ < exposureEv_ ? 4.0f : 1.8f;
        const float previousExposure = exposureEv_;
        exposureEv_ = std::lerp(exposureEv_, targetExposureEv_, -std::expm1(-speed * delta));
        if (std::abs(exposureEv_ - targetExposureEv_) < 0.001f)
            exposureEv_ = targetExposureEv_;
        if (exposureEv_ != previousExposure)
            UpdateExposureTitle();
    }

    VulkanRenderer::MeshResources VulkanRenderer::PrepareMesh(const Mesh& mesh)
    {
        if (mesh.vertices.empty() || mesh.indices.empty() || mesh.indices.size() % 3 != 0 ||
            mesh.indices.size() > std::numeric_limits<std::uint32_t>::max() ||
            std::any_of(mesh.indices.begin(),
                        mesh.indices.end(),
                        [&](std::uint32_t index) { return index >= mesh.vertices.size(); }))
            throw std::invalid_argument("Scene mesh requires valid indexed triangles");

        const auto prepare =
            [&](std::span<const std::byte> bytes, RHI::BufferUsage usage, const char* name)
        {
            StagedBuffer data;
            data.buffer = context_.device->CreateBuffer({bytes.size(),
                                                         usage | RHI::BufferUsage::TransferDst,
                                                         RHI::MemoryUsage::GPUOnly,
                                                         name});
            data.staging = context_.device->CreateBuffer({bytes.size(),
                                                          RHI::BufferUsage::TransferSrc,
                                                          RHI::MemoryUsage::CPUToGPU,
                                                          std::string(name) + " staging"});
            std::memcpy(data.staging->Map(), bytes.data(), bytes.size());
            data.staging->Flush(0, bytes.size());
            data.staging->Unmap();
            return data;
        };
        return {
            prepare(
                std::as_bytes(std::span{mesh.vertices}), RHI::BufferUsage::Vertex, "Mesh vertices"),
            prepare(
                std::as_bytes(std::span{mesh.indices}), RHI::BufferUsage::Index, "Mesh indices"),
            static_cast<std::uint32_t>(mesh.indices.size())};
    }

    void VulkanRenderer::UploadBuffer(RHI::CommandList& commands,
                                      StagedBuffer& data,
                                      RHI::ResourceState state)
    {
        if (!data.staging)
            return;
        commands.CopyBuffer(*data.staging, *data.buffer, data.buffer->GetDesc().size);
        commands.Barrier(
            RHI::BufferBarrier{data.buffer.get(), RHI::ResourceState::CopyDestination, state});
        data.staging.reset();
    }

    VulkanRenderer::MaterialResources VulkanRenderer::PrepareMaterial(const Material& material,
                                                                      RHI::Sampler& sampler)
    {
        MaterialResources resources;
        resources.albedo =
            PrepareTexture(material.albedo, RHI::Format::RGBA8_SRGB, "Material albedo");
        resources.normal =
            PrepareTexture(material.normal, RHI::Format::RGBA8_UNorm, "Material normal map");
        resources.surface =
            PrepareTexture(material.surface, RHI::Format::RGBA8_UNorm, "Material surface maps");
        const std::array<RHI::SampledTextureBinding, 3> inputs{{
            {resources.albedo.texture.get(), &sampler},
            {resources.normal.texture.get(), &sampler},
            {resources.surface.texture.get(), &sampler},
        }};
        resources.bindings = context_.device->CreateBindingSet(
            {.layout = materialLayout_.get(), .sampledTextures = inputs});
        return resources;
    }

    VulkanRenderer::SampledTexture
    VulkanRenderer::PrepareTexture(const ImageData& image, RHI::Format format, const char* name)
    {
        const auto [width, height] = image.extent;
        if (!width || !height || image.pixels.size() % 4 != 0 ||
            static_cast<std::uint64_t>(width) * height != image.pixels.size() / 4)
            throw std::invalid_argument("Scene material requires tightly packed RGBA8 images");
        return PrepareTexture(image.extent,
                              std::as_bytes(std::span{image.pixels}),
                              format,
                              RHI::GetMipLevelCount(image.extent),
                              name);
    }

    VulkanRenderer::SampledTexture VulkanRenderer::PrepareTexture(RHI::Extent2D extent,
                                                                  std::span<const std::byte> pixels,
                                                                  RHI::Format format,
                                                                  std::uint32_t mipLevels,
                                                                  const char* name)
    {
        auto usage = RHI::TextureUsage::Sampled | RHI::TextureUsage::TransferDst;
        if (mipLevels > 1)
            usage = usage | RHI::TextureUsage::TransferSrc;
        SampledTexture sampled;
        sampled.texture = context_.device->CreateTexture({.extent = extent,
                                                          .format = format,
                                                          .debugName = name,
                                                          .usage = usage,
                                                          .mipLevels = mipLevels});
        sampled.staging = context_.device->CreateBuffer({pixels.size(),
                                                         RHI::BufferUsage::TransferSrc,
                                                         RHI::MemoryUsage::CPUToGPU,
                                                         std::string(name) + " staging"});
        std::memcpy(sampled.staging->Map(), pixels.data(), pixels.size());
        sampled.staging->Flush(0, pixels.size());
        sampled.staging->Unmap();
        return sampled;
    }

    void VulkanRenderer::UploadTexture(RHI::CommandList& commands, SampledTexture& sampled)
    {
        if (!sampled.staging)
            return;
        commands.Barrier(RHI::TextureBarrier{sampled.texture.get(),
                                             RHI::ResourceState::Undefined,
                                             RHI::ResourceState::CopyDestination});
        commands.CopyBufferToTexture(*sampled.staging, *sampled.texture);
        if (sampled.texture->GetDesc().mipLevels > 1)
            commands.GenerateMipmaps(*sampled.texture);
        else
            commands.Barrier(RHI::TextureBarrier{sampled.texture.get(),
                                                 RHI::ResourceState::CopyDestination,
                                                 RHI::ResourceState::ShaderResource});
        sampled.staging.reset();
    }

    void VulkanRenderer::PrepareEnvironment(SceneResources& resources,
                                            const std::optional<EnvironmentMap>& environment)
    {
        if (environment)
        {
            const auto [width, height] = environment->extent;
            if (!width || !height ||
                static_cast<std::uint64_t>(width) * height != environment->radiance.size())
                throw std::invalid_argument("Invalid HDR environment extent");

            std::vector<std::array<std::uint16_t, 4>> pixels;
            pixels.reserve(environment->radiance.size());
            for (const auto& color : environment->radiance)
                pixels.push_back({PackRadiance(color[0]),
                                  PackRadiance(color[1]),
                                  PackRadiance(color[2]),
                                  PackRadiance(1.0f)});
            resources.environmentSource = PrepareTexture(environment->extent,
                                                         std::as_bytes(std::span{pixels}),
                                                         SceneColorFormat,
                                                         1,
                                                         "Environment panorama");
            resources.environmentInput =
                context_.device->CreateBindingSet({textureLayout_.get(),
                                                   resources.environmentSource.texture.get(),
                                                   resources.sampler.get()});
        }

        resources.environmentAtlas = context_.device->CreateTexture(
            {.extent = environment ? EnvironmentAtlasExtent : RHI::Extent2D{1, 1},
             .format = SceneColorFormat,
             .debugName = "Environment lighting atlas",
             .usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::Sampled});
    }

    void VulkanRenderer::ReplaceSceneAssets(const SceneAssets& assets)
    {
        SceneResources resources;
        resources.meshes.reserve(assets.meshes.size());
        for (const auto& mesh : assets.meshes)
            resources.meshes.push_back(PrepareMesh(mesh));

        std::uint32_t maxMipLevels = 1;
        for (const auto& material : assets.materials)
            maxMipLevels = std::max({maxMipLevels,
                                     RHI::GetMipLevelCount(material.albedo.extent),
                                     RHI::GetMipLevelCount(material.normal.extent),
                                     RHI::GetMipLevelCount(material.surface.extent)});
        resources.sampler =
            context_.device->CreateSampler({.addressMode = RHI::AddressMode::Repeat,
                                            .mipFilter = RHI::Filter::Linear,
                                            .maxLod = static_cast<float>(maxMipLevels - 1)});
        resources.materials.reserve(assets.materials.size());
        for (const auto& material : assets.materials)
            resources.materials.push_back(PrepareMaterial(material, *resources.sampler));
        PrepareEnvironment(resources, assets.environment);
        if (resources.environmentInput)
        {
            const auto fullscreen =
                context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::fullscreen_vert});
            const auto prefilter = context_.device->CreateShader(
                {RHI::ShaderStage::Fragment, Shaders::ibl_prefilter_frag});
            resources.environmentPrefilterPipeline =
                context_.device->CreateGraphicsPipeline({.vertexShader = fullscreen.get(),
                                                         .fragmentShader = prefilter.get(),
                                                         .colorFormat = SceneColorFormat,
                                                         .bindingLayouts = {textureLayout_.get()}});
            const auto skyboxVertex =
                context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::skybox_vert});
            const auto skyboxFragment =
                context_.device->CreateShader({RHI::ShaderStage::Fragment, Shaders::skybox_frag});
            resources.skyboxPipeline = context_.device->CreateGraphicsPipeline(
                {.vertexShader = skyboxVertex.get(),
                 .fragmentShader = skyboxFragment.get(),
                 .colorFormat = SceneColorFormat,
                 .bindingLayouts = {textureLayout_.get(), objectLayout_.get()},
                 .depthFormat = RHI::Format::D32_Float,
                 .depthCompare = RHI::DepthCompare::LessOrEqual,
                 .depthWrite = false,
                 .additionalColorFormats = {ReflectionDataFormat, ReflectionDataFormat}});
        }

        // Старые наборы кадра привязаны к атласу предыдущего уровня.
        if (sceneResources_.environmentAtlas)
            WaitIdle();
        frames_.clear();
        sceneResources_ = std::move(resources);
        previousFrameTime_ = std::chrono::steady_clock::now();
    }

    void VulkanRenderer::BuildEnvironmentAtlas(RHI::CommandList& commands)
    {
        if (!sceneResources_.environmentPending)
            return;
        using RHI::ResourceState;
        UploadTexture(commands, sceneResources_.environmentSource);
        commands.Barrier(RHI::TextureBarrier{sceneResources_.environmentAtlas.get(),
                                             ResourceState::Undefined,
                                             ResourceState::RenderTarget});
        commands.BeginRendering(*sceneResources_.environmentAtlas, {});
        if (sceneResources_.environmentInput)
        {
            commands.SetViewportAndScissor(sceneResources_.environmentAtlas->GetDesc().extent);
            commands.BindPipeline(*sceneResources_.environmentPrefilterPipeline);
            commands.BindResourceSet(0, *sceneResources_.environmentInput);
            commands.Draw(3);
        }
        commands.EndRendering();
        commands.Barrier(RHI::TextureBarrier{sceneResources_.environmentAtlas.get(),
                                             ResourceState::RenderTarget,
                                             ResourceState::ShaderResource});
        // Панорама остаётся привязанной для неба. Команды удерживают pipeline фильтрации до fence.
        sceneResources_.environmentPrefilterPipeline.reset();
        sceneResources_.environmentPending = false;
    }

    VulkanRenderer::RenderTargets VulkanRenderer::CreateRenderTargets(RHI::Extent2D extent)
    {
        RenderTargets targets;
        targets.depth = context_.device->CreateTexture(
            {.extent = extent,
             .format = RHI::Format::D32_Float,
             .debugName = "Scene depth",
             .usage = RHI::TextureUsage::DepthAttachment | RHI::TextureUsage::Sampled});
        const RHI::Extent2D ssaoExtent{(extent.width + 1) / 2, (extent.height + 1) / 2};
        const RHI::Extent2D bloomExtent{(extent.width + 3) / 4, (extent.height + 3) / 4};
        const auto createColor =
            [&](RHI::Extent2D size, const char* name, RHI::Format format = SceneColorFormat)
        {
            return context_.device->CreateTexture(
                {.extent = size,
                 .format = format,
                 .debugName = name,
                 .usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::Sampled});
        };
        targets.sceneColor = createColor(extent, "Scene HDR color");
        targets.reflectionSource = createColor(extent, "Scene HDR color before SSR");
        targets.reflectionSurface =
            createColor(extent, "SSR surface normals", ReflectionDataFormat);
        targets.reflectionSpecular =
            createColor(extent, "SSR specular response and roughness", ReflectionDataFormat);
        targets.bloom = createColor(bloomExtent, "Bloom highlights");
        targets.bloomScratch = createColor(bloomExtent, "Bloom horizontal blur");
        targets.ambientRaw = createColor(ssaoExtent, "SSAO estimate", AmbientVisibilityFormat);
        targets.ambientVisibility = createColor(extent, "SSAO visibility", AmbientVisibilityFormat);
        const auto bindColor = [&](RHI::Texture& texture)
        {
            return context_.device->CreateBindingSet(
                {textureLayout_.get(), &texture, postSampler_.get()});
        };
        targets.sceneInput = bindColor(*targets.sceneColor);
        targets.bloomInput = bindColor(*targets.bloom);
        targets.bloomScratchInput = bindColor(*targets.bloomScratch);
        targets.depthInput = context_.device->CreateBindingSet(
            {textureLayout_.get(), targets.depth.get(), shadowSampler_.get()});
        const std::array<RHI::SampledTextureBinding, 2> ambientInputs{{
            {targets.depth.get(), shadowSampler_.get()},
            {targets.ambientRaw.get(), postSampler_.get()},
        }};
        targets.ambientFilterInput = context_.device->CreateBindingSet(
            {.layout = texturePairLayout_.get(), .sampledTextures = ambientInputs});
        const std::array<RHI::SampledTextureBinding, 2> lightingInputs{{
            {sceneResources_.environmentAtlas.get(), postSampler_.get()},
            {targets.ambientVisibility.get(), postSampler_.get()},
        }};
        targets.lightingInput = context_.device->CreateBindingSet(
            {.layout = texturePairLayout_.get(), .sampledTextures = lightingInputs});
        const std::array<RHI::SampledTextureBinding, 5> reflectionInputs{{
            {targets.reflectionSource.get(), postSampler_.get()},
            {targets.depth.get(), shadowSampler_.get()},
            {targets.reflectionSurface.get(), postSampler_.get()},
            {targets.reflectionSpecular.get(), postSampler_.get()},
            {sceneResources_.environmentAtlas.get(), postSampler_.get()},
        }};
        targets.reflectionInput = context_.device->CreateBindingSet(
            {.layout = reflectionLayout_.get(), .sampledTextures = reflectionInputs});
        const std::array<RHI::SampledTextureBinding, 2> compositeInputs{{
            {targets.sceneColor.get(), postSampler_.get()},
            {targets.bloom.get(), postSampler_.get()},
        }};
        targets.compositeInput = context_.device->CreateBindingSet(
            {.layout = texturePairLayout_.get(), .sampledTextures = compositeInputs});
        return targets;
    }

    VulkanRenderer::ObjectResources VulkanRenderer::CreateObjectResources(std::uint64_t size,
                                                                          const char* name)
    {
        ObjectResources object;
        object.uniforms = context_.device->CreateBuffer(
            {size, RHI::BufferUsage::Uniform, RHI::MemoryUsage::CPUToGPU, name});
        object.bindings = context_.device->CreateBindingSet(
            {.layout = objectLayout_.get(), .buffer = object.uniforms.get()});
        return object;
    }

    void VulkanRenderer::Shutdown() noexcept
    {
        if (context_.device)
        {
            try
            {
                context_.device->WaitIdle();
            }
            catch (...)
            {
                // Device loss is fatal, but teardown must remain noexcept.
            }
        }
        compositePipeline_.reset();
        exposureMeterPipeline_.reset();
        bloomBlurPipeline_.reset();
        bloomExtractPipeline_.reset();
        scenePipeline_.reset();
        ssaoFilterPipeline_.reset();
        ssaoPipeline_.reset();
        ssrPipeline_.reset();
        sceneDepthPipeline_.reset();
        lightMarkerPipeline_.reset();
        shadowPipeline_.reset();
        pointShadowPipeline_.reset();
        debugOverlayPipeline_.reset();
        imgui_ = {};
        frames_.clear();
        sceneResources_ = {};
        materialLayout_.reset();
        shadowLayout_.reset();
        texturePairLayout_.reset();
        reflectionLayout_.reset();
        exposureLayout_.reset();
        objectLayout_.reset();
        textureLayout_.reset();
        shadowSampler_.reset();
        postSampler_.reset();
        context_.device.reset();
        context_.swapchain = nullptr;
        scene_ = nullptr;
        input_ = nullptr;
        console_ = nullptr;
        tools_ = nullptr;
        compositeFormat_ = RHI::Format::Undefined;
        if (platform_)
        {
            auto* window = platform_->GetWindow();
            SDL_SetWindowTitle(window, windowTitle_.c_str());
            platform_ = nullptr;
        }
    }

    void VulkanRenderer::WaitIdle()
    {
        if (context_.device)
            context_.device->WaitIdle();
    }

    void VulkanRenderer::DrawDebugOverlay(RHI::CommandList& commands,
                                          FrameResources& resources,
                                          const SceneCamera& camera,
                                          RHI::Extent2D extent,
                                          RHI::Format format)
    {
        if (!console_ || !(console_->ShowColliders() || console_->ShowUseRay()))
            return;
        const auto vertices = BuildDebugOverlay(*scene_, camera, *console_, extent);
        if (vertices.empty())
            return;

        if (!debugOverlayPipeline_)
        {
            const auto vertex = context_.device->CreateShader(
                {RHI::ShaderStage::Vertex, Shaders::debug_overlay_vert});
            const auto fragment = context_.device->CreateShader(
                {RHI::ShaderStage::Fragment, Shaders::debug_overlay_frag});
            debugOverlayPipeline_ = context_.device->CreateGraphicsPipeline(
                {.vertexShader = vertex.get(),
                 .fragmentShader = fragment.get(),
                 .colorFormat = format,
                 .vertexBindings = {{0, sizeof(DebugOverlayVertex)}},
                 .vertexAttributes = {
                     {0, 0, RHI::Format::RG32_Float, offsetof(DebugOverlayVertex, position)},
                     {1, 0, RHI::Format::RGB32_Float, offsetof(DebugOverlayVertex, color)}}});
        }
        const auto bytes = std::as_bytes(std::span{vertices});
        auto& buffer = resources.debugVertices;
        // Fence этого слота уже завершён. Можно переиспользовать его буфер.
        if (!buffer || buffer->GetDesc().size < bytes.size())
            buffer = context_.device->CreateBuffer({bytes.size(),
                                                    RHI::BufferUsage::Vertex,
                                                    RHI::MemoryUsage::CPUToGPU,
                                                    "Debug overlay vertices"});
        std::memcpy(buffer->Map(), bytes.data(), bytes.size());
        buffer->Flush(0, bytes.size());
        buffer->Unmap();
        commands.BindPipeline(*debugOverlayPipeline_);
        commands.BindVertexBuffer(0, *buffer);
        commands.Draw(static_cast<std::uint32_t>(vertices.size()));
    }

    void VulkanRenderer::RenderFrame()
    {
        const auto now = std::chrono::steady_clock::now();
        const float seconds = std::chrono::duration<float>(now - previousFrameTime_).count();
        previousFrameTime_ = now;
        const float delta = std::min(seconds, 0.1f);

        if (input_)
            UpdateExposureControls(input_->GetFrame(), delta);
        const auto* ui = tools_ ? tools_->BuildFrame() : nullptr;
        auto* frame = context_.device->BeginFrame(*context_.swapchain);
        if (!frame)
            return;
        auto& target = *frame->backbuffer;
        const auto format = target.GetDesc().format;
        if (!compositePipeline_ || compositeFormat_ != format)
        {
            const auto vertex =
                context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::fullscreen_vert});
            const auto fragment = context_.device->CreateShader(
                {RHI::ShaderStage::Fragment, Shaders::bloom_composite_frag});
            compositePipeline_ = context_.device->CreateGraphicsPipeline(
                {.vertexShader = vertex.get(),
                 .fragmentShader = fragment.get(),
                 .colorFormat = format,
                 .bindingLayouts = {texturePairLayout_.get(), exposureLayout_.get()}});
            compositeFormat_ = format;
            debugOverlayPipeline_.reset();
        }
        const auto extent = target.GetDesc().extent;
        const auto scene = scene_->GetFrame(extent);
        for (const auto& instance : scene.instances)
        {
            if (instance.mesh >= sceneResources_.meshes.size() ||
                instance.material >= sceneResources_.materials.size())
                throw std::invalid_argument(
                    "Scene instance references an unknown mesh or material");
        }
        if (frame->frameIndex >= frames_.size())
            frames_.resize(static_cast<std::size_t>(frame->frameIndex) + 1);
        auto& resources = frames_[frame->frameIndex];
        while (resources.objects.size() < scene.instances.size())
            resources.objects.push_back(
                CreateObjectResources(sizeof(SceneUniforms), "Scene object uniforms"));

        auto shadowBefore = RHI::ResourceState::ShaderResource;
        if (!resources.shadowDepth)
        {
            auto shadowDepth = context_.device->CreateTexture(
                {.extent = DirectionalShadowExtent,
                 .format = RHI::Format::D32_Float,
                 .debugName = "Directional light shadow map",
                 .usage = RHI::TextureUsage::DepthAttachment | RHI::TextureUsage::Sampled});
            auto pointShadowDepth = context_.device->CreateTexture(
                {.extent = PointShadowExtent,
                 .format = RHI::Format::D32_Float,
                 .debugName = "Point light shadow atlas",
                 .usage = RHI::TextureUsage::DepthAttachment | RHI::TextureUsage::Sampled});
            const std::array<RHI::SampledTextureBinding, 2> textures{{
                {shadowDepth.get(), shadowSampler_.get()},
                {pointShadowDepth.get(), shadowSampler_.get()},
            }};
            resources.shadows = context_.device->CreateBindingSet(
                {.layout = shadowLayout_.get(), .sampledTextures = textures});
            resources.shadowDepth = std::move(shadowDepth);
            resources.pointShadowDepth = std::move(pointShadowDepth);
            shadowBefore = RHI::ResourceState::Undefined;
        }

        auto& targets = resources.targets;
        auto depthBefore = RHI::ResourceState::ShaderResource;
        auto colorBefore = RHI::ResourceState::ShaderResource;
        if (!targets.sceneColor || targets.sceneColor->GetDesc().extent.width != extent.width ||
            targets.sceneColor->GetDesc().extent.height != extent.height)
        {
            targets = CreateRenderTargets(extent);
            depthBefore = RHI::ResourceState::Undefined;
            colorBefore = RHI::ResourceState::Undefined;
            resources.exposureSamplePending = false;
        }

        if (autoExposure_)
            UpdateAutoExposure(resources, delta);

        const std::array<float, 4> exposure{std::exp2(exposureEv_), 0.0f, 0.0f, 0.0f};
        if (!resources.exposureUniform)
        {
            auto uniform = context_.device->CreateBuffer({sizeof(exposure),
                                                          RHI::BufferUsage::Uniform,
                                                          RHI::MemoryUsage::CPUToGPU,
                                                          "Exposure uniforms"});
            resources.exposureBinding = context_.device->CreateBindingSet(
                {.layout = exposureLayout_.get(), .buffer = uniform.get()});
            resources.exposureUniform = std::move(uniform);
        }
        WriteUniform(*resources.exposureUniform, exposure);

        for (std::size_t i = 0; i < scene.instances.size(); ++i)
            WriteUniform(*resources.objects[i].uniforms,
                         MakeSceneUniforms(scene.instances[i], scene));

        const bool showLightMarker = scene.pointLight.intensity > 0.0f;
        if (showLightMarker)
        {
            if (!resources.lightMarker.uniforms)
                resources.lightMarker =
                    CreateObjectResources(sizeof(LightMarkerUniforms), "Light marker uniforms");
            WriteUniform(
                *resources.lightMarker.uniforms,
                LightMarkerUniforms{scene.camera.view,
                                    scene.camera.projection,
                                    WithW(scene.pointLight.position, scene.pointLight.range),
                                    WithW(scene.pointLight.color, scene.pointLight.intensity)});
        }

        if (!resources.camera.uniforms)
            resources.camera = CreateObjectResources(sizeof(CameraUniforms), "Camera uniforms");
        WriteUniform(*resources.camera.uniforms,
                     CameraUniforms{scene.camera.view, scene.camera.projection});

        auto& commands = *frame->commands;
        BuildEnvironmentAtlas(commands);
        for (auto& mesh : sceneResources_.meshes)
        {
            UploadBuffer(commands, mesh.vertices, RHI::ResourceState::VertexBuffer);
            UploadBuffer(commands, mesh.indices, RHI::ResourceState::IndexBuffer);
        }
        for (auto& material : sceneResources_.materials)
        {
            UploadTexture(commands, material.albedo);
            UploadTexture(commands, material.normal);
            UploadTexture(commands, material.surface);
        }

        using RHI::ResourceState;
        const auto makeSampled = [&](RHI::Texture& texture)
        {
            commands.Barrier(RHI::TextureBarrier{
                &texture, ResourceState::RenderTarget, ResourceState::ShaderResource});
        };
        const auto drawFullscreen = [&](RHI::Texture& output,
                                        ResourceState before,
                                        RHI::GraphicsPipeline& pipeline,
                                        RHI::BindingSet& inputs,
                                        bool alternate = false,
                                        RHI::BindingSet* uniforms = nullptr)
        {
            commands.Barrier(RHI::TextureBarrier{&output, before, ResourceState::RenderTarget});
            commands.BeginRendering(output, {});
            commands.SetViewportAndScissor(output.GetDesc().extent);
            commands.BindPipeline(pipeline);
            commands.BindResourceSet(0, inputs);
            if (uniforms)
                commands.BindResourceSet(1, *uniforms);
            commands.Draw(3, alternate ? 3 : 0);
            commands.EndRendering();
        };

        // Все проходы используют один список и один буфер трансформации на экземпляр.
        const auto drawScene = [&](bool shaded, std::uint32_t firstInstance = 0)
        {
            for (std::size_t i = 0; i < scene.instances.size(); ++i)
            {
                const auto& instance = scene.instances[i];
                const auto& mesh = sceneResources_.meshes[instance.mesh];
                commands.BindVertexBuffer(0, *mesh.vertices.buffer);
                commands.BindIndexBuffer(*mesh.indices.buffer, RHI::IndexType::UInt32);
                if (shaded)
                    commands.BindResourceSet(
                        0, *sceneResources_.materials[instance.material].bindings);
                commands.BindResourceSet(shaded ? 1 : 0, *resources.objects[i].bindings);
                commands.DrawIndexed(mesh.indexCount, 0, 0, firstInstance);
            }
        };
        const auto beginShadowPass = [&](RHI::Texture& map, RHI::GraphicsPipeline& pipeline)
        {
            commands.Barrier(
                RHI::TextureBarrier{&map, shadowBefore, RHI::ResourceState::DepthWrite});
            commands.BeginDepthRendering({.texture = &map, .store = true});
            commands.BindPipeline(pipeline);
        };
        const auto endShadowPass = [&](RHI::Texture& map)
        {
            commands.EndRendering();
            commands.Barrier(RHI::TextureBarrier{
                &map, RHI::ResourceState::DepthWrite, RHI::ResourceState::ShaderResource});
        };

        beginShadowPass(*resources.shadowDepth, *shadowPipeline_);
        commands.SetViewportAndScissor(DirectionalShadowExtent);
        drawScene(false);
        endShadowPass(*resources.shadowDepth);

        beginShadowPass(*resources.pointShadowDepth, *pointShadowPipeline_);
        for (std::uint32_t face = 0; face < PointShadowGrid.width * PointShadowGrid.height; ++face)
        {
            const RHI::Offset2D tile{(face % PointShadowGrid.width) * PointShadowFaceExtent.width,
                                     (face / PointShadowGrid.width) * PointShadowFaceExtent.height};
            commands.SetViewportAndScissor(PointShadowFaceExtent, tile);
            drawScene(false, face);
        }
        endShadowPass(*resources.pointShadowDepth);

        // Сохраняем глубину непрозрачной геометрии для SSAO и основного прохода.
        auto& depth = *targets.depth;
        commands.Barrier(RHI::TextureBarrier{&depth, depthBefore, ResourceState::DepthWrite});
        commands.BeginDepthRendering({.texture = &depth, .store = true});
        commands.SetViewportAndScissor(extent);
        commands.BindPipeline(*sceneDepthPipeline_);
        drawScene(false);
        commands.EndRendering();
        commands.Barrier(
            RHI::TextureBarrier{&depth, ResourceState::DepthWrite, ResourceState::ShaderResource});

        drawFullscreen(*targets.ambientRaw,
                       colorBefore,
                       *ssaoPipeline_,
                       *targets.depthInput,
                       false,
                       resources.camera.bindings.get());
        makeSampled(*targets.ambientRaw);
        drawFullscreen(*targets.ambientVisibility,
                       colorBefore,
                       *ssaoFilterPipeline_,
                       *targets.ambientFilterInput,
                       false,
                       resources.camera.bindings.get());
        makeSampled(*targets.ambientVisibility);

        // Цвет и данные материала записываются за один проход с освещением.
        const std::array<RHI::ColorAttachment, 3> sceneAttachments{{
            {targets.reflectionSource.get(), {0.04f, 0.10f, 0.18f, 1.0f}},
            {targets.reflectionSurface.get(), {0.0f, 0.0f, 0.0f, 0.0f}},
            {targets.reflectionSpecular.get(), {0.0f, 0.0f, 0.0f, 0.0f}},
        }};
        for (const auto& attachment : sceneAttachments)
            commands.Barrier(
                RHI::TextureBarrier{attachment.texture, colorBefore, ResourceState::RenderTarget});
        commands.Barrier(
            RHI::TextureBarrier{&depth, ResourceState::ShaderResource, ResourceState::DepthWrite});
        commands.BeginRendering(sceneAttachments, {.texture = &depth, .store = true, .load = true});
        commands.SetViewportAndScissor(extent);
        commands.BindPipeline(*scenePipeline_);
        commands.BindResourceSet(2, *resources.shadows);
        commands.BindResourceSet(3, *targets.lightingInput);
        drawScene(true);

        if (showLightMarker)
        {
            commands.BindPipeline(*lightMarkerPipeline_);
            commands.BindResourceSet(0, *resources.lightMarker.bindings);
            commands.Draw(24 * 3);
        }
        if (sceneResources_.skyboxPipeline)
        {
            // На дальней плоскости проходят только пиксели с очищенной глубиной.
            commands.BindPipeline(*sceneResources_.skyboxPipeline);
            commands.BindResourceSet(0, *sceneResources_.environmentInput);
            commands.BindResourceSet(1, *resources.camera.bindings);
            commands.Draw(3);
        }
        commands.EndRendering();
        for (const auto& attachment : sceneAttachments)
            makeSampled(*attachment.texture);
        commands.Barrier(
            RHI::TextureBarrier{&depth, ResourceState::DepthWrite, ResourceState::ShaderResource});

        // Читаем готовый HDR-кадр и пишем результат SSR в отдельную текстуру.
        drawFullscreen(*targets.sceneColor,
                       colorBefore,
                       *ssrPipeline_,
                       *targets.reflectionInput,
                       false,
                       resources.camera.bindings.get());
        makeSampled(*targets.sceneColor);

        if (autoExposure_)
        {
            auto meterBefore = ResourceState::CopySource;
            if (!resources.exposureMeter)
            {
                auto meter = context_.device->CreateTexture(
                    {.extent = ExposureMeterExtent,
                     .format = ExposureMeterFormat,
                     .debugName = "Exposure meter",
                     .usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::TransferSrc});
                resources.exposureReadback =
                    context_.device->CreateBuffer({ExposureMeterBytes,
                                                   RHI::BufferUsage::TransferDst,
                                                   RHI::MemoryUsage::GPUToCPU,
                                                   "Exposure readback"});
                resources.exposureMeter = std::move(meter);
                meterBefore = ResourceState::Undefined;
            }

            // Замеряем исходный HDR до bloom и тонемаппинга, чтобы избежать обратной связи.
            auto& meter = *resources.exposureMeter;
            auto& readback = *resources.exposureReadback;
            drawFullscreen(meter, meterBefore, *exposureMeterPipeline_, *targets.sceneInput);
            commands.Barrier(RHI::TextureBarrier{
                &meter, ResourceState::RenderTarget, ResourceState::CopySource});
            commands.CopyTextureToBuffer(meter, readback);
            commands.Barrier(RHI::BufferBarrier{
                &readback, ResourceState::CopyDestination, ResourceState::HostRead});
            resources.exposureSamplePending = true;
        }

        drawFullscreen(*targets.bloom,
                       colorBefore,
                       *bloomExtractPipeline_,
                       *targets.sceneInput,
                       false,
                       resources.exposureBinding.get());
        makeSampled(*targets.bloom);
        drawFullscreen(
            *targets.bloomScratch, colorBefore, *bloomBlurPipeline_, *targets.bloomInput);
        makeSampled(*targets.bloomScratch);
        drawFullscreen(*targets.bloom,
                       ResourceState::ShaderResource,
                       *bloomBlurPipeline_,
                       *targets.bloomScratchInput,
                       true);
        makeSampled(*targets.bloom);

        const bool encodeSrgb =
            format == RHI::Format::RGBA8_UNorm || format == RHI::Format::BGRA8_UNorm;
        if (ui && ui->TotalIdxCount)
            imgui_.Prepare(*context_.device, commands, format);
        commands.Barrier(
            RHI::TextureBarrier{&target, ResourceState::Undefined, ResourceState::RenderTarget});
        commands.BeginRendering(target, {});
        commands.SetViewportAndScissor(extent);
        commands.BindPipeline(*compositePipeline_);
        commands.BindResourceSet(0, *targets.compositeInput);
        commands.BindResourceSet(1, *resources.exposureBinding);
        commands.Draw(3, encodeSrgb ? 3 : 0);
        DrawDebugOverlay(commands, resources, scene.camera, extent, format);
        if (ui)
            imgui_.Draw(*context_.device, commands, resources.gui, *ui, extent);
        commands.EndRendering();
        commands.Barrier(
            RHI::TextureBarrier{&target, ResourceState::RenderTarget, ResourceState::Present});
        context_.device->EndFrame(*context_.swapchain, *frame);
    }
} // namespace Eugenix
