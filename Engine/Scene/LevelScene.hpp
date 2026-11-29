#pragma once
#include "Core/Log.hpp"
#include "LevelLoader.hpp"
#include <map>

namespace Eugenix
{
    class LevelScene final : public IScene, public ILevelIoEditing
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

        void CheckTriggers(const std::array<float, 3>& position,
                           const std::array<float, 3>& initialPosition,
                           double elapsed);
        void UseButton(double at);
        void EmitOutputs(std::span<const LevelOutput> outputs, double at);
        void DispatchInputs(double until);
        void UpdateDoor(std::size_t index, double until);

        std::filesystem::path path_;
        std::filesystem::path environmentOverride_;
        LogFunction log_;
        const IFileSystem* files_ = nullptr;
        LoadedLevel level_;
        std::vector<std::size_t> editedEntities_;
        std::vector<std::size_t> editedConnections_;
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
