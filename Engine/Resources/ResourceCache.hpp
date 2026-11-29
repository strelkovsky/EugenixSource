#pragma once
#include "Graphics/Scene.hpp"
#include <filesystem>
#include <unordered_map>

namespace Eugenix
{
    class IFileSystem;

    // Кэш одной сборки сцены. Индексы моделей относятся к её SceneAssets.
    class ResourceCache final
    {
    public:
        explicit ResourceCache(SceneAssets& assets, const IFileSystem* files = nullptr);
        ResourceCache(const ResourceCache&) = delete;
        ResourceCache& operator=(const ResourceCache&) = delete;

        [[nodiscard]] std::span<const RenderInstance> LoadModel(const std::filesystem::path& path);
        [[nodiscard]] const ImageData& LoadTexture(const std::filesystem::path& path);
        void LoadEnvironment(const std::filesystem::path& path);

    private:
        SceneAssets& assets_;
        const IFileSystem* files_;
        std::unordered_map<std::filesystem::path, std::vector<RenderInstance>> models_;
        std::unordered_map<std::filesystem::path, ImageData> textures_;
    };
} // namespace Eugenix
