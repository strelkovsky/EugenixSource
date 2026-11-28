#pragma once
#include "LevelLoader.hpp"

namespace Eugenix
{
    class LevelScene final : public IScene
    {
    public:
        explicit LevelScene(std::filesystem::path path,
                            std::filesystem::path environmentOverride = {});

        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        [[nodiscard]] const SceneAssets& GetAssets() const noexcept override;
        [[nodiscard]] SceneFrame Update(const SceneFrameInput& input) override;

    private:
        struct DoorState
        {
            float progress = 0.0f;
            float activationFraction = 0.0f;
            bool openRequested = false;
            std::optional<std::size_t> colliderIndex;
        };

        void CheckTriggers(const std::array<float, 3>& position,
                           const std::array<float, 3>& initialPosition);
        void UseButton(const SceneCamera& camera, const std::array<float, 3>& eye);
        void RequestDoorOpen(std::size_t index, float activationFraction);
        void UpdateDoors(float deltaSeconds);

        std::filesystem::path path_;
        std::filesystem::path environmentOverride_;
        LoadedLevel level_;
        SceneCameraController camera_;
        std::vector<DoorState> doors_;
        std::vector<AxisAlignedBox> colliders_;
        std::optional<CharacterMovement> player_;
        std::optional<std::array<float, 3>> previousTriggerPosition_;
    };
} // namespace Eugenix
