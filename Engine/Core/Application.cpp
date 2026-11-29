#include "Application.hpp"
#include "SceneSimulation.hpp"
#include "Graphics/IRenderer.hpp"
#include "Graphics/Scene.hpp"
#include "Input/IInputSystem.hpp"
#include "Platform/IPlatform.hpp"
#include <chrono>
#include <optional>
#include <thread>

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
            auto* input = systems_.TryGet<IInputSystem>();
            std::optional<SceneSimulation> simulation;
            if (auto* scene = systems_.TryGet<IScene>())
                simulation.emplace(*scene, input);
            auto previous = std::chrono::steady_clock::now();
            while (!platform.ShouldClose())
            {
                platform.PollEvents();
                if (platform.ShouldClose())
                    break;
                if (input)
                    input->Update();
                const auto now = std::chrono::steady_clock::now();
                if (simulation)
                    simulation->Advance(std::chrono::duration<double>(now - previous).count());
                previous = now;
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
