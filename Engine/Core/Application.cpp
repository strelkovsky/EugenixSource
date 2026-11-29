#include "Application.hpp"
#include "LevelSession.hpp"
#include "LevelTransition.hpp"
#include "Log.hpp"
#include "SceneSimulation.hpp"
#include "Debug/DebugConsole.hpp"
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
            auto* console = systems_.TryGet<DebugConsole>();
            auto* scene = systems_.TryGet<IScene>();
            std::optional<SceneSimulation> simulation;
            if (scene)
                simulation.emplace(*scene, input);
            auto previous = std::chrono::steady_clock::now();
            while (!platform.ShouldClose())
            {
                platform.PollEvents();
                if (platform.ShouldClose())
                    break;
                if (input)
                    input->Update();
                if (console && console->TakeReloadRequest())
                {
                    try
                    {
                        if (scene && scene->Reload(systems_, renderer))
                        {
                            simulation.emplace(*scene, input);
                            Log(LogLevel::Info, "Level", "Reload complete");
                        }
                        else
                            Log(LogLevel::Warning, "Level", "Reload requires a level file");
                    }
                    catch (const std::exception& error)
                    {
                        Log(LogLevel::Error, "Level", error.what());
                    }
                    previous = std::chrono::steady_clock::now();
                }
                auto request = console ? console->TakeSessionRequest() : std::nullopt;
                if (!request && input)
                {
                    const auto& frame = input->GetFrame();
                    if (frame.WasPressed(InputAction::QuickLoad))
                        request = SessionRequest{SessionOperation::Load};
                    else if (frame.WasPressed(InputAction::QuickSave))
                        request = SessionRequest{SessionOperation::Save};
                }
                if (scene && session_ && request)
                {
                    try
                    {
                        const auto path = saveDirectory_ / ("slot-" + request->slot + ".json");
                        if (request->operation == SessionOperation::Load)
                        {
                            session_->LoadSession(path, systems_, renderer);
                            if (input)
                                (void)input->TakeCameraInput();
                            simulation.emplace(*scene, input);
                            Log(LogLevel::Info, "Session", "Loaded slot " + request->slot);
                        }
                        else if (session_->SaveSession(path))
                            Log(LogLevel::Info, "Session", "Saved slot " + request->slot);
                        else
                            Log(LogLevel::Warning, "Session", "Saving requires a level file");
                    }
                    catch (const std::exception& error)
                    {
                        Log(LogLevel::Error, "Session", error.what());
                    }
                    previous = std::chrono::steady_clock::now();
                }
                const auto now = std::chrono::steady_clock::now();
                if (simulation)
                    simulation->Advance(std::chrono::duration<double>(now - previous).count());
                previous = now;
                if (scene && transition_)
                {
                    try
                    {
                        if (transition_->ApplyPendingLevelChange(systems_, renderer))
                        {
                            simulation.emplace(*scene, input);
                            previous = std::chrono::steady_clock::now();
                        }
                    }
                    catch (const std::exception& error)
                    {
                        Log(LogLevel::Error, "Level transition", error.what());
                        previous = std::chrono::steady_clock::now();
                    }
                }
                renderer.RenderFrame();
                // При пропуске кадра оставляем паузу между опросами событий.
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
