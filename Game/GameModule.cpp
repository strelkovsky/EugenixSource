#include "IGameModule.hpp"
#include "Core/InterfaceFactory.hpp"
#include "Core/SystemRegistry.hpp"
#include "DemoScene.hpp"
#include "Scene/LevelScene.hpp"
#include <cstring>
#include <memory>
#include <stdexcept>

namespace Eugenix
{
    namespace
    {
        class GameModule final : public IGameModule, public ILevelInspection
        {
        public:
            void Configure(const GameLaunchOptions& options) override
            {
                if (scene_)
                    throw std::logic_error("Cannot configure a running game module");
                options_ = options;
            }

            bool Initialize(SystemRegistry& systems) override
            {
                if (scene_)
                    throw std::logic_error("Game module is already running");
                if (options_.levelPath.empty())
                {
                    const auto& [albedo, normal, specular, roughness, metallic, ao] =
                        options_.textures;
                    scene_ = std::make_unique<DemoScene>(
                        DemoMaterialPaths{albedo, normal, specular, roughness, metallic, ao},
                        options_.modelPath,
                        options_.environmentPath);
                }
                else
                    scene_ = std::make_unique<LevelScene>(
                        options_.levelPath, options_.environmentPath, options_.log);
                return scene_->Initialize(systems);
            }

            void Shutdown() noexcept override
            {
                if (scene_)
                {
                    scene_->Shutdown();
                    scene_.reset();
                }
            }

            const SceneAssets& GetAssets() const noexcept override
            {
                return scene_->GetAssets();
            }

            void Tick(const SceneTickInput& input) override
            {
                scene_->Tick(input);
            }

            SceneFrame GetFrame(RHI::Extent2D extent) const override
            {
                return scene_->GetFrame(extent);
            }

            bool Reload(SystemRegistry& systems, IRenderer& renderer) override
            {
                return scene_->Reload(systems, renderer);
            }

            void CollectDebugBoxes(std::vector<DebugBox>& boxes) const override
            {
                scene_->CollectDebugBoxes(boxes);
            }

            std::optional<DebugUseRay> GetDebugUseRay() const override
            {
                return scene_->GetDebugUseRay();
            }

            LevelInspection InspectLevel() const override
            {
                if (const auto* level = dynamic_cast<const ILevelInspection*>(scene_.get()))
                    return level->InspectLevel();
                return {};
            }

        private:
            GameLaunchOptions options_;
            std::unique_ptr<IScene> scene_;
        };
    } // namespace

    // У файлового и игрового модулей одно имя экспорта, адрес берётся из нужной библиотеки.
#if defined(_WIN32)
    extern "C" __declspec(dllexport)
#else
    extern "C" __attribute__((visibility("default")))
#endif
    void* CreateInterface(const char* name, int* returnCode) noexcept
    {
        const bool game = name && std::strcmp(name, GameModuleVersion) == 0;
        const bool inspection = name && std::strcmp(name, LevelInspectionVersion) == 0;
        if (returnCode)
            *returnCode = static_cast<int>(game || inspection ? InterfaceResult::Ok
                                                              : InterfaceResult::Unsupported);
        if (!game && !inspection)
            return nullptr;
        static GameModule module;
        if (game)
            return static_cast<IGameModule*>(&module);
        return static_cast<ILevelInspection*>(&module);
    }
} // namespace Eugenix
