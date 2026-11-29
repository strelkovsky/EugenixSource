#include "FileIO.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <stdexcept>

namespace Eugenix
{
    namespace
    {
        std::string PathLabel(const std::filesystem::path& path)
        {
            const auto utf8 = path.u8string();
            return {utf8.begin(), utf8.end()};
        }

        bool IsLowercase(char letter) noexcept
        {
            return letter >= 'a' && letter <= 'z';
        }

        class NativeReadFile final : public IReadFile
        {
        public:
            explicit NativeReadFile(const std::filesystem::path& path)
                : label_(PathLabel(path)), stream_(path, std::ios::binary | std::ios::ate)
            {
                if (!stream_)
                    throw std::runtime_error("Cannot open file: " + label_);
                const std::streamoff size = stream_.tellg();
                if (size < 0 ||
                    static_cast<std::uintmax_t>(size) > std::numeric_limits<std::size_t>::max())
                    throw std::runtime_error("Cannot determine file size: " + label_);
                size_ = remaining_ = static_cast<std::size_t>(size);
                stream_.seekg(0);
                if (!stream_)
                    throw std::runtime_error("Cannot seek in file: " + label_);
            }

            std::size_t Size() const noexcept override
            {
                return size_;
            }

            void ReadExact(std::span<std::uint8_t> destination) override
            {
                if (destination.empty())
                    return;
                if (destination.size() > remaining_ ||
                    destination.size() >
                        static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max()) ||
                    !stream_.read(reinterpret_cast<char*>(destination.data()),
                                  static_cast<std::streamsize>(destination.size())))
                    throw std::runtime_error("Cannot read requested bytes: " + label_);
                remaining_ -= destination.size();
            }

        private:
            std::string label_;
            std::ifstream stream_;
            std::size_t size_ = 0;
            std::size_t remaining_ = 0;
        };

        std::filesystem::path MakeMountedPath(const MountedPath& path)
        {
            std::u8string prefix(path.name.begin(), path.name.end());
            prefix += u8":/";
            return std::filesystem::path(prefix) / NormalizeMountedPath(path.relative);
        }
    } // namespace

    bool IsMountName(std::string_view name) noexcept
    {
        // Имена из одной буквы могут быть дисками Windows.
        return name.size() >= 2 && IsLowercase(name.front()) &&
               std::all_of(name.begin() + 1,
                           name.end(),
                           [](char ch)
                           {
                               return IsLowercase(ch) || (ch >= '0' && ch <= '9') || ch == '_' ||
                                      ch == '-';
                           });
    }

    MountedPath ParseMountedPath(const std::filesystem::path& path)
    {
        if (path.has_root_path())
            return {};
        const auto utf8 = path.generic_u8string();
        const auto colon = utf8.find(u8":/");
        if (colon == std::u8string::npos)
            return {};
        const std::string name(utf8.begin(), utf8.begin() + colon);
        if (!IsMountName(name))
            return {};
        return {name, std::filesystem::path(utf8.substr(colon + 2))};
    }

    std::filesystem::path NormalizeMountedPath(const std::filesystem::path& path)
    {
        if (path.has_root_path() || path.generic_u8string().find(u8':') != std::u8string::npos)
            throw std::invalid_argument("A path inside a mount must be relative");
        const auto normalized = path.lexically_normal();
        if (!normalized.empty() && *normalized.begin() == "..")
            throw std::runtime_error("Virtual path leaves its mount: " + PathLabel(path));
        return normalized;
    }

    std::filesystem::path NormalizeFilePath(const std::filesystem::path& path)
    {
        if (const auto mounted = ParseMountedPath(path); !mounted.name.empty())
            return MakeMountedPath(mounted);
        return std::filesystem::absolute(path).lexically_normal();
    }

    std::filesystem::path ResolveFileReference(const std::filesystem::path& fromFile,
                                               const std::filesystem::path& reference)
    {
        if (const auto target = ParseMountedPath(reference); !target.name.empty())
            return MakeMountedPath(target);
        if (auto base = ParseMountedPath(fromFile); !base.name.empty())
        {
            if (reference.has_root_path())
                return reference.lexically_normal();
            // Нормализуем хвост отдельно, чтобы '..' не удалил имя точки монтирования.
            base.relative = base.relative.parent_path() / reference;
            return MakeMountedPath(base);
        }
        return (std::filesystem::absolute(fromFile).parent_path() / reference).lexically_normal();
    }

    std::unique_ptr<IReadFile> OpenReadFile(const std::filesystem::path& path,
                                            const IFileSystem* fileSystem)
    {
        if (fileSystem)
            return fileSystem->OpenRead(path);
        if (!ParseMountedPath(path).name.empty())
            throw std::runtime_error("Virtual path requires a filesystem: " + PathLabel(path));
        return std::make_unique<NativeReadFile>(path);
    }

    std::vector<std::uint8_t> ReadWholeFile(const std::filesystem::path& path,
                                            const IFileSystem* fileSystem,
                                            std::size_t maxBytes)
    {
        auto file = OpenReadFile(path, fileSystem);
        if (file->Size() > maxBytes)
            throw std::runtime_error("File is too large: " + PathLabel(path));
        std::vector<std::uint8_t> bytes(file->Size());
        file->ReadExact(bytes);
        return bytes;
    }

    void WriteWholeFileAtomic(const std::filesystem::path& path,
                              std::span<const std::uint8_t> data,
                              const IFileSystem* fileSystem)
    {
        if (fileSystem)
        {
            fileSystem->WriteAtomic(path, data);
            return;
        }
        if (!ParseMountedPath(path).name.empty())
            throw std::runtime_error("Virtual path requires a filesystem: " + PathLabel(path));
        WriteResolvedFileAtomic(std::filesystem::canonical(path), data);
    }

    void WriteResolvedFileAtomic(const std::filesystem::path& destination,
                                 std::span<const std::uint8_t> data,
                                 FileWriteMode mode)
    {
        const auto status = std::filesystem::symlink_status(destination);
        const bool existing = std::filesystem::is_regular_file(status);
        if (!existing && (mode == FileWriteMode::ReplaceExisting ||
                          status.type() != std::filesystem::file_type::not_found))
            throw std::runtime_error("Cannot replace non-regular file: " + PathLabel(destination));
        if (data.size() > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max()))
            throw std::runtime_error("File is too large: " + PathLabel(destination));

        // Создаём уникальный каталог рядом с файлом, чтобы замена была на том же томе.
        static std::atomic_uint64_t sequence = 0;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        std::filesystem::path directory;
        do
        {
            directory = destination.parent_path() / (".eugenix-save-" + std::to_string(stamp) +
                                                     "-" + std::to_string(sequence++));
        } while (!std::filesystem::create_directory(directory));
        const auto staged = directory / "data";
        try
        {
            std::ofstream file(staged, std::ios::binary);
            if (!data.empty())
                file.write(reinterpret_cast<const char*>(data.data()),
                           static_cast<std::streamsize>(data.size()));
            file.close();
            if (!file)
                throw std::runtime_error("Cannot write file: " + PathLabel(destination));
            if (existing)
                std::filesystem::permissions(staged, status.permissions());
            std::filesystem::rename(staged, destination);
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove(staged, ignored);
            std::filesystem::remove(directory, ignored);
            throw;
        }
        std::error_code ignored;
        std::filesystem::remove(directory, ignored);
    }
} // namespace Eugenix
