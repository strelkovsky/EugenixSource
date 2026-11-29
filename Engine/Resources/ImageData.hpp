#pragma once
#include "Graphics/RHI/RHI.hpp"
#include <array>
#include <cstdint>
#include <vector>

namespace Eugenix
{
    struct ImageData
    {
        RHI::Extent2D extent;
        std::vector<std::uint8_t> pixels;
    };

    struct EnvironmentMap
    {
        RHI::Extent2D extent;
        // Линейная яркость RGB. Долгота растёт от −π до π, верхняя строка соответствует +Y.
        std::vector<std::array<float, 3>> radiance;
    };
} // namespace Eugenix
