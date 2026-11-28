#pragma once
#include "Graphics/RHI/RHI.hpp"
#include <cstdint>
#include <filesystem>
#include <vector>

namespace Eugenix
{
    struct ImageData
    {
        RHI::Extent2D extent;
        std::vector<std::uint8_t> pixels;
    };

    // Returns tightly packed RGBA8, with the top row first.
    ImageData LoadImage(const std::filesystem::path& path);
} // namespace Eugenix
