#pragma once
#include "IPlatform.hpp"
#include <SDL3/SDL.h>
#include <filesystem>
#include <span>
#include <string>
#include <vector>
namespace Eugenix
{
    struct WindowDesc
    {
        std::string title = "Eugenix Engine";
        int width = 1280;
        int height = 720;
        SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
    };

    struct SDLInputEvent
    {
        SDL_Event event;
        std::string text;
    };

    class SDLPlatform final : public IPlatform
    {
    public:
        explicit SDLPlatform(WindowDesc desc);
        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        void PollEvents() override;
        [[nodiscard]] bool ShouldClose() const override
        {
            return shouldClose_;
        }

        [[nodiscard]] WindowSize GetFramebufferSize() const override;
        [[nodiscard]] static std::filesystem::path GetApplicationDataDirectory();
        [[nodiscard]] SDL_Window* GetWindow() const noexcept
        {
            return window_;
        }
        [[nodiscard]] std::span<const SDLInputEvent> GetInputEvents() const noexcept
        {
            return inputEvents_;
        }

    private:
        WindowDesc desc_;
        SDL_Window* window_ = nullptr;
        bool shouldClose_ = false;
        std::vector<SDLInputEvent> inputEvents_;
        bool initialized_ = false;
    };
} // namespace Eugenix
