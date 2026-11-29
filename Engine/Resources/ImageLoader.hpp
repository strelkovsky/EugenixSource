#pragma once
#include "ImageData.hpp"
#include <filesystem>
#include <span>
#include <string_view>

namespace Eugenix
{
    class IFileSystem;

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
