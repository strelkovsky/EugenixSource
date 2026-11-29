#include "SceneSimulation.hpp"
#include "Graphics/Scene.hpp"
#include "Input/IInputSystem.hpp"
#include <algorithm>

namespace Eugenix
{
    SceneSimulation::SceneSimulation(IScene& scene, IInputSystem* input) noexcept
        : scene_(scene), input_(input)
    {
    }

    void SceneSimulation::Advance(double elapsedSeconds)
    {
        // После долгой паузы догоняем максимум шесть тиков за проход.
        constexpr double maxElapsedSeconds = 6 * TickSeconds;
        pendingSeconds_ += std::clamp(elapsedSeconds, 0.0, maxElapsedSeconds);
        while (pendingSeconds_ >= TickSeconds)
        {
            scene_.Tick({.deltaSeconds = static_cast<float>(TickSeconds),
                         .camera = input_ ? input_->TakeCameraInput() : SceneCameraInput{},
                         .pauseAnimation =
                             input_ && input_->GetFrame().IsHeld(InputAction::PauseAnimation)});
            pendingSeconds_ -= TickSeconds;
        }
    }
} // namespace Eugenix
