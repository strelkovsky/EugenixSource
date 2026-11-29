#pragma once
#include "IInputSystem.hpp"

namespace Eugenix
{
    class SDLPlatform;
    class ImGuiTools;

    class SDLInputSystem final : public IInputSystem
    {
    public:
        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        void Update() override;
        [[nodiscard]] const InputFrame& GetFrame() const noexcept override;
        [[nodiscard]] SceneCameraInput TakeCameraInput() noexcept override;

    private:
        void SetMouseCapture(bool capture);

        SDLPlatform* platform_ = nullptr;
        ImGuiTools* tools_ = nullptr;
        InputFrame frame_;
        SceneCameraInput camera_;
    };
} // namespace Eugenix
