#include "IGameModule.hpp"
#include "Core/InterfaceFactory.hpp"
#include "Core/SystemRegistry.hpp"
#include "DemoScene.hpp"
#include "EntityClasses.hpp"
#include "Scene/LevelScene.hpp"
#include <cstring>
#include <memory>
#include <stdexcept>

namespace Eugenix
{
    namespace
    {
        class GameModule final : public IGameModule,
                                 public ILevelEditHistory,
                                 public ILevelViewport,
                                 public ILevelEntityClasses,
                                 public ILevelOutputEditing,
                                 public ILevelParameterizedIo,
                                 public ILevelSession,
                                 public ILevelTransition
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
                if (classes_.Classes().empty())
                    RegisterGameEntityClasses(classes_);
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
                {
                    scene_ = std::make_unique<LevelScene>(
                        options_.levelPath, options_.environmentPath, options_.log, &classes_);
                }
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

            bool ApplyPendingLevelChange(SystemRegistry& systems, IRenderer& renderer) override
            {
                auto* level = Editor();
                return level && level->ApplyPendingLevelChange(systems, renderer);
            }

            bool SaveSession(const std::filesystem::path& path) const override
            {
                const auto* level = Editor();
                return level && level->SaveSession(path);
            }

            void LoadSession(const std::filesystem::path& path,
                             SystemRegistry& systems,
                             IRenderer& renderer) override
            {
                if (auto* level = Editor())
                {
                    level->LoadSession(path, systems, renderer);
                    return;
                }
                auto level = std::make_unique<LevelScene>(
                    std::filesystem::path{}, options_.environmentPath, options_.log, &classes_);
                level->LoadSession(path, systems, renderer);
                scene_->Shutdown();
                scene_ = std::move(level);
            }

            void CollectDebugBoxes(std::vector<DebugBox>& boxes) const override
            {
                scene_->CollectDebugBoxes(boxes);
            }

            std::optional<DebugUseRay> GetDebugUseRay() const override
            {
                return scene_->GetDebugUseRay();
            }

            std::optional<std::string> PickEntity(const SceneCamera& camera,
                                                  std::array<float, 2> ndc) const override
            {
                const auto* viewport = dynamic_cast<const ILevelViewport*>(scene_.get());
                return viewport ? viewport->PickEntity(camera, ndc) : std::nullopt;
            }

            std::optional<DebugBox> GetSelectionBounds(std::string_view name) const override
            {
                const auto* viewport = dynamic_cast<const ILevelViewport*>(scene_.get());
                return viewport ? viewport->GetSelectionBounds(name) : std::nullopt;
            }

            LevelInspection InspectLevel() const override
            {
                if (const auto* level = Editor())
                    return level->InspectLevel();
                return {};
            }

            std::optional<Transform> GetEditableTransform(std::string_view name) const override
            {
                const auto* level = Editor();
                return level ? level->GetEditableTransform(name) : std::nullopt;
            }

            void SetEntityTransform(std::string_view name, Transform transform) override
            {
                if (auto* level = Editor())
                    level->SetEntityTransform(name, transform);
                else
                    throw std::runtime_error("Transform editing requires a level file");
            }

            bool HasUnsavedChanges() const noexcept override
            {
                const auto* level = Editor();
                return level && level->HasUnsavedChanges();
            }

            void SaveLevel() override
            {
                if (auto* level = Editor())
                    level->SaveLevel();
                else
                    throw std::runtime_error("Saving requires a level file");
            }

            void SetConnection(std::size_t index,
                               std::string_view target,
                               std::string_view input,
                               float delaySeconds) override
            {
                if (auto* level = Editor())
                    level->SetConnection(index, target, input, delaySeconds);
                else
                    throw std::runtime_error("I/O editing requires a level file");
            }

            void AddConnection(std::size_t source,
                               std::string_view target,
                               std::string_view input,
                               float delaySeconds) override
            {
                if (auto* level = Editor())
                    level->AddConnection(source, target, input, delaySeconds);
                else
                    throw std::runtime_error("I/O editing requires a level file");
            }

