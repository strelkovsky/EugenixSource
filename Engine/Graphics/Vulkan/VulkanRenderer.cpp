#include "VulkanRenderer.hpp"
#include "Core/SystemRegistry.hpp"
#include "Graphics/CubeGeometry.hpp"
#include "Graphics/DemoScene.hpp"
#include "Graphics/ImageLoader.hpp"
#include "Platform/IPlatform.hpp"
#include "Platform/SDLPlatform.hpp"
#include "cube_vert.hpp"
#include "cube_frag.hpp"
#include "shadow_vert.hpp"
#include "point_shadow_vert.hpp"
#include "light_marker_vert.hpp"
#include "light_marker_frag.hpp"
#include "fullscreen_vert.hpp"
#include "bloom_extract_frag.hpp"
#include "bloom_blur_frag.hpp"
#include "bloom_composite_frag.hpp"
#include "exposure_meter_frag.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <cstring>
#include <string>
#include <utility>

namespace Eugenix
{
    namespace
    {
        constexpr auto SceneColorFormat = RHI::Format::RGBA16_Float;
        constexpr auto ExposureMeterFormat = RHI::Format::RGBA8_UNorm;
        constexpr RHI::Extent2D ExposureMeterExtent{32, 18};
        constexpr std::uint64_t ExposureMeterBytes =
            ExposureMeterExtent.width * ExposureMeterExtent.height * 4;
        constexpr float ExposureLimitEv = 4.0f;

        std::uint8_t SampleRed(const ImageData& image,
                               RHI::Extent2D outputExtent,
                               std::uint32_t x,
                               std::uint32_t y)
        {
            const auto& extent = image.extent;
            const auto red = [&](std::uint32_t column, std::uint32_t row)
            { return image.pixels[(static_cast<std::size_t>(row) * extent.width + column) * 4]; };
            if (extent.width == outputExtent.width && extent.height == outputExtent.height)
                return red(x, y);

            // Match the sampler's linear filtering and clamp-to-edge behavior in UV space.
            const double u = std::clamp((x + 0.5) * extent.width / outputExtent.width - 0.5,
                                        0.0,
                                        static_cast<double>(extent.width - 1));
            const double v = std::clamp((y + 0.5) * extent.height / outputExtent.height - 0.5,
                                        0.0,
                                        static_cast<double>(extent.height - 1));
            const auto left = static_cast<std::uint32_t>(u);
            const auto top = static_cast<std::uint32_t>(v);
            const auto right = std::min(left + 1, extent.width - 1);
            const auto bottom = std::min(top + 1, extent.height - 1);
            const auto topValue = std::lerp(red(left, top), red(right, top), u - left);
            const auto bottomValue = std::lerp(red(left, bottom), red(right, bottom), u - left);
            return static_cast<std::uint8_t>(
                std::lround(std::lerp(topValue, bottomValue, v - top)));
        }

        ImageData PackReflectionMaps(const ImageData& specular,
                                     const ImageData& roughness,
                                     const ImageData& metallic,
                                     const ImageData& ao)
        {
            // Use the largest source by texel count. All channels share one texture and mip chain.
            const auto* largest = std::max({&specular, &roughness, &metallic, &ao},
                                           [](const ImageData* a, const ImageData* b)
                                           { return a->pixels.size() < b->pixels.size(); });
            ImageData packed;
            packed.extent = largest->extent;
            packed.pixels.resize(largest->pixels.size());
            for (std::uint32_t y = 0; y < packed.extent.height; ++y)
            {
                for (std::uint32_t x = 0; x < packed.extent.width; ++x)
                {
                    const auto i = (static_cast<std::size_t>(y) * packed.extent.width + x) * 4;
                    packed.pixels[i] = SampleRed(specular, packed.extent, x, y);
                    packed.pixels[i + 1] = SampleRed(roughness, packed.extent, x, y);
                    packed.pixels[i + 2] = SampleRed(metallic, packed.extent, x, y);
                    packed.pixels[i + 3] = SampleRed(ao, packed.extent, x, y);
                }
            }
            return packed;
        }
    } // namespace

