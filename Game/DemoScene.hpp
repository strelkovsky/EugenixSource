#pragma once
#include "Graphics/Scene.hpp"
#include <filesystem>
#include <optional>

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
        [[nodiscard]] SceneFrame Update(const SceneFrameInput& input) override;

    private:
        SceneCamera UpdateCamera(const SceneFrameInput& input);

        DemoMaterialPaths paths_;
        std::filesystem::path modelPath_;
        std::filesystem::path environmentPath_;
        SceneAssets assets_;
        std::vector<RenderInstance> instances_;
        float orbitYaw_ = 0.0f;
        float orbitPitch_ = 0.0f;
        float freeYaw_ = 0.0f;
        float freePitch_ = 0.0f;
        std::optional<std::array<float, 3>> freePosition_;
    };
} // namespace Eugenix
