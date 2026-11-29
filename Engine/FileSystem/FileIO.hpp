#pragma once
#include "IFileSystem.hpp"
#include <limits>
#include <string>
#include <vector>

namespace Eugenix
{
    enum class FileWriteMode
    {
        ReplaceExisting,
        CreateOrReplace
    };

    struct MountedPath
    {
        std::string name;
        std::filesystem::path relative;
    };

    [[nodiscard]] bool IsMountName(std::string_view name) noexcept;
    [[nodiscard]] MountedPath ParseMountedPath(const std::filesystem::path& path);
    [[nodiscard]] std::filesystem::path NormalizeMountedPath(const std::filesystem::path& path);
    [[nodiscard]] std::filesystem::path NormalizeFilePath(const std::filesystem::path& path);
    [[nodiscard]] std::filesystem::path
    ResolveFileReference(const std::filesystem::path& fromFile,
                         const std::filesystem::path& reference);

    // Отдельные импортёры могут работать с обычным диском вне приложения.
    [[nodiscard]] std::unique_ptr<IReadFile> OpenReadFile(const std::filesystem::path& path,
                                                          const IFileSystem* fileSystem = nullptr);
    [[nodiscard]] std::vector<std::uint8_t>
    ReadWholeFile(const std::filesystem::path& path,
                  const IFileSystem* fileSystem = nullptr,
                  std::size_t maxBytes = std::numeric_limits<std::size_t>::max());
    void WriteWholeFileAtomic(const std::filesystem::path& path,
                              std::span<const std::uint8_t> data,
                              const IFileSystem* fileSystem = nullptr);
    // Путь уже разрешён файловой системой и проверен относительно точки монтирования.
    void WriteResolvedFileAtomic(const std::filesystem::path& destination,
                                 std::span<const std::uint8_t> data,
                                 FileWriteMode mode = FileWriteMode::ReplaceExisting);
} // namespace Eugenix
