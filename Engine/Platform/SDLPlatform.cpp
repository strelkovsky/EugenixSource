#include "SDLPlatform.hpp"
#include "Core/Log.hpp"
#include <memory>
#include <stdexcept>
#include <string_view>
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
            Log(LogLevel::Error, "Platform", std::string("SDL init failed: ") + SDL_GetError());
            return false;
        }
        initialized_ = true;
        window_ = SDL_CreateWindow(desc_.title.c_str(), desc_.width, desc_.height, desc_.flags);
        if (!window_)
            Log(LogLevel::Error,
                "Platform",
                std::string("Window creation failed: ") + SDL_GetError());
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
        inputEvents_.clear();
        const auto windowId = SDL_GetWindowID(window_);
        SDL_Event event{};
        while (SDL_PollEvent(&event))
        {
            if (eventSink_)
                eventSink_(eventSinkData_, event);
            if (event.type == SDL_EVENT_QUIT || (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                                                 event.window.windowID == windowId))
                shouldClose_ = true;
            if ((event.type == SDL_EVENT_KEY_DOWN && event.key.windowID == windowId) ||
                (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.windowID == windowId) ||
                (event.type == SDL_EVENT_WINDOW_FOCUS_LOST && event.window.windowID == windowId))
                inputEvents_.push_back(event);
        }
    }

    void SDLPlatform::SetEventSink(EventSink sink, void* data) noexcept
    {
        eventSink_ = sink;
        eventSinkData_ = data;
    }
    WindowSize SDLPlatform::GetFramebufferSize() const
    {
        int width = 0, height = 0;
        if (!window_ || !SDL_GetWindowSizeInPixels(window_, &width, &height))
            return {};
        return {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    }

    std::filesystem::path SDLPlatform::GetApplicationDataDirectory()
    {
        const char* base = SDL_GetBasePath();
        if (!base)
            throw std::runtime_error(std::string("Cannot locate application data: ") +
                                     SDL_GetError());
        const std::string_view path(base);
        return std::filesystem::path(std::u8string(path.begin(), path.end()));
    }

    std::filesystem::path SDLPlatform::GetUserDataDirectory()
    {
        const std::unique_ptr<char, decltype(&SDL_free)> base(SDL_GetPrefPath("Eugenix", "Eugenix"),
                                                              &SDL_free);
        if (!base)
            throw std::runtime_error(std::string("Cannot locate user data: ") + SDL_GetError());
        const std::string_view path(base.get());
        return std::filesystem::path(std::u8string(path.begin(), path.end()));
    }
} // namespace Eugenix
