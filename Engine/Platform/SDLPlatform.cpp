#include "SDLPlatform.hpp"
#include <iostream>
#include <utility>
namespace Eugenix
{
    SDLPlatform::SDLPlatform(WindowDesc desc) : desc_(std::move(desc))
    {
    }
    bool SDLPlatform::Initialize(SystemRegistry&)
    {
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            std::cerr << "SDL init failed: " << SDL_GetError() << '\n';
            return false;
        }
        initialized_ = true;
        window_ = SDL_CreateWindow(desc_.title.c_str(), desc_.width, desc_.height, desc_.flags);
        if (!window_)
            std::cerr << "Window creation failed: " << SDL_GetError() << '\n';
        return window_ != nullptr;
    }
    void SDLPlatform::Shutdown() noexcept
    {
        if (window_)
        {
            SDL_DestroyWindow(window_);
            window_ = nullptr;
        }
        if (initialized_)
        {
            SDL_Quit();
            initialized_ = false;
        }
    }
    void SDLPlatform::PollEvents()
    {
        SDL_Event event{};
        while (SDL_PollEvent(&event))
        {
            if (event.type == SDL_EVENT_QUIT || (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                                                 event.window.windowID == SDL_GetWindowID(window_)))
                shouldClose_ = true;
        }
    }
    WindowSize SDLPlatform::GetFramebufferSize() const
    {
        int width = 0, height = 0;
        if (!window_ || !SDL_GetWindowSizeInPixels(window_, &width, &height))
            return {};
        return {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    }
} // namespace Eugenix
