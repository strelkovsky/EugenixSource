#include "Graphics/Vulkan/VulkanBackend.hpp"
#include <SDL3/SDL.h>
#include "triangle_vert.hpp"
#include "triangle_frag.hpp"
#include <iostream>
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
        std::unique_ptr<Eugenix::RHI::GraphicsPipeline> pipeline;
        Eugenix::RHI::Format pipelineFormat = Eugenix::RHI::Format::Undefined;
        auto render = [&]()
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
                        {vertex.get(), fragment.get(), format});
                    pipelineFormat = format;
                }
                frame->commands->Barrier({frame->backbuffer,
                                          Eugenix::RHI::ResourceState::Undefined,
                                          Eugenix::RHI::ResourceState::RenderTarget});
                frame->commands->BeginRendering(*frame->backbuffer, {0.04f, 0.10f, 0.18f, 1.0f});
                frame->commands->SetViewportAndScissor(context.swapchain->GetExtent());
                frame->commands->BindPipeline(*pipeline);
                frame->commands->Draw(3);
                frame->commands->EndRendering();
                frame->commands->Barrier({frame->backbuffer,
                                          Eugenix::RHI::ResourceState::RenderTarget,
                                          Eugenix::RHI::ResourceState::Present});
                context.device->EndFrame(*context.swapchain, *frame);
            }
        };
        render();
        if (!SDL_SetWindowSize(window, 480, 360) || !SDL_SyncWindow(window))
            throw std::runtime_error(SDL_GetError());
        render();
        const auto extent = context.swapchain->GetExtent();
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(window, &width, &height) ||
            extent.width != static_cast<unsigned>(width) ||
            extent.height != static_cast<unsigned>(height))
            throw std::runtime_error("Swapchain extent did not follow window resize");
        context.device->WaitIdle();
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
