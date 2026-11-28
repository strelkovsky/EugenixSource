#include "ImageLoader.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <stdexcept>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_HDR
#include <stb_image.h>

namespace Eugenix
{
    namespace
    {
        std::string ImageLabel(const std::filesystem::path& path)
        {
            const auto utf8 = path.u8string();
            return {utf8.begin(), utf8.end()};
        }

        std::vector<stbi_uc> ReadImageFile(const std::filesystem::path& path,
                                           const std::string& label)
        {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            if (!file)
                throw std::runtime_error("Cannot open image: " + label);
            const auto size = file.tellg();
            if (size <= 0 || size > std::numeric_limits<int>::max())
                throw std::runtime_error("Invalid image file size: " + label);

            std::vector<stbi_uc> encoded(static_cast<std::size_t>(size));
            file.seekg(0);
            if (!file.read(reinterpret_cast<char*>(encoded.data()),
                           static_cast<std::streamsize>(size)))
                throw std::runtime_error("Cannot read image: " + label);
            return encoded;
        }

        std::runtime_error DecodeError(std::string_view label)
        {
            const char* reason = stbi_failure_reason();
            return std::runtime_error("Cannot decode image " + std::string(label) + ": " +
                                      (reason ? reason : "unsupported or corrupt image"));
        }
    } // namespace

    ImageData LoadImage(const std::filesystem::path& path)
    {
        const auto label = ImageLabel(path);
        return DecodeImage(ReadImageFile(path, label), label);
    }

    ImageData DecodeImage(std::span<const std::uint8_t> encoded, std::string_view label)
    {
        if (encoded.empty() || encoded.size() > std::numeric_limits<int>::max())
            throw std::runtime_error("Invalid image data size: " + std::string(label));
        const auto size = static_cast<int>(encoded.size());
        if (stbi_is_hdr_from_memory(encoded.data(), size))
            throw std::runtime_error("Expected an 8-bit image: " + std::string(label));

        int width = 0;
        int height = 0;
        std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
            stbi_load_from_memory(encoded.data(), size, &width, &height, nullptr, STBI_rgb_alpha),
            stbi_image_free);
        if (!pixels)
            throw DecodeError(label);

        const auto byteCount = static_cast<std::size_t>(width) * height * STBI_rgb_alpha;
        return {{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)},
                {pixels.get(), pixels.get() + byteCount}};
    }

    EnvironmentMap LoadHdrPanorama(const std::filesystem::path& path)
    {
        const auto label = ImageLabel(path);
        const auto encoded = ReadImageFile(path, label);
        const auto size = static_cast<int>(encoded.size());
        if (!stbi_is_hdr_from_memory(encoded.data(), size))
            throw std::runtime_error("Expected a Radiance HDR panorama: " + label);

        // Читаем RGBE прямо в линейный RGB, сохраняя яркость выше 1.
        int width = 0;
        int height = 0;
        std::unique_ptr<float, decltype(&stbi_image_free)> pixels(
            stbi_loadf_from_memory(encoded.data(), size, &width, &height, nullptr, STBI_rgb),
            stbi_image_free);
        if (!pixels)
            throw DecodeError(label);

        EnvironmentMap panorama{
            .extent = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)}};
        panorama.radiance.resize(static_cast<std::size_t>(width) * height);
        const auto* rgb = pixels.get();
        for (auto& color : panorama.radiance)
        {
            color = {rgb[0], rgb[1], rgb[2]};
            rgb += STBI_rgb;
        }
        return panorama;
    }

    std::uint8_t SampleImageChannel(const ImageData& image,
                                    RHI::Extent2D outputExtent,
                                    std::uint32_t x,
                                    std::uint32_t y,
                                    std::uint32_t channel)
    {
        const auto& extent = image.extent;
        const auto sample = [&](std::uint32_t column, std::uint32_t row)
        {
            return image
                .pixels[(static_cast<std::size_t>(row) * extent.width + column) * 4 + channel];
        };
        if (extent.width == outputExtent.width && extent.height == outputExtent.height)
            return sample(x, y);

        // Повторяем линейную фильтрацию с прижатием координат к краю.
        const double u = std::clamp((x + 0.5) * extent.width / outputExtent.width - 0.5,
                                    0.0,
                                    static_cast<double>(extent.width - 1));
        const double v = std::clamp((y + 0.5) * extent.height / outputExtent.height - 0.5,
                                    0.0,
                                    static_cast<double>(extent.height - 1));
        const auto left = static_cast<std::uint32_t>(u);
        const auto top = static_cast<std::uint32_t>(v);
        const auto right = std::min(left + 1, extent.width - 1);
        const auto bottom = std::min(top + 1, extent.height - 1);
        const auto topValue = std::lerp(sample(left, top), sample(right, top), u - left);
        const auto bottomValue = std::lerp(sample(left, bottom), sample(right, bottom), u - left);
        return static_cast<std::uint8_t>(std::lround(std::lerp(topValue, bottomValue, v - top)));
    }

} // namespace Eugenix
