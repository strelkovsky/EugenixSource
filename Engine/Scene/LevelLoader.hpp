#pragma once
#include "SceneCameraController.hpp"
#include <filesystem>

namespace Eugenix
{
    struct LevelDoor
    {
        std::size_t firstInstance;
        std::size_t instanceCount;
        std::array<float, 3> closedPosition;
        std::array<float, 3> openPosition;
        float openSeconds;
        std::optional<AxisAlignedBox> collider;
    };

    struct LevelTrigger
    {
        std::array<float, 3> minimum;
        std::array<float, 3> maximum;
        std::size_t targetDoor = 0;
    };

    struct LoadedLevel
    {
        SceneAssets assets;
        std::vector<RenderInstance> instances;
        SceneCameraSpawn camera;
        DirectionalLight directionalLight;
        PointLight pointLight;
        std::vector<LevelDoor> doors;
        std::vector<LevelTrigger> triggers;
        std::optional<PlayerMovementSettings> player;
        std::vector<AxisAlignedBox> colliders;
    };

    // Переопределение панорамы берётся из аргументов запуска и считается от рабочей папки.
    [[nodiscard]] LoadedLevel LoadLevel(const std::filesystem::path& path,
                                        const std::filesystem::path& environmentOverride = {},
                                        const IFileSystem* files = nullptr);
} // namespace Eugenix
