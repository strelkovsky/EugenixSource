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
        };

        void CheckTriggers(const std::array<float, 3>& position);
        void UpdateDoors(float deltaSeconds);

        std::filesystem::path path_;
        std::filesystem::path environmentOverride_;
        LoadedLevel level_;
        SceneCameraController camera_;
        std::vector<DoorState> doors_;
        std::optional<std::array<float, 3>> previousCameraPosition_;
    };
} // namespace Eugenix
