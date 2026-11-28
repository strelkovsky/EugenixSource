#pragma once
#include "Graphics/Scene.hpp"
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
        explicit DemoScene(DemoMaterialPaths paths = {});

        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        [[nodiscard]] const SceneAssets& GetAssets() const noexcept override;
        [[nodiscard]] SceneFrame Update(const SceneFrameInput& input) override;

    private:
        DemoMaterialPaths paths_;
        SceneAssets assets_;
        std::vector<RenderInstance> instances_;
        float yaw_ = 0.16f;
        float pitch_ = 0.38f;
    };
} // namespace Eugenix
