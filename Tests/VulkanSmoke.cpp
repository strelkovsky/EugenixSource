#include "Graphics/Vulkan/VulkanBackend.hpp"
#include "Graphics/TriangleGeometry.hpp"
#include <SDL3/SDL.h>
#include "triangle_vert.hpp"
#include "triangle_frag.hpp"
#include <iostream>
#include <cstring>
#include <stdexcept>

int main()
{
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::cerr << SDL_GetError() << '\n';
        return 1;
    }
    SDL_Window* window =
        SDL_CreateWindow("Vulkan smoke test",
                         320,
                         240,
                         SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    if (!window)
    {
        std::cerr << SDL_GetError() << '\n';
        SDL_Quit();
        return 1;
    }
    int result = 0;
    try
    {
        auto context = Eugenix::Vulkan::CreateContext(window);
        auto vertex = context.device->CreateShader(
            {Eugenix::RHI::ShaderStage::Vertex, Eugenix::Shaders::triangle_vert});
        auto fragment = context.device->CreateShader(
            {Eugenix::RHI::ShaderStage::Fragment, Eugenix::Shaders::triangle_frag});
        const auto byteCount = sizeof(Eugenix::TriangleVertices);
        auto vertexBuffer = context.device->CreateBuffer(
            {byteCount,
             Eugenix::RHI::BufferUsage::Vertex | Eugenix::RHI::BufferUsage::TransferDst |
                 Eugenix::RHI::BufferUsage::TransferSrc,
             Eugenix::RHI::MemoryUsage::GPUOnly,
             "GPU vertex buffer"});
        auto staging = context.device->CreateBuffer({byteCount,
                                                     Eugenix::RHI::BufferUsage::TransferSrc,
                                                     Eugenix::RHI::MemoryUsage::CPUToGPU,
                                                     "Staging buffer"});
        auto readback = context.device->CreateBuffer({byteCount,
                                                      Eugenix::RHI::BufferUsage::TransferDst,
                                                      Eugenix::RHI::MemoryUsage::GPUToCPU,
                                                      "Readback buffer"});
        std::memcpy(staging->Map(), Eugenix::TriangleVertices.data(), byteCount);
        staging->Flush(0, byteCount);
        bool rejected = false;
        try
        {
            staging->Flush(byteCount, 1);
        }
        catch (const std::out_of_range&)
        {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("Out-of-bounds flush was accepted");
        staging->Unmap();
        rejected = false;
        try
        {
            staging->Flush(0, 1);
        }
        catch (const std::out_of_range&)
        {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("Flush of an unmapped buffer was accepted");
        rejected = false;
        try
        {
            (void)vertexBuffer->Map();
        }
        catch (const std::logic_error&)
        {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("GPU-only buffer map was accepted");
        std::unique_ptr<Eugenix::RHI::GraphicsPipeline> pipeline;
        Eugenix::RHI::Format pipelineFormat = Eugenix::RHI::Format::Undefined;
        bool uploadPending = true;
        auto render = [&](bool releaseOnLastFrame)
        {
            for (int i = 0; i < 8; ++i)
            {
                SDL_PumpEvents();
                auto* frame = context.device->BeginFrame(*context.swapchain);
                if (!frame)
                    throw std::runtime_error("Frame was skipped unexpectedly");
                const auto format = frame->backbuffer->GetDesc().format;
                if (!pipeline || pipelineFormat != format)
                {
                    if (pipeline)
                        context.device->WaitIdle();
                    pipeline = context.device->CreateGraphicsPipeline(
                        Eugenix::MakeTrianglePipelineDesc(*vertex, *fragment, format));
                    pipelineFormat = format;
                }
                if (uploadPending)
                {
                    bool invalidCopyRejected = false;
                    try
                    {
                        frame->commands->CopyBuffer(*staging, *vertexBuffer, byteCount + 1);
                    }
                    catch (const std::invalid_argument&)
                    {
                        invalidCopyRejected = true;
                    }
                    if (!invalidCopyRejected)
                        throw std::runtime_error("Out-of-bounds copy was accepted");
                    frame->commands->CopyBuffer(*staging, *vertexBuffer, byteCount);
                    staging.reset();            // The recorded copy retains the native buffer.
                    context.device->WaitIdle(); // A recording frame must keep its resources.
                    frame->commands->Barrier({vertexBuffer.get(),
                                              Eugenix::RHI::ResourceState::CopyDestination,
                                              Eugenix::RHI::ResourceState::CopySource});
                    frame->commands->CopyBuffer(*vertexBuffer, *readback, byteCount);
                    frame->commands->Barrier({vertexBuffer.get(),
                                              Eugenix::RHI::ResourceState::CopyDestination,
                                              Eugenix::RHI::ResourceState::VertexBuffer});
                    frame->commands->Barrier({readback.get(),
                                              Eugenix::RHI::ResourceState::CopyDestination,
                                              Eugenix::RHI::ResourceState::HostRead});
                }
                frame->commands->Barrier({frame->backbuffer,
                                          Eugenix::RHI::ResourceState::Undefined,
                                          Eugenix::RHI::ResourceState::RenderTarget});
                frame->commands->BeginRendering(*frame->backbuffer, {0.04f, 0.10f, 0.18f, 1.0f});
                frame->commands->SetViewportAndScissor(context.swapchain->GetExtent());
                frame->commands->BindPipeline(*pipeline);
                if (uploadPending || (releaseOnLastFrame && i == 7))
                    pipeline.reset(); // The recorded bind keeps the native pipeline alive.
                bool missingBufferRejected = false;
                try
                {
                    frame->commands->Draw(3);
                }
                catch (const std::logic_error&)
                {
                    missingBufferRejected = true;
                }
                if (!missingBufferRejected)
                    throw std::runtime_error("Draw without a vertex buffer was accepted");
                frame->commands->BindVertexBuffer(0, *vertexBuffer);
                if (releaseOnLastFrame && i == 7)
                    vertexBuffer.reset(); // Also exercise destruction before submission.
                frame->commands->Draw(static_cast<std::uint32_t>(Eugenix::TriangleVertices.size()));
                frame->commands->EndRendering();
                frame->commands->Barrier({frame->backbuffer,
                                          Eugenix::RHI::ResourceState::RenderTarget,
                                          Eugenix::RHI::ResourceState::Present});
                context.device->EndFrame(*context.swapchain, *frame);
                if (uploadPending)
                {
                    context.device->WaitIdle();
                    const auto* bytes = readback->Map();
                    readback->Invalidate(0, byteCount);
                    if (std::memcmp(bytes, Eugenix::TriangleVertices.data(), byteCount) != 0)
                        throw std::runtime_error("Staging copy did not preserve vertex data");
                    readback->Unmap();
                    readback.reset();
                    uploadPending = false;
                }
            }
        };
        render(false);
        if (!SDL_SetWindowSize(window, 480, 360) || !SDL_SyncWindow(window))
            throw std::runtime_error(SDL_GetError());
        render(true);
        const auto extent = context.swapchain->GetExtent();
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(window, &width, &height) ||
            extent.width != static_cast<unsigned>(width) ||
            extent.height != static_cast<unsigned>(height))
            throw std::runtime_error("Swapchain extent did not follow window resize");
        // The device destructor waits and releases the last pending frame.
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    SDL_DestroyWindow(window);
    SDL_Quit();
    return result;
}
