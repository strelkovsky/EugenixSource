#pragma once
#include "Core/ISystem.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

namespace Eugenix
{
    inline constexpr char FileSystemVersion[] = "EugenixFileSystem002";
    inline constexpr char AssetsMount[] = "assets";

    class IReadFile
    {
    public:
        virtual ~IReadFile() = default;
        [[nodiscard]] virtual std::size_t Size() const noexcept = 0;
        // Читает указанное число байтов с текущей позиции или сообщает об ошибке.
        virtual void ReadExact(std::span<std::uint8_t> destination) = 0;
    };

    class IFileSystem : public ISystem
    {
    public:
        virtual void Mount(std::string_view name, const std::filesystem::path& directory) = 0;
        [[nodiscard]] virtual std::unique_ptr<IReadFile>
        OpenRead(const std::filesystem::path& path) const = 0;
        // Заменяет существующий файл целиком после успешной записи.
        virtual void WriteAtomic(const std::filesystem::path& path,
                                 std::span<const std::uint8_t> data) const = 0;
    };
} // namespace Eugenix
