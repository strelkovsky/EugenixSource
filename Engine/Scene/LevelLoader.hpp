#pragma once
#include "SceneCameraController.hpp"
#include <filesystem>

namespace Eugenix
{
    struct LoadedLevel
    {
        SceneAssets assets;
        std::vector<RenderInstance> instances;
        SceneCameraSpawn camera;
        DirectionalLight directionalLight;
        PointLight pointLight;
    };

    // Переопределение панорамы берётся из аргументов запуска и считается от рабочей папки.
    [[nodiscard]] LoadedLevel LoadLevel(const std::filesystem::path& path,
                                        const std::filesystem::path& environmentOverride = {},
                                        const IFileSystem* files = nullptr);
} // namespace Eugenix
