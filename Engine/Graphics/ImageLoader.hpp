#pragma once
#include "Graphics/RHI/RHI.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace Eugenix
{
    class IFileSystem;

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

    // Возвращает плотно упакованные RGBA8, начиная с верхней строки.
    ImageData LoadImage(const std::filesystem::path& path, const IFileSystem* files = nullptr);
    ImageData DecodeImage(std::span<const std::uint8_t> encoded, std::string_view label);
    EnvironmentMap LoadHdrPanorama(const std::filesystem::path& path,
                                   const IFileSystem* files = nullptr);
    std::uint8_t SampleImageChannel(const ImageData& image,
                                    RHI::Extent2D outputExtent,
                                    std::uint32_t x,
                                    std::uint32_t y,
                                    std::uint32_t channel);
} // namespace Eugenix
