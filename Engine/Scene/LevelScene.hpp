#pragma once
#include "Core/Log.hpp"
#include "LevelLoader.hpp"
#include <map>
#include <memory>

namespace Eugenix
{
    class LevelScene final : public IScene, public ILevelEntityDuplication
    {
    public:
        explicit LevelScene(std::filesystem::path path,
                            std::filesystem::path environmentOverride = {},
                            LogFunction log = nullptr);

        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        [[nodiscard]] const SceneAssets& GetAssets() const noexcept override;
        void Tick(const SceneTickInput& input) override;
        [[nodiscard]] SceneFrame GetFrame(RHI::Extent2D extent) const override;
        bool Reload(SystemRegistry& systems, IRenderer& renderer) override;
        void CollectDebugBoxes(std::vector<DebugBox>& boxes) const override;
        [[nodiscard]] std::optional<DebugUseRay> GetDebugUseRay() const override;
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
        [[nodiscard]] bool HasUnsavedChanges() const noexcept override;
        void SaveLevel() override;
        // Команда по имени поступает в очередь ближайшего тика.
        bool SendInput(std::string_view target, std::string_view input);

    private:
        struct DoorState
        {
            double progress = 0.0;
            double updatedAt = 0.0;
            bool opening = false;
            std::optional<std::size_t> colliderIndex;
        };

        struct PendingInput
        {
            LevelTarget target;
            LevelInput input;
        };

        struct EntityDraft
        {
            std::unique_ptr<LevelScene> scene;
            std::vector<std::uint8_t> document;
            std::vector<std::uint8_t> diskDocument;
            bool unsaved = true;
        };

        void InitializeLevel(LoadedLevel level);
        [[nodiscard]] const InspectionEntity& EditableEntity(std::string_view name) const;
        template <typename Edit> void StageEntityChange(Edit edit);
        void CheckTriggers(const std::array<float, 3>& position,
                           const std::array<float, 3>& initialPosition,
                           double elapsed);
        void UseButton(double at);
        void EmitOutputs(std::span<const LevelOutput> outputs, double at);
        void DispatchInputs(double until);
        void UpdateDoor(std::size_t index, double until);
        [[nodiscard]] std::pair<std::size_t, std::size_t> LocateConnection(std::size_t index) const;
        [[nodiscard]] LevelOutput
        MakeOutput(std::string_view target, std::string_view input, float delaySeconds) const;
        void MarkIoEdited(std::size_t source);

        std::filesystem::path path_;
        std::filesystem::path environmentOverride_;
        LogFunction log_;
        const IFileSystem* files_ = nullptr;
        LoadedLevel level_;
        std::optional<EntityDraft> entityDraft_;
        std::vector<std::size_t> editedEntities_;
        std::vector<std::size_t> editedIoSources_;
        SceneCameraController camera_;
        std::vector<DoorState> doors_;
        std::vector<AxisAlignedBox> colliders_;
        std::optional<CharacterMovement> player_;
        std::optional<std::array<float, 3>> previousTriggerPosition_;
        std::optional<DebugUseRay> lastUseRay_;
        std::multimap<double, PendingInput> pendingInputs_;
        double simulationSeconds_ = 0.0;
    };
} // namespace Eugenix
