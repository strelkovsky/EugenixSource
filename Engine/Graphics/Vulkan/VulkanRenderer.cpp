#include "VulkanRenderer.hpp"
#include "Core/SystemRegistry.hpp"
#include "Graphics/TriangleGeometry.hpp"
#include "Graphics/ImageLoader.hpp"
#include "Platform/IPlatform.hpp"
#include "Platform/SDLPlatform.hpp"
#include "triangle_vert.hpp"
#include "triangle_frag.hpp"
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
            context_.device->CreateShader({RHI::ShaderStage::Vertex, Shaders::triangle_vert});
        fragmentShader_ =
            context_.device->CreateShader({RHI::ShaderStage::Fragment, Shaders::triangle_frag});
        vertexBuffer_ =
            context_.device->CreateBuffer({sizeof(TriangleVertices),
                                           RHI::BufferUsage::Vertex | RHI::BufferUsage::TransferDst,
                                           RHI::MemoryUsage::GPUOnly,
                                           "Triangle vertices"});
        vertexStaging_ = context_.device->CreateBuffer({sizeof(TriangleVertices),
                                                        RHI::BufferUsage::TransferSrc,
                                                        RHI::MemoryUsage::CPUToGPU,
                                                        "Triangle staging"});
        std::memcpy(vertexStaging_->Map(), TriangleVertices.data(), sizeof(TriangleVertices));
        vertexStaging_->Flush(0, sizeof(TriangleVertices));
        vertexStaging_->Unmap();
        indexBuffer_ =
            context_.device->CreateBuffer({sizeof(TriangleIndices),
                                           RHI::BufferUsage::Index | RHI::BufferUsage::TransferDst,
                                           RHI::MemoryUsage::GPUOnly,
                                           "Triangle indices"});
        indexStaging_ = context_.device->CreateBuffer({sizeof(TriangleIndices),
                                                       RHI::BufferUsage::TransferSrc,
                                                       RHI::MemoryUsage::CPUToGPU,
                                                       "Triangle index staging"});
        std::memcpy(indexStaging_->Map(), TriangleIndices.data(), sizeof(TriangleIndices));
        indexStaging_->Flush(0, sizeof(TriangleIndices));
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
                                                   .debugName = "Triangle texture",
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
        auto* frame = context_.device->BeginFrame(*context_.swapchain);
        if (!frame)
            return;
        auto& target = *frame->backbuffer;
        const auto format = target.GetDesc().format;
        if (!pipeline_ || pipelineFormat_ != format)
        {
            if (pipeline_)
                context_.device->WaitIdle();
            pipeline_ = context_.device->CreateGraphicsPipeline(MakeTrianglePipelineDesc(
                *vertexShader_, *fragmentShader_, format, *textureLayout_));
            pipelineFormat_ = format;
        }
        auto& commands = *frame->commands;
        if (vertexStaging_)
        {
            commands.CopyBuffer(*vertexStaging_, *vertexBuffer_, sizeof(TriangleVertices));
            commands.Barrier(RHI::BufferBarrier{vertexBuffer_.get(),
                                                RHI::ResourceState::CopyDestination,
                                                RHI::ResourceState::VertexBuffer});
            vertexStaging_.reset();
        }
        if (indexStaging_)
        {
            commands.CopyBuffer(*indexStaging_, *indexBuffer_, sizeof(TriangleIndices));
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
        commands.BeginRendering(target, {0.04f, 0.10f, 0.18f, 1.0f});
        commands.SetViewportAndScissor(context_.swapchain->GetExtent());
        commands.BindPipeline(*pipeline_);
        commands.BindResourceSet(0, *textureBindings_);
        commands.BindVertexBuffer(0, *vertexBuffer_);
        commands.BindIndexBuffer(*indexBuffer_, RHI::IndexType::UInt32);
        commands.DrawIndexed(static_cast<std::uint32_t>(TriangleIndices.size()));
        commands.EndRendering();
        commands.Barrier(RHI::TextureBarrier{
            &target, RHI::ResourceState::RenderTarget, RHI::ResourceState::Present});
        context_.device->EndFrame(*context_.swapchain, *frame);
    }
} // namespace Eugenix
