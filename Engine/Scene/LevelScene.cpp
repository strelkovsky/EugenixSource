#include "LevelScene.hpp"
#include <utility>

namespace Eugenix
{
    LevelScene::LevelScene(std::filesystem::path path, std::filesystem::path environmentOverride)
        : path_(std::move(path)), environmentOverride_(std::move(environmentOverride))
    {
    }

    bool LevelScene::Initialize(SystemRegistry&)
    {
        level_ = LoadLevel(path_, environmentOverride_);
        camera_.Reset(level_.camera);
        return true;
    }

    void LevelScene::Shutdown() noexcept
    {
        level_ = {};
    }

    const SceneAssets& LevelScene::GetAssets() const noexcept
    {
        return level_.assets;
    }

    SceneFrame LevelScene::Update(const SceneFrameInput& input)
    {
        return {
            level_.instances, camera_.Update(input), level_.directionalLight, level_.pointLight};
    }
} // namespace Eugenix