            void AddOutputConnection(std::size_t source,
                                     std::string_view event,
                                     std::string_view target,
                                     std::string_view input,
                                     float delaySeconds) override
            {
                if (auto* level = Editor())
                    level->AddOutputConnection(source, event, target, input, delaySeconds);
                else
                    throw std::runtime_error("I/O editing requires a level file");
            }

            std::vector<std::string> GetConnectionParameters() const override
            {
                const auto* level = Editor();
                return level ? level->GetConnectionParameters() : std::vector<std::string>{};
            }

            std::vector<std::string> GetAnimationClips(std::string_view target) const override
            {
                const auto* level = Editor();
                return level ? level->GetAnimationClips(target) : std::vector<std::string>{};
            }

            void SetParameterizedConnection(std::size_t index,
                                            std::string_view target,
                                            std::string_view input,
                                            float delaySeconds,
                                            std::string_view parameter) override
            {
                if (auto* level = Editor())
                    level->SetParameterizedConnection(
                        index, target, input, delaySeconds, parameter);
                else
                    throw std::runtime_error("I/O editing requires a level file");
            }

            void AddParameterizedConnection(std::size_t source,
                                            std::string_view event,
                                            std::string_view target,
                                            std::string_view input,
                                            float delaySeconds,
                                            std::string_view parameter) override
            {
                if (auto* level = Editor())
                    level->AddParameterizedConnection(
                        source, event, target, input, delaySeconds, parameter);
                else
                    throw std::runtime_error("I/O editing requires a level file");
            }

            void RemoveConnection(std::size_t index) override
            {
                if (auto* level = Editor())
                    level->RemoveConnection(index);
                else
                    throw std::runtime_error("I/O editing requires a level file");
            }

            bool CanEditEntities() const noexcept override
            {
                return Editor() != nullptr;
            }

            bool NeedsEntityReload() const noexcept override
            {
                const auto* level = Editor();
                return level && level->NeedsEntityReload();
            }

            void AddEntity(const LevelEntityCreation& creation) override
            {
                if (auto* level = Editor())
                    level->AddEntity(creation);
                else
                    throw std::runtime_error("Entity editing requires a level file");
            }

            void RemoveEntity(std::string_view name) override
            {
                if (auto* level = Editor())
                    level->RemoveEntity(name);
                else
                    throw std::runtime_error("Entity editing requires a level file");
            }

            void RenameEntity(std::string_view name, std::string_view newName) override
            {
                if (auto* level = Editor())
                    level->RenameEntity(name, newName);
                else
                    throw std::runtime_error("Entity editing requires a level file");
            }

            [[nodiscard]] std::string DuplicateEntity(std::string_view name) override
            {
                if (auto* level = Editor())
                    return level->DuplicateEntity(name);
                throw std::runtime_error("Entity editing requires a level file");
            }

            bool CanUndo() const noexcept override
            {
                const auto* level = Editor();
                return level && level->CanUndo();
            }

            bool CanRedo() const noexcept override
            {
                const auto* level = Editor();
                return level && level->CanRedo();
            }

            void Undo() override
            {
                if (auto* level = Editor())
                    level->Undo();
            }

            void Redo() override
            {
                if (auto* level = Editor())
                    level->Redo();
            }

            void SetEditGestureActive(bool active) noexcept override
            {
                if (auto* level = Editor())
                    level->SetEditGestureActive(active);
            }

            std::span<const EntityClass* const> GetEntityClasses() const noexcept override
            {
                const auto* level = Editor();
                return level ? level->GetEntityClasses() : std::span<const EntityClass* const>{};
            }

            const EntityClass* GetEntityClass(std::string_view name) const noexcept override
            {
                const auto* level = Editor();
                return level ? level->GetEntityClass(name) : nullptr;
            }

