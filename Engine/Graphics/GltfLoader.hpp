#pragma once
#include "Graphics/Scene.hpp"
#include <filesystem>

namespace Eugenix
{
    struct GltfModel
    {
        SceneAssets assets;
        std::vector<RenderInstance> instances;
    };

    // Загружает статические непрозрачные модели из выбранной сцены glTF 2.0.
    [[nodiscard]] GltfModel LoadGltf(const std::filesystem::path& path,
                                     const IFileSystem* files = nullptr);

    // Добавляет ресурсы модели и возвращает экземпляры с индексами в общей сцене.
    [[nodiscard]] std::vector<RenderInstance> AppendGltf(SceneAssets& assets,
                                                         const std::filesystem::path& path,
                                                         const IFileSystem* files = nullptr);
} // namespace Eugenix
