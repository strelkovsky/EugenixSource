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
        // Позиция в сохранённом событии. У новой связи позиции ещё нет.
        std::optional<std::size_t> savedIndex;
    };

    struct LevelOutputHistory
    {
        std::vector<LevelOutput> saved;
        bool isArray = false;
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
        std::array<float, 3> openOffset;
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

    struct LevelEntityPlacement
    {
        std::size_t objectIndex = 0;
        std::size_t firstInstance = 0;
        std::size_t instanceCount = 0;
        Transform reference;
        std::optional<AxisAlignedBox> referenceBounds;
        LevelOutputHistory outputHistory;
    };

    struct LoadedLevel
    {
        SceneAssets assets;
        std::vector<RenderInstance> instances;
        SceneCameraSpawn camera;
        std::optional<std::size_t> cameraSpawnEntity;
        DirectionalLight directionalLight;
        PointLight pointLight;
        std::vector<LevelDoor> doors;
        std::vector<LevelTrigger> triggers;
        std::vector<LevelButton> buttons;
        std::vector<LevelRelay> relays;
        std::unordered_map<std::string, LevelTarget> targets;
        std::optional<PlayerMovementSettings> player;
        std::vector<AxisAlignedBox> colliders;
        std::vector<InspectionEntity> entities;
        std::vector<LevelEntityPlacement> placements;
    };

    [[nodiscard]] std::optional<LevelInput> FindLevelInput(LevelTargetKind kind,
                                                           std::string_view input);
    std::vector<LevelOutput>& EntityOutputs(LoadedLevel& level, std::size_t entityIndex);
    const std::vector<LevelOutput>& EntityOutputs(const LoadedLevel& level,
                                                  std::size_t entityIndex);

    // Переопределение панорамы берётся из аргументов запуска и считается от рабочей папки.
    [[nodiscard]] LoadedLevel LoadLevel(const std::filesystem::path& path,
                                        const std::filesystem::path& environmentOverride = {},
                                        const IFileSystem* files = nullptr);

    // Возвращает текущий объём двери, если у неё есть коллизия.
    std::optional<AxisAlignedBox>
    ApplyEntityTransform(LoadedLevel& level,
                         std::size_t index,
                         Transform transform,
                         float doorFraction = 0.0f,
                         const AxisAlignedBox* playerBounds = nullptr);
    void SaveLevelEdits(const std::filesystem::path& path,
                        const IFileSystem* files,
                        LoadedLevel& level,
                        std::span<const std::size_t> editedTransforms,
                        std::span<const std::size_t> editedIoSources);
} // namespace Eugenix
