#pragma once
#include "Debug/LevelInspection.hpp"
#include "SceneCameraController.hpp"
#include <filesystem>
#include <string_view>
#include <unordered_map>

namespace Eugenix
{
    class IFileSystem;

    enum class LevelTargetKind : std::uint8_t
    {
        Door,
        Relay
    };

    enum class LevelInput : std::uint8_t
    {
        Open,
        Close,
        Toggle,
        Trigger
    };

    struct LevelTarget
    {
        LevelTargetKind kind;
        std::size_t index;
        std::size_t entityIndex;
    };

    struct LevelOutput
    {
        LevelTarget target;
        LevelInput input;
        float delaySeconds = 0.0f;
    };

    struct LevelDoor
    {
        std::size_t firstInstance;
        std::size_t instanceCount;
        std::array<float, 3> closedPosition;
        std::array<float, 3> openPosition;
        float openSeconds;
        std::optional<AxisAlignedBox> collider;
        std::size_t entityIndex;
    };

    struct LevelTrigger
    {
        AxisAlignedBox bounds;
        std::vector<LevelOutput> onEnter;
    };

    struct LevelButton
    {
        AxisAlignedBox bounds;
        std::vector<LevelOutput> onUse;
    };

    struct LevelRelay
    {
        std::vector<LevelOutput> onTrigger;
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
        std::vector<LevelButton> buttons;
        std::vector<LevelRelay> relays;
        std::unordered_map<std::string, LevelTarget> targets;
        std::optional<PlayerMovementSettings> player;
        std::vector<AxisAlignedBox> colliders;
        LevelInspection inspection;
    };

    [[nodiscard]] std::optional<LevelInput> FindLevelInput(LevelTargetKind kind,
                                                           std::string_view input);

    // Переопределение панорамы берётся из аргументов запуска и считается от рабочей папки.
    [[nodiscard]] LoadedLevel LoadLevel(const std::filesystem::path& path,
                                        const std::filesystem::path& environmentOverride = {},
                                        const IFileSystem* files = nullptr);
} // namespace Eugenix
