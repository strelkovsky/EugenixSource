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
        std::filesystem::path path_;
        std::filesystem::path environmentOverride_;
        LoadedLevel level_;
        SceneCameraController camera_;
    };
} // namespace Eugenix
