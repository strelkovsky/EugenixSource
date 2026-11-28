#pragma once
#include "Core/ISystem.hpp"
#include <cstdint>
namespace Eugenix
{
    struct WindowSize
    {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };

    class IPlatform : public ISystem
    {
    public:
        virtual void PollEvents() = 0;
        [[nodiscard]] virtual bool ShouldClose() const = 0;
        [[nodiscard]] virtual WindowSize GetFramebufferSize() const = 0;
    };
} // namespace Eugenix
