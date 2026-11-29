#pragma once
#include "Debug/LevelInspection.hpp"
#include "EntityClassRegistry.hpp"
#include "Resources/SkeletalAnimation.hpp"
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
        Relay,
        Registered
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
        std::string_view input;
        float delaySeconds = 0.0f;
        // Позиция в сохранённом событии. У новой связи позиции ещё нет.
        std::optional<std::size_t> savedIndex;
        std::string parameter;
    };

    struct LevelOutputHistory
    {
        std::vector<LevelOutput> saved;
        bool isArray = false;
    };

    struct LevelOutputEventData
    {
        std::string_view name;
        std::vector<LevelOutput> outputs;
        LevelOutputHistory history;
    };

    struct LevelEventAddress
    {
        std::size_t entity;
        std::size_t event;

        bool operator==(const LevelEventAddress&) const = default;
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
        std::size_t entityIndex;
    };

    struct LevelButton
    {
        AxisAlignedBox bounds;
        std::size_t entityIndex;
    };

    struct LevelEntityPlacement
    {
        std::size_t objectIndex = 0;
        std::size_t firstInstance = 0;
        std::size_t instanceCount = 0;
        Transform reference;
        std::optional<AxisAlignedBox> referenceBounds;
        std::vector<LevelOutputEventData> events;
        const EntityClass* entityClass = nullptr;
        std::vector<std::string> properties;
        std::optional<EntitySound> sound;
        std::optional<std::size_t> audioEmitter;
        std::optional<std::size_t> animatedModel;
    };

    struct LevelAnimatedModel
    {
        std::shared_ptr<const SkeletalAnimation> asset;
        std::size_t firstInstance;
        std::optional<AnimationMatrix> modelLocal;
        std::optional<std::size_t> entity;
        std::optional<std::size_t> clip;
        bool loop = false;
        std::optional<float> markerSeconds;
        std::optional<std::size_t> alternateClip;
        std::optional<float> alternateMarkerSeconds;

        [[nodiscard]] std::optional<std::size_t> FindClip(std::string_view name) const;
        [[nodiscard]] std::optional<float> MarkerFor(std::size_t clipIndex) const;
    };

    struct LoadedLevel
    {
        SceneAssets assets;
        std::vector<RenderInstance> instances;
        std::vector<LevelAnimatedModel> animatedModels;
        SceneCameraSpawn camera;
        std::optional<std::size_t> cameraSpawnEntity;
        DirectionalLight directionalLight;
        PointLight pointLight;
        std::vector<LevelDoor> doors;
        std::vector<LevelTrigger> triggers;
        std::vector<LevelButton> buttons;
        std::unordered_map<std::string, LevelTarget> targets;
        std::optional<PlayerMovementSettings> player;
        std::vector<AxisAlignedBox> colliders;
        std::vector<InspectionEntity> entities;
        std::vector<LevelEntityPlacement> placements;
    };

    [[nodiscard]] std::optional<std::string_view>
    FindLevelInput(const LoadedLevel& level, LevelTarget target, std::string_view input);
    void ValidateInputParameter(const LoadedLevel& level,
                                LevelTarget target,
                                std::string_view input,
                                std::string_view parameter);
    [[nodiscard]] std::span<const LevelOutput>
    EntityOutputs(const LoadedLevel& level, std::size_t entityIndex, std::string_view event);

    // Переопределение панорамы берётся из аргументов запуска и считается от рабочей папки.
    [[nodiscard]] LoadedLevel LoadLevel(const std::filesystem::path& path,
                                        const std::filesystem::path& environmentOverride = {},
                                        const IFileSystem* files = nullptr,
                                        const EntityClassRegistry* classes = nullptr);

    // Возвращает текущий объём двери, если у неё есть коллизия.
    std::optional<AxisAlignedBox>
    ApplyEntityTransform(LoadedLevel& level,
                         std::size_t index,
                         Transform transform,
                         float doorFraction = 0.0f,
                         const AxisAlignedBox* playerBounds = nullptr);
} // namespace Eugenix