            std::vector<std::string> GetEntityProperties(std::string_view name) const override
            {
                const auto* level = Editor();
                if (!level)
                    throw std::runtime_error("Entity editing requires a level file");
                return level->GetEntityProperties(name);
            }

            void AddRegisteredEntity(std::string_view type,
                                     const LevelEntityCreation& placement,
                                     std::span<const std::string> properties) override
            {
                auto* level = Editor();
                if (!level)
                    throw std::runtime_error("Entity editing requires a level file");
                level->AddRegisteredEntity(type, placement, properties);
            }

            void SetEntityProperties(std::string_view name,
                                     std::span<const std::string> properties) override
            {
                auto* level = Editor();
                if (!level)
                    throw std::runtime_error("Entity editing requires a level file");
                level->SetEntityProperties(name, properties);
            }

        private:
            [[nodiscard]] LevelScene* Editor() const noexcept
            {
                return dynamic_cast<LevelScene*>(scene_.get());
            }

            GameLaunchOptions options_;
            EntityClassRegistry classes_;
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
        const bool editing = name && std::strcmp(name, LevelEditingVersion) == 0;
        const bool ioEditing = name && std::strcmp(name, LevelIoEditingVersion) == 0;
        const bool ioStructureEditing =
            name && std::strcmp(name, LevelIoStructureEditingVersion) == 0;
        const bool entityEditing = name && std::strcmp(name, LevelEntityEditingVersion) == 0;
        const bool entityRenaming = name && std::strcmp(name, LevelEntityRenamingVersion) == 0;
        const bool entityDuplication =
            name && std::strcmp(name, LevelEntityDuplicationVersion) == 0;
        const bool editHistory = name && std::strcmp(name, LevelEditHistoryVersion) == 0;
        const bool viewport = name && std::strcmp(name, LevelViewportVersion) == 0;
        const bool entityClasses = name && std::strcmp(name, LevelEntityClassesVersion) == 0;
        const bool outputEditing = name && std::strcmp(name, LevelOutputEditingVersion) == 0;
        const bool parameterizedIo = name && std::strcmp(name, ParameterizedIoVersion) == 0;
        const bool transition = name && std::strcmp(name, LevelTransitionVersion) == 0;
        const bool session = name && std::strcmp(name, LevelSessionVersion) == 0;
        const bool supported = game || inspection || editing || ioEditing || ioStructureEditing ||
                               entityEditing || entityRenaming || entityDuplication ||
                               editHistory || viewport || entityClasses || outputEditing ||
                               parameterizedIo || transition || session;
        if (returnCode)
            *returnCode =
                static_cast<int>(supported ? InterfaceResult::Ok : InterfaceResult::Unsupported);
        if (!supported)
            return nullptr;
        static GameModule module;
        if (game)
            return static_cast<IGameModule*>(&module);
        if (inspection)
            return static_cast<ILevelInspection*>(&module);
        if (viewport)
            return static_cast<ILevelViewport*>(&module);
        if (entityClasses)
            return static_cast<ILevelEntityClasses*>(&module);
        if (outputEditing)
            return static_cast<ILevelOutputEditing*>(&module);
        if (parameterizedIo)
            return static_cast<ILevelParameterizedIo*>(&module);
        if (transition)
            return static_cast<ILevelTransition*>(&module);
        if (session)
            return static_cast<ILevelSession*>(&module);
        if (editing)
            return static_cast<ILevelEditing*>(&module);
        if (ioEditing)
            return static_cast<ILevelIoEditing*>(&module);
        if (ioStructureEditing)
            return static_cast<ILevelIoStructureEditing*>(&module);
        if (entityEditing)
            return static_cast<ILevelEntityEditing*>(&module);
        if (entityRenaming)
            return static_cast<ILevelEntityRenaming*>(&module);
        if (entityDuplication)
            return static_cast<ILevelEntityDuplication*>(&module);
        return static_cast<ILevelEditHistory*>(&module);
    }
} // namespace Eugenix
