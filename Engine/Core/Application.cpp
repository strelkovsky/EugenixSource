#include "Application.hpp"
#include "Graphics/IRenderer.hpp"
#include "Platform/IPlatform.hpp"
#include <thread>
#include <chrono>

namespace Eugenix
{
    int Application::Run()
    {
        if (!systems_.Initialize())
            return 1;
        try
        {
            auto& platform = systems_.Get<IPlatform>();
            auto& renderer = systems_.Get<IRenderer>();
            while (!platform.ShouldClose())
            {
                platform.PollEvents();
                if (platform.ShouldClose())
                    break;
                renderer.RenderFrame();
                // Until a real renderer provides frame pacing, avoid a busy loop.
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            renderer.WaitIdle();
        }
        catch (...)
        {
            systems_.Shutdown();
            throw;
        }
        systems_.Shutdown();
        return 0;
    }
} // namespace Eugenix
