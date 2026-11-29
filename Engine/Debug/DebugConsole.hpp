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
        void Execute(std::string_view commandLine);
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

    private:
        bool open_ = false;
        bool colliders_ = false;
        bool useRay_ = false;
        bool reloadRequested_ = false;
    };
} // namespace Eugenix