    VulkanRenderer::VulkanRenderer(std::filesystem::path texturePath,
                                   std::filesystem::path normalMapPath,
                                   std::filesystem::path specularMapPath,
                                   std::filesystem::path roughnessMapPath,
                                   std::filesystem::path metallicMapPath,
                                   std::filesystem::path aoMapPath)
        : texturePath_(std::move(texturePath)), normalMapPath_(std::move(normalMapPath)),
          specularMapPath_(std::move(specularMapPath)),
          roughnessMapPath_(std::move(roughnessMapPath)),
          metallicMapPath_(std::move(metallicMapPath)), aoMapPath_(std::move(aoMapPath))
    {
    }

    bool VulkanRenderer::Initialize(SystemRegistry& systems)
    {
        auto* platform = dynamic_cast<SDLPlatform*>(&systems.Get<IPlatform>());
        if (!platform || !platform->GetWindow())
            throw std::runtime_error("Vulkan renderer requires an SDL window");
        windowTitle_ = SDL_GetWindowTitle(platform->GetWindow());
        window_ = platform->GetWindow();
        context_ = Vulkan::CreateContext(window_);
        vertexBuffer_ =
            context_.device->CreateBuffer({sizeof(CubeVertices),
                                           RHI::BufferUsage::Vertex | RHI::BufferUsage::TransferDst,
                                           RHI::MemoryUsage::GPUOnly,
                                           "Cube vertices"});
        vertexStaging_ = context_.device->CreateBuffer({sizeof(CubeVertices),
                                                        RHI::BufferUsage::TransferSrc,
                                                        RHI::MemoryUsage::CPUToGPU,
                                                        "Cube staging"});
        std::memcpy(vertexStaging_->Map(), CubeVertices.data(), sizeof(CubeVertices));
        vertexStaging_->Flush(0, sizeof(CubeVertices));
        vertexStaging_->Unmap();
        indexBuffer_ =
            context_.device->CreateBuffer({sizeof(CubeIndices),
                                           RHI::BufferUsage::Index | RHI::BufferUsage::TransferDst,
                                           RHI::MemoryUsage::GPUOnly,
                                           "Cube indices"});
        indexStaging_ = context_.device->CreateBuffer({sizeof(CubeIndices),
                                                       RHI::BufferUsage::TransferSrc,
                                                       RHI::MemoryUsage::CPUToGPU,
                                                       "Cube index staging"});
        std::memcpy(indexStaging_->Map(), CubeIndices.data(), sizeof(CubeIndices));
        indexStaging_->Flush(0, sizeof(CubeIndices));
        indexStaging_->Unmap();
        auto albedoPath = texturePath_;
        auto normalPath = normalMapPath_;
        auto specularPath = specularMapPath_;
        auto roughnessPath = roughnessMapPath_;
        auto metallicPath = metallicMapPath_;
        auto aoPath = aoMapPath_;
        if (albedoPath.empty())
        {
            const char* basePath = SDL_GetBasePath();
            if (!basePath)
                throw std::runtime_error(std::string("Cannot locate demo assets: ") +
                                         SDL_GetError());
            const auto assets =
                std::filesystem::path(std::u8string(basePath, basePath + std::strlen(basePath))) /
                "Assets";
            albedoPath = assets / "checker.png";
            if (normalPath.empty())
                normalPath = assets / "checker_normal.png";
            if (specularPath.empty())
                specularPath = assets / "checker_specular.png";
            if (roughnessPath.empty())
                roughnessPath = assets / "checker_roughness.png";
            if (metallicPath.empty())
                metallicPath = assets / "checker_metallic.png";
            if (aoPath.empty())
                aoPath = assets / "checker_ao.png";
        }

        const auto albedo = LoadImage(albedoPath);
        const auto normals =
            normalPath.empty() ? ImageData{{1, 1}, {128, 128, 255, 255}} : LoadImage(normalPath);
        const auto specular = specularPath.empty() ? ImageData{{1, 1}, {255, 255, 255, 255}}
                                                   : LoadImage(specularPath);
        // 107 / 255 reproduces the old Blinn-Phong exponent of approximately 40.
        const auto roughness = roughnessPath.empty() ? ImageData{{1, 1}, {107, 107, 107, 255}}
                                                     : LoadImage(roughnessPath);
        const auto metallic =
            metallicPath.empty() ? ImageData{{1, 1}, {0, 0, 0, 255}} : LoadImage(metallicPath);
        const auto ao =
            aoPath.empty() ? ImageData{{1, 1}, {255, 255, 255, 255}} : LoadImage(aoPath);
        const auto reflection = PackReflectionMaps(specular, roughness, metallic, ao);
        const auto maxMipLevels = std::max({RHI::GetMipLevelCount(albedo.extent),
                                            RHI::GetMipLevelCount(normals.extent),
                                            RHI::GetMipLevelCount(reflection.extent)});
        sampler_ = context_.device->CreateSampler({.addressMode = RHI::AddressMode::Repeat,
                                                   .mipFilter = RHI::Filter::Linear,
                                                   .maxLod = static_cast<float>(maxMipLevels - 1)});
        textureLayout_ = context_.device->CreateBindingLayout({0});
        albedo_ = PrepareTexture(albedo, RHI::Format::RGBA8_SRGB, "Cube albedo");
        normalMap_ = PrepareTexture(normals, RHI::Format::RGBA8_UNorm, "Cube normal map");
        reflectionMap_ =
            PrepareTexture(reflection, RHI::Format::RGBA8_UNorm, "Cube reflection maps");
        objectLayout_ = context_.device->CreateBindingLayout(
            {.type = RHI::BindingType::UniformBuffer, .stage = RHI::ShaderStage::Vertex});
        materialAndShadowsLayout_ = context_.device->CreateBindingLayout({.descriptorCount = 3});
        compositeLayout_ = context_.device->CreateBindingLayout({.descriptorCount = 2});
        exposureLayout_ = context_.device->CreateBindingLayout(
            {.type = RHI::BindingType::UniformBuffer, .stage = RHI::ShaderStage::Fragment});
        shadowSampler_ = context_.device->CreateSampler(
            {RHI::Filter::Nearest, RHI::Filter::Nearest, RHI::AddressMode::ClampToEdge});
        postSampler_ =
            context_.device->CreateSampler({.addressMode = RHI::AddressMode::ClampToEdge});
        albedoBindings_ = context_.device->CreateBindingSet(
            {textureLayout_.get(), albedo_.texture.get(), sampler_.get()});
        normalBindings_ = context_.device->CreateBindingSet(
            {textureLayout_.get(), normalMap_.texture.get(), sampler_.get()});
        const auto shadowShader =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::shadow_vert});
        shadowPipeline_ = context_.device->CreateGraphicsPipeline(
            MakeShadowPipelineDesc(*shadowShader, *objectLayout_));
        const auto pointShadowShader =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::point_shadow_vert});
        pointShadowPipeline_ = context_.device->CreateGraphicsPipeline(
            MakeShadowPipelineDesc(*pointShadowShader, *objectLayout_));

        const auto cubeVertex =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::cube_vert});
        const auto cubeFragment =
            context_.device->CreateShader({RHI::ShaderStage::Fragment, Shaders::cube_frag});
        scenePipeline_ = context_.device->CreateGraphicsPipeline(
            MakeCubePipelineDesc(*cubeVertex,
                                 *cubeFragment,
                                 SceneColorFormat,
                                 *textureLayout_,
                                 *objectLayout_,
                                 *materialAndShadowsLayout_));
        const auto markerVertex =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::light_marker_vert});
        const auto markerFragment =
            context_.device->CreateShader({RHI::ShaderStage::Fragment, Shaders::light_marker_frag});
        lightMarkerPipeline_ =
            context_.device->CreateGraphicsPipeline({.vertexShader = markerVertex.get(),
                                                     .fragmentShader = markerFragment.get(),
                                                     .colorFormat = SceneColorFormat,
                                                     .bindingLayouts = {objectLayout_.get()},
                                                     .depthFormat = RHI::Format::D32_Float});

        const auto fullscreenVertex =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::fullscreen_vert});
        const auto makeFullscreenPipeline = [&](std::span<const std::uint32_t> bytecode,
                                                std::vector<RHI::BindingLayout*> layouts,
                                                RHI::Format format)
        {
            const auto fragment =
                context_.device->CreateShader({RHI::ShaderStage::Fragment, bytecode});
            return context_.device->CreateGraphicsPipeline({.vertexShader = fullscreenVertex.get(),
                                                            .fragmentShader = fragment.get(),
                                                            .colorFormat = format,
                                                            .bindingLayouts = std::move(layouts)});
        };
        bloomExtractPipeline_ =
            makeFullscreenPipeline(Shaders::bloom_extract_frag,
                                   {textureLayout_.get(), exposureLayout_.get()},
                                   SceneColorFormat);
        bloomBlurPipeline_ = makeFullscreenPipeline(
            Shaders::bloom_blur_frag, {textureLayout_.get()}, SceneColorFormat);
        exposureMeterPipeline_ = makeFullscreenPipeline(
            Shaders::exposure_meter_frag, {textureLayout_.get()}, ExposureMeterFormat);

        previousFrameTime_ = std::chrono::steady_clock::now();
        animationSeconds_ = 0.0f;
        cameraYaw_ = DemoCameraYaw;
        cameraPitch_ = DemoCameraPitch;
        exposureEv_ = 0.0f;
        targetExposureEv_ = 0.0f;
        exposureDirection_ = 0;
        autoExposure_ = false;
        exposureToggleHeld_ = false;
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
        if (title != SDL_GetWindowTitle(window_))
            SDL_SetWindowTitle(window_, title.c_str());
    }

    void VulkanRenderer::UpdateExposureControls(const bool* keys, bool focused, float delta)
    {
        const bool toggleDown = focused && keys[SDL_SCANCODE_E];
        const bool modeChanged = toggleDown && !exposureToggleHeld_;
        exposureToggleHeld_ = toggleDown;
        if (modeChanged)
        {
            autoExposure_ = !autoExposure_;
            targetExposureEv_ = exposureEv_;
            // Замеры предыдущего автоматического сеанса могли остаться в слотах кадров.
            for (auto& frame : frames_)
                frame.exposureSamplePending = false;
            UpdateExposureTitle();
        }
        if (!focused || autoExposure_ || modeChanged)
        {
            exposureDirection_ = 0;
            return;
        }

        const bool brighter = keys[SDL_SCANCODE_EQUALS] || keys[SDL_SCANCODE_KP_PLUS];
        const bool darker = keys[SDL_SCANCODE_MINUS] || keys[SDL_SCANCODE_KP_MINUS];
        const int direction = static_cast<int>(brighter) - static_cast<int>(darker);
        const float previousExposure = exposureEv_;
        if (keys[SDL_SCANCODE_0] || keys[SDL_SCANCODE_KP_0])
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

    VulkanRenderer::SampledTexture
    VulkanRenderer::PrepareTexture(const ImageData& image, RHI::Format format, const char* name)
    {
        SampledTexture sampled;
        sampled.texture = context_.device->CreateTexture(
            {.extent = image.extent,
             .format = format,
             .debugName = name,
             .usage = RHI::TextureUsage::Sampled | RHI::TextureUsage::TransferSrc |
                      RHI::TextureUsage::TransferDst,
             .mipLevels = RHI::GetMipLevelCount(image.extent)});
        sampled.staging = context_.device->CreateBuffer({image.pixels.size(),
                                                         RHI::BufferUsage::TransferSrc,
                                                         RHI::MemoryUsage::CPUToGPU,
                                                         std::string(name) + " staging"});
        std::memcpy(sampled.staging->Map(), image.pixels.data(), image.pixels.size());
        sampled.staging->Flush(0, image.pixels.size());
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
        commands.GenerateMipmaps(*sampled.texture);
        sampled.staging.reset();
    }

    VulkanRenderer::RenderTargets VulkanRenderer::CreateRenderTargets(RHI::Extent2D extent)
    {
        RenderTargets targets;
        targets.depth =
            context_.device->CreateTexture({.extent = extent,
                                            .format = RHI::Format::D32_Float,
                                            .debugName = "Scene depth",
                                            .usage = RHI::TextureUsage::DepthAttachment});
        const RHI::Extent2D bloomExtent{(extent.width + 3) / 4, (extent.height + 3) / 4};
        const auto createColor = [&](RHI::Extent2D size, const char* name)
        {
            return context_.device->CreateTexture(
                {.extent = size,
                 .format = SceneColorFormat,
                 .debugName = name,
                 .usage = RHI::TextureUsage::ColorAttachment | RHI::TextureUsage::Sampled});
        };
        targets.sceneColor = createColor(extent, "Scene HDR color");
        targets.bloom = createColor(bloomExtent, "Bloom highlights");
        targets.bloomScratch = createColor(bloomExtent, "Bloom horizontal blur");
        const auto bindColor = [&](RHI::Texture& texture)
        {
            return context_.device->CreateBindingSet(
                {textureLayout_.get(), &texture, postSampler_.get()});
        };
        targets.sceneInput = bindColor(*targets.sceneColor);
        targets.bloomInput = bindColor(*targets.bloom);
        targets.bloomScratchInput = bindColor(*targets.bloomScratch);
        const std::array<RHI::SampledTextureBinding, 2> compositeInputs{{
            {targets.sceneColor.get(), postSampler_.get()},
            {targets.bloom.get(), postSampler_.get()},
        }};
        targets.compositeInput = context_.device->CreateBindingSet(
            {.layout = compositeLayout_.get(), .sampledTextures = compositeInputs});
        return targets;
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
        lightMarkerPipeline_.reset();
        shadowPipeline_.reset();
        pointShadowPipeline_.reset();
        frames_.clear();
        normalBindings_.reset();
        albedoBindings_.reset();
        materialAndShadowsLayout_.reset();
        compositeLayout_.reset();
        exposureLayout_.reset();
        objectLayout_.reset();
        reflectionMap_ = {};
        normalMap_ = {};
        albedo_ = {};
        textureLayout_.reset();
        shadowSampler_.reset();
        postSampler_.reset();
        sampler_.reset();
        vertexStaging_.reset();
        vertexBuffer_.reset();
        indexStaging_.reset();
        indexBuffer_.reset();
        context_.device.reset();
        context_.swapchain = nullptr;
        compositeFormat_ = RHI::Format::Undefined;
        if (window_)
        {
            SDL_SetWindowTitle(window_, windowTitle_.c_str());
            window_ = nullptr;
        }
    }

    void VulkanRenderer::WaitIdle()
    {
        if (context_.device)
            context_.device->WaitIdle();
    }

    void VulkanRenderer::RenderFrame()
    {
        const auto now = std::chrono::steady_clock::now();
        const float seconds = std::chrono::duration<float>(now - previousFrameTime_).count();
        previousFrameTime_ = now;
        const float delta = std::min(seconds, 0.1f);

        const bool* keys = SDL_GetKeyboardState(nullptr);
        const bool focused = SDL_GetKeyboardFocus() == window_;
        if (focused)
        {
            constexpr float orbitSpeed = 1.1f; // Радианы в секунду.
            constexpr float pitchLimit = 1.35f;
            const int horizontal = static_cast<int>(keys[SDL_SCANCODE_RIGHT]) -
                                   static_cast<int>(keys[SDL_SCANCODE_LEFT]);
            const int vertical =
                static_cast<int>(keys[SDL_SCANCODE_UP]) - static_cast<int>(keys[SDL_SCANCODE_DOWN]);
            cameraYaw_ = std::remainder(cameraYaw_ + horizontal * orbitSpeed * delta,
                                        2.0f * std::numbers::pi_v<float>);
            cameraPitch_ =
                std::clamp(cameraPitch_ + vertical * orbitSpeed * delta, -pitchLimit, pitchLimit);
        }
        UpdateExposureControls(keys, focused, delta);
        if (!focused || !keys[SDL_SCANCODE_SPACE])
            animationSeconds_ += delta;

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
                 .bindingLayouts = {compositeLayout_.get(), exposureLayout_.get()}});
            compositeFormat_ = format;
        }
        const auto extent = target.GetDesc().extent;
        if (frame->frameIndex >= frames_.size())
            frames_.resize(static_cast<std::size_t>(frame->frameIndex) + 1);
        auto& resources = frames_[frame->frameIndex];
        while (resources.objects.size() < DemoScene.size())
        {
            ObjectResources object;
            object.uniforms = context_.device->CreateBuffer({sizeof(SceneUniforms),
                                                             RHI::BufferUsage::Uniform,
                                                             RHI::MemoryUsage::CPUToGPU,
                                                             "Scene object uniforms"});
            object.bindings = context_.device->CreateBindingSet(
                {.layout = objectLayout_.get(), .buffer = object.uniforms.get()});
            resources.objects.push_back(std::move(object));
        }

        auto shadowBefore = RHI::ResourceState::ShaderResource;
        if (!resources.shadowDepth)
        {
            auto shadowDepth = context_.device->CreateTexture(
                {.extent = DemoShadowExtent,
                 .format = RHI::Format::D32_Float,
                 .debugName = "Directional light shadow map",
                 .usage = RHI::TextureUsage::DepthAttachment | RHI::TextureUsage::Sampled});
            auto pointShadowDepth = context_.device->CreateTexture(
                {.extent = DemoPointShadowExtent,
                 .format = RHI::Format::D32_Float,
                 .debugName = "Point light shadow atlas",
                 .usage = RHI::TextureUsage::DepthAttachment | RHI::TextureUsage::Sampled});
            const std::array<RHI::SampledTextureBinding, 3> textures{{
                {reflectionMap_.texture.get(), sampler_.get()},
                {shadowDepth.get(), shadowSampler_.get()},
                {pointShadowDepth.get(), shadowSampler_.get()},
            }};
            resources.materialAndShadows = context_.device->CreateBindingSet(
                {.layout = materialAndShadowsLayout_.get(), .sampledTextures = textures});
            resources.shadowDepth = std::move(shadowDepth);
            resources.pointShadowDepth = std::move(pointShadowDepth);
            shadowBefore = RHI::ResourceState::Undefined;
        }

        auto& targets = resources.targets;
        auto depthBefore = RHI::ResourceState::DepthWrite;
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
        std::memcpy(resources.exposureUniform->Map(), exposure.data(), sizeof(exposure));
        resources.exposureUniform->Flush(0, sizeof(exposure));
        resources.exposureUniform->Unmap();

        const auto camera = MakeDemoCamera(extent, cameraYaw_, cameraPitch_);
        const auto pointLightPositionRange = MakeDemoPointLightPositionRange(animationSeconds_);
        for (std::size_t i = 0; i < DemoScene.size(); ++i)
        {
            const auto uniforms =
                MakeSceneUniforms(DemoScene[i], camera, animationSeconds_, pointLightPositionRange);
            auto& buffer = *resources.objects[i].uniforms;
            std::memcpy(buffer.Map(), &uniforms, sizeof(uniforms));
            buffer.Flush(0, sizeof(uniforms));
            buffer.Unmap();
        }

        auto& commands = *frame->commands;
        if (vertexStaging_)
        {
            commands.CopyBuffer(*vertexStaging_, *vertexBuffer_, sizeof(CubeVertices));
            commands.Barrier(RHI::BufferBarrier{vertexBuffer_.get(),
                                                RHI::ResourceState::CopyDestination,
                                                RHI::ResourceState::VertexBuffer});
            vertexStaging_.reset();
        }
        if (indexStaging_)
        {
            commands.CopyBuffer(*indexStaging_, *indexBuffer_, sizeof(CubeIndices));
            commands.Barrier(RHI::BufferBarrier{indexBuffer_.get(),
                                                RHI::ResourceState::CopyDestination,
                                                RHI::ResourceState::IndexBuffer});
            indexStaging_.reset();
        }
        UploadTexture(commands, albedo_);
        UploadTexture(commands, normalMap_);
        UploadTexture(commands, reflectionMap_);
        const auto bindSceneGeometry = [&]
        {
            commands.BindVertexBuffer(0, *vertexBuffer_);
            commands.BindIndexBuffer(*indexBuffer_, RHI::IndexType::UInt32);
        };
        const auto drawScene = [&](std::uint32_t objectSet, std::uint32_t firstInstance = 0)
        {
            for (const auto& object : resources.objects)
            {
                commands.BindResourceSet(objectSet, *object.bindings);
                commands.DrawIndexed(
                    static_cast<std::uint32_t>(CubeIndices.size()), 0, 0, firstInstance);
            }
        };
        const auto beginShadowPass = [&](RHI::Texture& map, RHI::GraphicsPipeline& pipeline)
        {
            commands.Barrier(
                RHI::TextureBarrier{&map, shadowBefore, RHI::ResourceState::DepthWrite});
            commands.BeginDepthRendering({.texture = &map, .store = true});
            commands.BindPipeline(pipeline);
            bindSceneGeometry();
        };
        const auto endShadowPass = [&](RHI::Texture& map)
        {
            commands.EndRendering();
            commands.Barrier(RHI::TextureBarrier{
                &map, RHI::ResourceState::DepthWrite, RHI::ResourceState::ShaderResource});
        };

        beginShadowPass(*resources.shadowDepth, *shadowPipeline_);
        commands.SetViewportAndScissor(DemoShadowExtent);
        drawScene(0);
        endShadowPass(*resources.shadowDepth);

        beginShadowPass(*resources.pointShadowDepth, *pointShadowPipeline_);
        for (std::uint32_t face = 0; face < DemoPointShadowGrid.width * DemoPointShadowGrid.height;
             ++face)
        {
            const RHI::Offset2D tile{
                (face % DemoPointShadowGrid.width) * DemoPointShadowFaceExtent.width,
                (face / DemoPointShadowGrid.width) * DemoPointShadowFaceExtent.height};
            commands.SetViewportAndScissor(DemoPointShadowFaceExtent, tile);
            drawScene(0, face);
        }
        endShadowPass(*resources.pointShadowDepth);

        using RHI::ResourceState;
        commands.Barrier(RHI::TextureBarrier{
            targets.sceneColor.get(), colorBefore, ResourceState::RenderTarget});
        commands.Barrier(
            RHI::TextureBarrier{targets.depth.get(), depthBefore, ResourceState::DepthWrite});
        commands.BeginRendering(
            *targets.sceneColor, {0.04f, 0.10f, 0.18f, 1.0f}, {targets.depth.get()});
        commands.SetViewportAndScissor(extent);
        commands.BindPipeline(*scenePipeline_);
        commands.BindResourceSet(0, *albedoBindings_);
        commands.BindResourceSet(2, *normalBindings_);
        commands.BindResourceSet(3, *resources.materialAndShadows);
        bindSceneGeometry();
        drawScene(1);

        commands.BindPipeline(*lightMarkerPipeline_);
        commands.BindResourceSet(0, *resources.objects.front().bindings);
        commands.Draw(24 * 3);
        commands.EndRendering();
        const auto makeSampled = [&](RHI::Texture& texture)
        {
            commands.Barrier(RHI::TextureBarrier{
                &texture, ResourceState::RenderTarget, ResourceState::ShaderResource});
        };
        makeSampled(*targets.sceneColor);

        const auto drawFullscreen = [&](RHI::Texture& output,
                                        ResourceState before,
                                        RHI::GraphicsPipeline& pipeline,
                                        RHI::BindingSet& inputs,
                                        bool alternate = false,
                                        RHI::BindingSet* exposureBinding = nullptr)
        {
            commands.Barrier(RHI::TextureBarrier{&output, before, ResourceState::RenderTarget});
            commands.BeginRendering(output, {});
            commands.SetViewportAndScissor(output.GetDesc().extent);
            commands.BindPipeline(pipeline);
            commands.BindResourceSet(0, inputs);
            if (exposureBinding)
                commands.BindResourceSet(1, *exposureBinding);
            commands.Draw(3, alternate ? 3 : 0);
            commands.EndRendering();
        };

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
        drawFullscreen(target,
                       ResourceState::Undefined,
                       *compositePipeline_,
                       *targets.compositeInput,
                       encodeSrgb,
                       resources.exposureBinding.get());
        commands.Barrier(
            RHI::TextureBarrier{&target, ResourceState::RenderTarget, ResourceState::Present});
        context_.device->EndFrame(*context_.swapchain, *frame);
    }
} // namespace Eugenix
