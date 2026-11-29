#pragma once

namespace Eugenix
{
    class IInputSystem;
    class IScene;

    class SceneSimulation final
    {
    public:
        static constexpr double TickSeconds = 1.0 / 60.0;

        explicit SceneSimulation(IScene& scene, IInputSystem* input = nullptr) noexcept;

        void Advance(double elapsedSeconds);

    private:
        IScene& scene_;
        IInputSystem* input_;
        double pendingSeconds_ = 0.0;
    };
} // namespace Eugenix
