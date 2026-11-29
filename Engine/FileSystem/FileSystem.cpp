#include "FileSystemModule.hpp"
#include "Core/InterfaceFactory.hpp"
#include "FileIO.hpp"
#include <algorithm>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <unordered_map>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Eugenix
{
    namespace
    {
        std::filesystem::path ResolveExistingPath(const std::filesystem::path& path)
        {
#ifdef _WIN32
            // Запрашиваем итоговый путь по дескриптору, чтобы учесть точки соединения NTFS.
            const HANDLE raw = CreateFileW(path.c_str(),
                                           0,
                                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                           nullptr,
                                           OPEN_EXISTING,
                                           FILE_FLAG_BACKUP_SEMANTICS,
                                           nullptr);
            const auto error = [&path]
            {
                return std::filesystem::filesystem_error(
                    "Cannot resolve mounted path",
                    path,
                    std::error_code(static_cast<int>(GetLastError()), std::system_category()));
            };
            if (raw == INVALID_HANDLE_VALUE)
                throw error();
            const std::unique_ptr<void, decltype(&CloseHandle)> handle(raw, &CloseHandle);
            constexpr DWORD flags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
            const DWORD size = GetFinalPathNameByHandleW(handle.get(), nullptr, 0, flags);
            if (!size)
                throw error();
            std::wstring result(size, L'\0');
            const DWORD length =
                GetFinalPathNameByHandleW(handle.get(), result.data(), size, flags);
            if (!length)
                throw error();
            if (length >= size)
                throw std::runtime_error("Mounted path changed while resolving it");
            result.resize(length);
            return std::filesystem::path(result);
#else
            return std::filesystem::canonical(path);
#endif
        }

        class FileSystem final : public IFileSystem
        {
        public:
            bool Initialize(SystemRegistry&) override
            {
                return true;
            }

            void Shutdown() noexcept override
            {
                const std::scoped_lock guard(mutex_);
                mounts_.clear();
            }

            void Mount(std::string_view name, const std::filesystem::path& directory) override
            {
                if (!IsMountName(name) || directory.empty())
                    throw std::invalid_argument("Invalid mount name or directory");
                const auto root = std::filesystem::absolute(directory).lexically_normal();
                const std::scoped_lock guard(mutex_);
                const auto [mount, added] = mounts_.try_emplace(std::string(name), root);
                if (!added && mount->second != root)
                    throw std::runtime_error("Mount already points to another directory: " +
                                             std::string(name));
            }

            std::unique_ptr<IReadFile> OpenRead(const std::filesystem::path& path) const override
            {
                return OpenReadFile(Resolve(path));
            }

            void WriteAtomic(const std::filesystem::path& path,
                             std::span<const std::uint8_t> data) const override
            {
                if (ParseMountedPath(path).name.empty())
                    WriteWholeFileAtomic(path, data);
                else
                    WriteResolvedFileAtomic(Resolve(path), data);
            }

        private:
            std::filesystem::path Resolve(const std::filesystem::path& path) const
            {
                const auto mounted = ParseMountedPath(path);
                if (mounted.name.empty())
                    return path;

                std::filesystem::path root;
                {
                    const std::scoped_lock guard(mutex_);
                    const auto mount = mounts_.find(mounted.name);
                    if (mount == mounts_.end())
                        throw std::runtime_error("Unknown file mount: " + mounted.name);
                    root = mount->second;
                }
                const auto relative = NormalizeMountedPath(mounted.relative);
                root = ResolveExistingPath(root);
                const auto resolved = ResolveExistingPath((root / relative).make_preferred());
                if (std::mismatch(root.begin(), root.end(), resolved.begin(), resolved.end())
                        .first != root.end())
                    throw std::runtime_error("Resolved file leaves its mount: " + mounted.name);
                return resolved;
            }

            mutable std::mutex mutex_;
            std::unordered_map<std::string, std::filesystem::path> mounts_;
        };
    } // namespace

    void* CreateInterface(const char* name, int* returnCode) noexcept
    {
        if (name && (std::string_view(name) == FileSystemVersion ||
                     std::string_view(name) == "EugenixFileSystem001"))
        {
            static FileSystem fileSystem;
            if (returnCode)
                *returnCode = static_cast<int>(InterfaceResult::Ok);
            return static_cast<IFileSystem*>(&fileSystem);
        }
        if (returnCode)
            *returnCode = static_cast<int>(InterfaceResult::Unsupported);
        return nullptr;
    }
} // namespace Eugenix
