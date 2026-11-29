#include "SDLInputSystem.hpp"
#include "Core/Log.hpp"
#include "Core/SystemRegistry.hpp"
#include "Debug/ImGuiTools.hpp"
#include "Platform/SDLPlatform.hpp"
#include <stdexcept>

namespace Eugenix
{
    namespace
    {
        struct Binding
        {
            InputAction action;
            SDL_Scancode primary;
            SDL_Scancode secondary = SDL_SCANCODE_UNKNOWN;
        };

        constexpr Binding bindings[]{
            {InputAction::MoveForward, SDL_SCANCODE_W},
            {InputAction::MoveBackward, SDL_SCANCODE_S},
            {InputAction::MoveRight, SDL_SCANCODE_D},
            {InputAction::MoveLeft, SDL_SCANCODE_A},
            {InputAction::OrbitRight, SDL_SCANCODE_RIGHT},
            {InputAction::OrbitLeft, SDL_SCANCODE_LEFT},
            {InputAction::OrbitUp, SDL_SCANCODE_UP},
            {InputAction::OrbitDown, SDL_SCANCODE_DOWN},
            {InputAction::ToggleCamera, SDL_SCANCODE_TAB},
            {InputAction::PauseAnimation, SDL_SCANCODE_SPACE},
            {InputAction::ToggleExposure, SDL_SCANCODE_E},
            {InputAction::IncreaseExposure, SDL_SCANCODE_EQUALS, SDL_SCANCODE_KP_PLUS},
            {InputAction::DecreaseExposure, SDL_SCANCODE_MINUS, SDL_SCANCODE_KP_MINUS},
            {InputAction::ResetExposure, SDL_SCANCODE_0, SDL_SCANCODE_KP_0},
            {InputAction::Use, SDL_SCANCODE_F},
            {InputAction::Jump, SDL_SCANCODE_SPACE},
            {InputAction::Crouch, SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL},
            {InputAction::QuickSave, SDL_SCANCODE_F5},
            {InputAction::QuickLoad, SDL_SCANCODE_F9},
        };
    } // namespace

    bool SDLInputSystem::Initialize(SystemRegistry& systems)
    {
        auto* platform = dynamic_cast<SDLPlatform*>(systems.TryGet<IPlatform>());
        if (!platform || !platform->GetWindow())
            throw std::runtime_error("SDL input requires an initialized SDL window");
        platform_ = platform;
        tools_ = systems.TryGet<ImGuiTools>();
        return true;
    }

    void SDLInputSystem::Shutdown() noexcept
    {
        if (platform_)
        {
            if (SDL_GetWindowRelativeMouseMode(platform_->GetWindow()))
                SDL_SetWindowRelativeMouseMode(platform_->GetWindow(), false);
        }
        platform_ = nullptr;
        tools_ = nullptr;
        frame_ = {};
        camera_ = {};
    }

    void SDLInputSystem::SetMouseCapture(bool capture)
    {
        auto* window = platform_->GetWindow();
        if (SDL_GetWindowRelativeMouseMode(window) != capture &&
            !SDL_SetWindowRelativeMouseMode(window, capture))
            Log(LogLevel::Warning,
                "Input",
                std::string("Could not change mouse capture: ") + SDL_GetError());
    }

    void SDLInputSystem::Update()
    {
        auto* window = platform_->GetWindow();
        const bool focused = SDL_GetKeyboardFocus() == window;
        const bool wasCaptured = SDL_GetWindowRelativeMouseMode(window);
        bool resetCapture = !focused;
        bool clicked = false;
        bool escapeHeld = false;
        frame_ = {};
        if (tools_ && tools_->ConsumeInputBlock())
        {
            // Клавиша закрытия инструмента остаётся у интерфейса.
            SetMouseCapture(false);
            camera_ = {.mode = camera_.mode};
            return;
        }
        if (focused)
        {
            // Событие сохраняет короткое нажатие, даже если клавишу уже отпустили.
            for (const auto& event : platform_->GetInputEvents())
            {
                if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
                {
                    frame_ = {};
                    camera_.usePressed = false;
                    camera_.jumpPressed = false;
                    clicked = false;
                    resetCapture = true;
                }
                else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                         event.button.button == SDL_BUTTON_LEFT)
                {
                    clicked = true;
                }
                else if (event.type == SDL_EVENT_KEY_DOWN)
                {
                    const auto key = event.key.scancode;
                    if (key == SDL_SCANCODE_ESCAPE)
                    {
                        resetCapture = true;
                        clicked = false;
                    }
                    if (event.key.repeat || key == SDL_SCANCODE_UNKNOWN ||
                        (key == SDL_SCANCODE_TAB && (event.key.mod & SDL_KMOD_ALT)))
                        continue;
                    for (const auto& binding : bindings)
                        if (key == binding.primary || key == binding.secondary)
                            frame_.actions[static_cast<std::size_t>(binding.action)].pressed = true;
                }
            }
            const bool* keys = SDL_GetKeyboardState(nullptr);
            escapeHeld = keys[SDL_SCANCODE_ESCAPE];
            for (const auto& binding : bindings)
            {
                auto& action = frame_.actions[static_cast<std::size_t>(binding.action)];
                action.held = keys[binding.primary] || (binding.secondary != SDL_SCANCODE_UNKNOWN &&
                                                        keys[binding.secondary]);
            }
        }

        auto mode = camera_.mode;
        if (frame_.WasPressed(InputAction::ToggleCamera))
            mode = mode == CameraMode::Free ? CameraMode::Orbit : CameraMode::Free;
        const auto pending = camera_;
        camera_ = {.mode = mode};

        const bool capture = focused && mode == CameraMode::Free && !escapeHeld &&
                             (clicked || (wasCaptured && !resetCapture));
        SetMouseCapture(capture);
        if (!focused)
            return;

        if (mode == CameraMode::Free)
        {
            camera_.moveForward = frame_.Axis(InputAction::MoveForward, InputAction::MoveBackward);
            camera_.moveRight = frame_.Axis(InputAction::MoveRight, InputAction::MoveLeft);
            camera_.usePressed = pending.usePressed || frame_.WasPressed(InputAction::Use);
            camera_.jumpPressed = pending.jumpPressed || frame_.WasPressed(InputAction::Jump);
            camera_.crouchHeld = frame_.IsHeld(InputAction::Crouch);
            if (capture && SDL_GetWindowRelativeMouseMode(window))
            {
                float x = 0.0f;
                float y = 0.0f;
                SDL_GetRelativeMouseState(&x, &y);
                // При захвате отбрасываем накопившееся движение указателя.
                if (wasCaptured && !resetCapture)
                {
                    camera_.mouseX = pending.mouseX + x;
                    camera_.mouseY = pending.mouseY + y;
                }
            }
        }
        else
        {
            camera_.orbitHorizontal = frame_.Axis(InputAction::OrbitRight, InputAction::OrbitLeft);
            camera_.orbitVertical = frame_.Axis(InputAction::OrbitUp, InputAction::OrbitDown);
        }
    }

    const InputFrame& SDLInputSystem::GetFrame() const noexcept
    {
        return frame_;
    }

    SceneCameraInput SDLInputSystem::TakeCameraInput() noexcept
    {
        const auto input = camera_;
        camera_.mouseX = 0.0f;
        camera_.mouseY = 0.0f;
        camera_.usePressed = false;
        camera_.jumpPressed = false;
        return input;
    }
} // namespace Eugenix
