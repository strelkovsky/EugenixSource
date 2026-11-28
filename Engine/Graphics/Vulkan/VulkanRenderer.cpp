#include "VulkanRenderer.hpp"
#include "Core/SystemRegistry.hpp"
#include "Graphics/CubeGeometry.hpp"
#include "Graphics/ImageLoader.hpp"
#include "Platform/IPlatform.hpp"
#include "Platform/SDLPlatform.hpp"
#include "cube_vert.hpp"
#include "cube_frag.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <cstring>
#include <string>
#include <utility>

namespace Eugenix
{
    VulkanRenderer::VulkanRenderer(std::filesystem::path texturePath)
        : texturePath_(std::move(texturePath))
    {
    }

    bool VulkanRenderer::Initialize(SystemRegistry& systems)
    {
        auto* platform = dynamic_cast<SDLPlatform*>(&systems.Get<IPlatform>());
        if (!platform || !platform->GetWindow())
            throw std::runtime_error("Vulkan renderer requires an SDL window");
        context_ = Vulkan::CreateContext(platform->GetWindow());
        vertexShader_ =
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::cube_vert});
        fragmentShader_ =
            context_.device->CreateShader({RHI::ShaderStage::Fragment, Shaders::cube_frag});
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
        auto path = texturePath_;
        if (path.empty())
        {
            const char* basePath = SDL_GetBasePath();
            if (!basePath)
                throw std::runtime_error(std::string("Cannot locate demo assets: ") +
                                         SDL_GetError());
            path =
                std::filesystem::path(std::u8string(basePath, basePath + std::strlen(basePath))) /
                "Assets" / "checker.png";
        }
        const auto image = LoadImage(path);
        const auto mipLevels = RHI::GetMipLevelCount(image.extent);
        texture_ = context_.device->CreateTexture({.extent = image.extent,
                                                   .format = RHI::Format::RGBA8_SRGB,
                                                   .debugName = "Cube texture",
                                                   .usage = RHI::TextureUsage::Sampled |
                                                            RHI::TextureUsage::TransferSrc |
                                                            RHI::TextureUsage::TransferDst,
                                                   .mipLevels = mipLevels});
        textureStaging_ = context_.device->CreateBuffer({image.pixels.size(),
                                                         RHI::BufferUsage::TransferSrc,
                                                         RHI::MemoryUsage::CPUToGPU,
                                                         "Texture staging"});
        std::memcpy(textureStaging_->Map(), image.pixels.data(), image.pixels.size());
        textureStaging_->Flush(0, image.pixels.size());
        textureStaging_->Unmap();
        sampler_ = context_.device->CreateSampler({.addressMode = RHI::AddressMode::ClampToEdge,
                                                   .mipFilter = RHI::Filter::Linear,
                                                   .maxLod = static_cast<float>(mipLevels - 1)});
        textureLayout_ = context_.device->CreateBindingLayout({0});
        textureBindings_ = context_.device->CreateBindingSet(
            {textureLayout_.get(), texture_.get(), sampler_.get()});
        matrixLayout_ = context_.device->CreateBindingLayout(
            {.type = RHI::BindingType::UniformBuffer, .stage = RHI::ShaderStage::Vertex});
        previousFrameTime_ = std::chrono::steady_clock::now();
        animationSeconds_ = 0.0f;
        cameraYaw_ = 0.0f;
        cameraPitch_ = 0.0f;
        return true;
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
        pipeline_.reset();
        frames_.clear();
        matrixLayout_.reset();
        textureBindings_.reset();
        textureLayout_.reset();
        sampler_.reset();
        textureStaging_.reset();
        texture_.reset();
        vertexStaging_.reset();
        vertexBuffer_.reset();
        indexStaging_.reset();
        indexBuffer_.reset();
        fragmentShader_.reset();
        vertexShader_.reset();
        context_.device.reset();
        context_.swapchain = nullptr;
        pipelineFormat_ = RHI::Format::Undefined;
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
        const bool focused = SDL_GetKeyboardFocus() != nullptr;
        if (focused)
        {
            constexpr float orbitSpeed = 1.1f; // Radians per second.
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
        if (!focused || !keys[SDL_SCANCODE_SPACE])
            animationSeconds_ += delta;

        auto* frame = context_.device->BeginFrame(*context_.swapchain);
        if (!frame)
            return;
        auto& target = *frame->backbuffer;
        const auto format = target.GetDesc().format;
        if (!pipeline_ || pipelineFormat_ != format)
        {
            if (pipeline_)
                context_.device->WaitIdle();
            pipeline_ = context_.device->CreateGraphicsPipeline(MakeCubePipelineDesc(
                *vertexShader_, *fragmentShader_, format, *textureLayout_, *matrixLayout_));
            pipelineFormat_ = format;
        }
        const auto extent = target.GetDesc().extent;
        if (frame->frameIndex >= frames_.size())
            frames_.resize(static_cast<std::size_t>(frame->frameIndex) + 1);
        auto& resources = frames_[frame->frameIndex];
        if (!resources.matrices)
        {
            resources.matrices = context_.device->CreateBuffer({sizeof(CubeMatrices),
                                                                RHI::BufferUsage::Uniform,
                                                                RHI::MemoryUsage::CPUToGPU,
                                                                "Cube matrices"});
            resources.matrixBindings = context_.device->CreateBindingSet(
                {.layout = matrixLayout_.get(), .buffer = resources.matrices.get()});
        }

        auto depthBefore = RHI::ResourceState::DepthWrite;
        if (!resources.depth || resources.depth->GetDesc().extent.width != extent.width ||
            resources.depth->GetDesc().extent.height != extent.height)
        {
            resources.depth =
                context_.device->CreateTexture({.extent = extent,
                                                .format = RHI::Format::D32_Float,
                                                .debugName = "Cube depth",
                                                .usage = RHI::TextureUsage::DepthAttachment});
            depthBefore = RHI::ResourceState::Undefined;
        }

        const auto matrices = MakeCubeMatrices(animationSeconds_, extent, cameraYaw_, cameraPitch_);
        std::memcpy(resources.matrices->Map(), &matrices, sizeof(matrices));
        resources.matrices->Flush(0, sizeof(matrices));
        resources.matrices->Unmap();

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
        if (textureStaging_)
        {
            commands.Barrier(RHI::TextureBarrier{texture_.get(),
                                                 RHI::ResourceState::Undefined,
                                                 RHI::ResourceState::CopyDestination});
            commands.CopyBufferToTexture(*textureStaging_, *texture_);
            commands.GenerateMipmaps(*texture_);
            textureStaging_.reset();
        }
        commands.Barrier(RHI::TextureBarrier{
            &target, RHI::ResourceState::Undefined, RHI::ResourceState::RenderTarget});
        commands.Barrier(RHI::TextureBarrier{
            resources.depth.get(), depthBefore, RHI::ResourceState::DepthWrite});
        commands.BeginRendering(target, {0.04f, 0.10f, 0.18f, 1.0f}, {resources.depth.get()});
        commands.SetViewportAndScissor(extent);
        commands.BindPipeline(*pipeline_);
        commands.BindResourceSet(0, *textureBindings_);
        commands.BindResourceSet(1, *resources.matrixBindings);
        commands.BindVertexBuffer(0, *vertexBuffer_);
        commands.BindIndexBuffer(*indexBuffer_, RHI::IndexType::UInt32);
        commands.DrawIndexed(static_cast<std::uint32_t>(CubeIndices.size()));
        commands.EndRendering();
        commands.Barrier(RHI::TextureBarrier{
            &target, RHI::ResourceState::RenderTarget, RHI::ResourceState::Present});
        context_.device->EndFrame(*context_.swapchain, *frame);
    }
} // namespace Eugenix
