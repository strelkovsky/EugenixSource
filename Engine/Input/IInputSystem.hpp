#pragma once
#include "Core/ISystem.hpp"
#include "SceneCameraInput.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace Eugenix
{
    enum class InputAction : std::uint8_t
    {
        MoveForward,
        MoveBackward,
        MoveRight,
        MoveLeft,
        OrbitRight,
        OrbitLeft,
        OrbitUp,
        OrbitDown,
        ToggleCamera,
        PauseAnimation,
        ToggleExposure,
        IncreaseExposure,
        DecreaseExposure,
        ResetExposure,
        Use,
        Jump,
        Crouch,
        QuickSave,
        QuickLoad,
        Count
    };

    struct InputActionState
    {
        bool held = false;
        bool pressed = false;
    };

    struct InputFrame
    {
        std::array<InputActionState, static_cast<std::size_t>(InputAction::Count)> actions{};

        [[nodiscard]] bool IsHeld(InputAction action) const noexcept
        {
            return actions[static_cast<std::size_t>(action)].held;
        }

        [[nodiscard]] bool WasPressed(InputAction action) const noexcept
        {
            return actions[static_cast<std::size_t>(action)].pressed;
        }

        [[nodiscard]] int Axis(InputAction positive, InputAction negative) const noexcept
        {
            return static_cast<int>(IsHeld(positive)) - static_cast<int>(IsHeld(negative));
        }
    };

    class IInputSystem : public ISystem
    {
    public:
        virtual void Update() = 0;
        [[nodiscard]] virtual const InputFrame& GetFrame() const noexcept = 0;
        // Нажатия Use и Jump и накопленные смещения мыши передаются ближайшему тику один раз.
        [[nodiscard]] virtual SceneCameraInput TakeCameraInput() noexcept = 0;
    };
} // namespace Eugenix
