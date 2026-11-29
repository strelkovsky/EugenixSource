#pragma once
#include "Core/ISystem.hpp"
#include <string>
#include <string_view>

namespace Eugenix
{
    class DebugConsole final : public ISystem
    {
    public:
        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;

        void SetOpen(bool open) noexcept;
        void AppendText(std::string_view text);
        void Backspace() noexcept;
        void Submit();
        [[nodiscard]] bool TakeReloadRequest() noexcept;

        [[nodiscard]] bool IsOpen() const noexcept
        {
            return open_;
        }
        [[nodiscard]] bool ShowColliders() const noexcept
        {
            return colliders_;
        }
        [[nodiscard]] bool ShowUseRay() const noexcept
        {
            return useRay_;
        }
        [[nodiscard]] std::string_view GetLine() const noexcept
        {
            return line_;
        }

    private:
        std::string line_;
        bool open_ = false;
        bool colliders_ = false;
        bool useRay_ = false;
        bool reloadRequested_ = false;
    };
} // namespace Eugenix
