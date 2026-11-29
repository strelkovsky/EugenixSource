#pragma once
#include "Graphics/Scene.hpp"
#include <filesystem>

namespace Eugenix
{
    class IFileSystem;
    class ResourceCache;

    struct GltfModel
    {
        std::vector<Mesh> meshes;
        std::vector<Material> materials;
        std::vector<RenderInstance> instances;
    };

    // Загружает статические непрозрачные модели из выбранной сцены glTF 2.0.
    [[nodiscard]] GltfModel
    LoadGltf(const std::filesystem::path& path, const IFileSystem* files, ResourceCache& resources);
} // namespace Eugenix
