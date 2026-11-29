#pragma once
#include "Scene/SceneCameraController.hpp"
#include <filesystem>

namespace Eugenix
{
    struct DemoMaterialPaths
    {
        std::filesystem::path albedo;
        std::filesystem::path normal;
        std::filesystem::path specular;
        std::filesystem::path roughness;
        std::filesystem::path metallic;
        std::filesystem::path ao;
    };

    class DemoScene final : public IScene
    {
    public:
        explicit DemoScene(DemoMaterialPaths paths = {},
                           std::filesystem::path modelPath = {},
                           std::filesystem::path environmentPath = {});

        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        [[nodiscard]] const SceneAssets& GetAssets() const noexcept override;
        void Tick(const SceneTickInput& input) override;
        [[nodiscard]] SceneFrame GetFrame(RHI::Extent2D extent) const override;

    private:
        DemoMaterialPaths paths_;
        std::filesystem::path modelPath_;
        std::filesystem::path environmentPath_;
        SceneAssets assets_;
        std::vector<RenderInstance> instances_;
        SceneCameraController camera_;
        double animationSeconds_ = 0.0;
    };
} // namespace Eugenix
