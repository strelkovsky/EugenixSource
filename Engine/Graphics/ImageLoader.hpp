#pragma once
#include "Graphics/RHI/RHI.hpp"
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace Eugenix
{
    struct ImageData
    {
        RHI::Extent2D extent;
        std::vector<std::uint8_t> pixels;
    };

    // Возвращает плотно упакованные RGBA8, начиная с верхней строки.
    ImageData LoadImage(const std::filesystem::path& path);
    ImageData DecodeImage(std::span<const std::uint8_t> encoded, std::string_view label);
    std::uint8_t SampleImageChannel(const ImageData& image,
                                    RHI::Extent2D outputExtent,
                                    std::uint32_t x,
                                    std::uint32_t y,
                                    std::uint32_t channel);
} // namespace Eugenix
