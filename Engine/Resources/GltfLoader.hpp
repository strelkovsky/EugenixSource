#pragma once
#include "Graphics/Scene.hpp"
#include <filesystem>
#include <memory>

namespace Eugenix
{
    class IFileSystem;
    class ResourceCache;
    struct SkeletalAnimation;

    struct GltfModel
    {
        std::vector<Mesh> meshes;
        std::vector<Material> materials;
        std::vector<RenderInstance> instances;
        std::shared_ptr<const SkeletalAnimation> animation;
    };

    // Загружает непрозрачные модели и анимации из выбранной сцены glTF 2.0.
    [[nodiscard]] GltfModel
    LoadGltf(const std::filesystem::path& path, const IFileSystem* files, ResourceCache& resources);
} // namespace Eugenix
