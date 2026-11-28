#include "ImageLoader.hpp"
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
#include <stb_image.h>

namespace Eugenix
{
    ImageData LoadImage(const std::filesystem::path& path)
    {
        const auto utf8 = path.u8string();
        const std::string label(utf8.begin(), utf8.end());
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file)
            throw std::runtime_error("Cannot open image: " + label);
        const auto size = file.tellg();
        if (size <= 0 || size > std::numeric_limits<int>::max())
            throw std::runtime_error("Invalid image file size: " + label);

        std::vector<stbi_uc> encoded(static_cast<std::size_t>(size));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(encoded.data()), static_cast<std::streamsize>(size)))
            throw std::runtime_error("Cannot read image: " + label);

        int width = 0;
        int height = 0;
        std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
            stbi_load_from_memory(encoded.data(),
                                  static_cast<int>(encoded.size()),
                                  &width,
                                  &height,
                                  nullptr,
                                  STBI_rgb_alpha),
            stbi_image_free);
        if (!pixels)
        {
            const char* reason = stbi_failure_reason();
            throw std::runtime_error("Cannot decode image " + label + ": " +
                                     (reason ? reason : "unsupported or corrupt image"));
        }

        const auto byteCount = static_cast<std::size_t>(width) * height * STBI_rgb_alpha;
        return {{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)},
                {pixels.get(), pixels.get() + byteCount}};
    }
} // namespace Eugenix
