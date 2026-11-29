#pragma once
#include "Core/ISystem.hpp"
#include <array>
#include <string>

union SDL_Event;
struct ImDrawData;
struct ImGuiContext;

namespace Eugenix
{
    class DebugConsole;
    class ILevelInspection;
    class SDLPlatform;

    class ImGuiTools final : public ISystem
    {
    public:
        explicit ImGuiTools(const ILevelInspection* level = nullptr) noexcept;
        bool Initialize(SystemRegistry& systems) override;
        void Shutdown() noexcept override;

        [[nodiscard]] bool ConsumeInputBlock() noexcept;
        [[nodiscard]] ImDrawData* BuildFrame();
        void SetInspectorOpen(bool open) noexcept;

    private:
        void ProcessEvent(const SDL_Event& event);
        void DrawInspector();
        void DrawConsole();

        const ILevelInspection* level_;
        SDLPlatform* platform_ = nullptr;
        DebugConsole* console_ = nullptr;
        ImGuiContext* context_ = nullptr;
        bool inspectorOpen_ = false;
        bool focusConsole_ = false;
        bool consumeNextInput_ = false;
        std::string selected_;
        std::array<char, 129> command_{};
    };
} // namespace Eugenix
