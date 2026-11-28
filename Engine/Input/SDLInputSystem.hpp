#pragma once
#include "IInputSystem.hpp"

namespace Eugenix
{
    class SDLPlatform;

    class SDLInputSystem final : public IInputSystem
    {
    public:
        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        void Update() override;
        [[nodiscard]] const InputFrame& GetFrame() const noexcept override;
        [[nodiscard]] SceneCameraInput TakeCameraInput() noexcept override;

    private:
        SDLPlatform* platform_ = nullptr;
        InputFrame frame_;
        SceneCameraInput camera_;
    };
} // namespace Eugenix
