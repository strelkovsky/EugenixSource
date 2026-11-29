#pragma once
#include "Core/LevelSession.hpp"
#include "Core/Log.hpp"
#include "Core/LevelTransition.hpp"
#include "LevelLoader.hpp"
#include <map>
#include <memory>

namespace Eugenix
{
    class LevelScene final : public IScene,
                             public ILevelEditHistory,
                             public ILevelViewport,
                             public ILevelEntityClasses,
                             public ILevelOutputEditing,
                             public ILevelParameterizedIo,
                             public ILevelSession,
                             public ILevelTransition
    {
    public:
        explicit LevelScene(std::filesystem::path path,
                            std::filesystem::path environmentOverride = {},
                            LogFunction log = nullptr,
                            const EntityClassRegistry* classes = nullptr);

        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        [[nodiscard]] const SceneAssets& GetAssets() const noexcept override;
        void Tick(const SceneTickInput& input) override;
        [[nodiscard]] SceneFrame GetFrame(RHI::Extent2D extent) const override;
        bool Reload(SystemRegistry& systems, IRenderer& renderer) override;
        bool SaveSession(const std::filesystem::path& path) const override;
        void LoadSession(const std::filesystem::path& path,
                         SystemRegistry& systems,
                         IRenderer& renderer) override;
        bool ApplyPendingLevelChange(SystemRegistry& systems, IRenderer& renderer) override;
        void CollectDebugBoxes(std::vector<DebugBox>& boxes) const override;
        [[nodiscard]] std::optional<DebugUseRay> GetDebugUseRay() const override;
        [[nodiscard]] std::optional<std::string>
        PickEntity(const SceneCamera& camera, std::array<float, 2> ndc) const override;
        [[nodiscard]] std::optional<DebugBox>
        GetSelectionBounds(std::string_view name) const override;
        [[nodiscard]] LevelInspection InspectLevel() const override;
        [[nodiscard]] std::optional<Transform>
        GetEditableTransform(std::string_view name) const override;
        void SetEntityTransform(std::string_view name, Transform transform) override;
        void SetConnection(std::size_t index,
                           std::string_view target,
                           std::string_view input,
                           float delaySeconds) override;
        void AddConnection(std::size_t source,
                           std::string_view target,
                           std::string_view input,
                           float delaySeconds) override;
        void RemoveConnection(std::size_t index) override;
        [[nodiscard]] bool CanEditEntities() const noexcept override;
        [[nodiscard]] bool NeedsEntityReload() const noexcept override;
        void AddEntity(const LevelEntityCreation& creation) override;
        void RemoveEntity(std::string_view name) override;
        void RenameEntity(std::string_view name, std::string_view newName) override;
        [[nodiscard]] std::string DuplicateEntity(std::string_view name) override;
        [[nodiscard]] bool CanUndo() const noexcept override;
        [[nodiscard]] bool CanRedo() const noexcept override;
        void Undo() override;
        void Redo() override;
        void SetEditGestureActive(bool active) noexcept override;
        [[nodiscard]] bool HasUnsavedChanges() const noexcept override;
        void SaveLevel() override;
        [[nodiscard]] std::span<const EntityClass* const>
        GetEntityClasses() const noexcept override;
        [[nodiscard]] const EntityClass*
        GetEntityClass(std::string_view name) const noexcept override;
        [[nodiscard]] std::vector<std::string>
        GetEntityProperties(std::string_view name) const override;
        void AddRegisteredEntity(std::string_view type,
                                 const LevelEntityCreation& placement,
                                 std::span<const std::string> properties) override;
        void SetEntityProperties(std::string_view name,
                                 std::span<const std::string> properties) override;
        // Команда по имени поступает в очередь ближайшего тика.
        bool
        SendInput(std::string_view target, std::string_view input, std::string_view parameter = {});
        [[nodiscard]] std::vector<std::string> GetConnectionParameters() const override;
        [[nodiscard]] std::vector<std::string>
        GetAnimationClips(std::string_view target) const override;
        void SetParameterizedConnection(std::size_t index,
                                        std::string_view target,
                                        std::string_view input,
                                        float delaySeconds,
                                        std::string_view parameter) override;
        void AddParameterizedConnection(std::size_t source,
                                        std::string_view event,
                                        std::string_view target,
                                        std::string_view input,
                                        float delaySeconds,
                                        std::string_view parameter) override;
        void AddOutputConnection(std::size_t source,
                                 std::string_view event,
                                 std::string_view target,
                                 std::string_view input,
                                 float delaySeconds) override;

    private:
        struct DoorState
        {
            double progress = 0.0;
            double updatedAt = 0.0;
            bool opening = false;
            bool blockedClosing = false;
            bool motorPlaying = false;
            std::optional<ColliderId> collider;
        };

        struct PendingInput
        {
            LevelTarget target;
            std::string_view input;
            std::string parameter;
        };

        struct DoorPose
        {
            std::array<float, 3> position;
            std::optional<AxisAlignedBox> bounds;
        };

        struct AnimationTransition
        {
            std::vector<AnimationNode> sourcePose;
            double startedAt;
            double duration;
        };

        struct AnimationPlayback
        {
            bool playing = false;
            std::optional<std::size_t> clip;
            double startedAt = 0;
            double stoppedAt = 0;
            std::optional<double> nextEvent;
            std::optional<float> sampledAt;
            std::optional<AnimationTransition> transition;
            std::vector<std::vector<MeshVertex>> vertices;
        };

        using Document = std::shared_ptr<const std::vector<std::uint8_t>>;

        struct EntityDraft
        {
            std::unique_ptr<LevelScene> scene;
            Document document;
            Document diskDocument;
            bool unsaved = true;
        };

        struct EditState
        {
            Document savedDocument;
            Document authoredDocument;
            Document draftDocument;
            Document draftDiskDocument;
            bool draftUnsaved = false;
            std::vector<std::optional<Transform>> transforms;
            std::vector<std::vector<LevelOutput>> outputs;
            std::vector<std::size_t> editedEntities;
            std::vector<LevelEventAddress> editedIoSources;
        };

        void InitializeLevel(LoadedLevel level);
        void PrepareLevel(SystemRegistry& systems);
        void LogLoaded() const;
        [[nodiscard]] std::vector<AudioEmitter> PrepareAudio();
        [[nodiscard]] AudioListener GetAudioListener() const;
        void ReplaceLevel(const std::filesystem::path& path,
                          SystemRegistry& systems,
                          IRenderer& renderer);
        void InstallLevel(LevelScene&& replacement, IRenderer& renderer);
        void BuildMeshBounds();
        [[nodiscard]] AxisAlignedBox GetInstanceBounds(const RenderInstance& instance) const;
        [[nodiscard]] const AxisAlignedBox* InteractionBounds(std::size_t entity) const;
        [[nodiscard]] bool IsInInspector(const InspectionEntity& entity) const;
        [[nodiscard]] LevelScene& EditingScene() noexcept;
        [[nodiscard]] std::unique_ptr<LevelScene> LoadEditorScene(const Document& document) const;
        [[nodiscard]] EditState CaptureEditState();
        [[nodiscard]] std::optional<EditState> PrepareEdit(bool groupable = false);
        void CommitEdit(std::optional<EditState> before);
        void RestoreEditState(EditState state);
        void ApplyEditTransforms(std::span<const std::optional<Transform>> transforms);
        void ApplyEditorTransform(std::size_t index, Transform transform);
        [[nodiscard]] const InspectionEntity& EditableEntity(std::string_view name) const;
        template <typename Edit> void StageEntityChange(Edit edit);
        void CheckTriggers(const std::array<float, 3>& position,
                           const std::array<float, 3>& initialPosition,
                           double elapsed);
        void UseButton(double at);
        void EmitOutputs(std::span<const LevelOutput> outputs, double at);
        void DispatchInputs(double until);
        void ControlAnimation(std::size_t index,
                              AnimationCommand command,
                              std::string_view parameter,
                              double at);
        [[nodiscard]] std::optional<std::size_t> CurrentClip(std::size_t index) const;
        [[nodiscard]] double AnimationTime(std::size_t index, double now) const;
        void EvaluateAnimationPose(std::size_t index,
                                   double now,
                                   std::vector<AnimationNode>& pose) const;
        [[nodiscard]] std::optional<std::size_t> NextAnimationEvent(double until) const;
        void EmitAnimationEvent(std::size_t index);
        void UpdateAnimationPoses(double now);
        void UpdateDoor(std::size_t index, double until);
        [[nodiscard]] DoorPose GetDoorPose(std::size_t index, double progress) const;
        void ApplyDoorPose(std::size_t index, const DoorPose& pose);
        void SetDoorMotor(std::size_t index, bool playing);
        [[nodiscard]] std::pair<LevelEventAddress, std::size_t>
        LocateConnection(std::size_t index) const;
        [[nodiscard]] LevelOutput MakeOutput(std::string_view target,
                                             std::string_view input,
                                             float delaySeconds,
                                             std::string_view parameter = {}) const;
        void MarkIoEdited(LevelEventAddress source);

        std::filesystem::path path_;
        std::filesystem::path environmentOverride_;
        LogFunction log_;
        const IFileSystem* files_ = nullptr;
        IAudioSystem* audio_ = nullptr;
        const EntityClassRegistry* classes_ = nullptr;
        LoadedLevel level_;
        std::vector<AxisAlignedBox> meshBounds_;
        Document savedDocument_;
        std::optional<EntityDraft> entityDraft_;
        std::vector<std::size_t> editedEntities_;
        std::vector<LevelEventAddress> editedIoSources_;
        std::vector<EditState> undo_;
        std::vector<EditState> redo_;
        bool editGestureActive_ = false;
        bool editGestureRecorded_ = false;
        SceneCameraController camera_;
        std::vector<DoorState> doors_;
        std::vector<AnimationPlayback> animations_;
        CollisionWorld collision_;
        std::optional<CharacterMovement> player_;
        std::optional<ColliderId> playerCollider_;
        std::optional<std::array<float, 3>> previousTriggerPosition_;
        std::vector<bool> touchingTriggers_;
        std::optional<DebugUseRay> lastUseRay_;
        std::optional<DebugBox> lastUseHit_;
        std::multimap<double, PendingInput> pendingInputs_;
        std::optional<std::string> pendingLevel_;
        double simulationSeconds_ = 0.0;
    };
} // namespace Eugenix
