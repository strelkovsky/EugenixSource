#include "ResourceCache.hpp"
#include "FileSystem/FileIO.hpp"
#include "GltfLoader.hpp"
#include "ImageLoader.hpp"
#include <type_traits>
#include <utility>

namespace Eugenix
{
    ResourceCache::ResourceCache(SceneAssets& assets, const IFileSystem* files)
        : assets_(assets), files_(files)
    {
    }

    std::span<const RenderInstance>
    ResourceCache::LoadModel(const std::filesystem::path& path,
                             std::shared_ptr<const SkeletalAnimation>* animation)
    {
        auto key = NormalizeFilePath(path);
        if (const auto model = models_.find(key); model != models_.end())
        {
            if (animation)
                *animation = model->second.animation;
            return model->second.instances;
        }

        auto model = LoadGltf(key, files_, *this);
        const auto meshBase = assets_.meshes.size();
        const auto materialBase = assets_.materials.size();
        assets_.meshes.reserve(meshBase + model.meshes.size());
        assets_.materials.reserve(materialBase + model.materials.size());
        for (auto& instance : model.instances)
        {
            instance.mesh += meshBase;
            instance.material += materialBase;
        }

        // После добавления записи перенос ресурсов в зарезервированные массивы не бросает
        // исключений.
        static_assert(std::is_nothrow_move_constructible_v<Mesh> &&
                      std::is_nothrow_move_constructible_v<Material>);
        const auto entry =
            models_
                .emplace(std::move(key),
                         CachedModel{std::move(model.instances), std::move(model.animation)})
                .first;
        for (auto& mesh : model.meshes)
            assets_.meshes.push_back(std::move(mesh));
        for (auto& material : model.materials)
            assets_.materials.push_back(std::move(material));
        if (animation)
            *animation = entry->second.animation;
        return entry->second.instances;
    }

    const ImageData& ResourceCache::LoadTexture(const std::filesystem::path& path)
    {
        auto key = NormalizeFilePath(path);
        if (const auto texture = textures_.find(key); texture != textures_.end())
            return texture->second;
        auto image = LoadImage(key, files_);
        return textures_.emplace(std::move(key), std::move(image)).first->second;
    }

    void ResourceCache::LoadEnvironment(const std::filesystem::path& path)
    {
        assets_.environment = LoadHdrPanorama(NormalizeFilePath(path), files_);
    }
} // namespace Eugenix
