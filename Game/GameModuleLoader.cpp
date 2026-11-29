#include "GameModuleLoader.hpp"
#include "Audio/IAudioSystem.hpp"
#include "Core/LevelSession.hpp"
#include "Core/LevelTransition.hpp"
#include "Core/SystemRegistry.hpp"
#include "Debug/LevelInspection.hpp"
#include "FileSystem/IFileSystem.hpp"
#include "IGameModule.hpp"
#include "Platform/SDLPlatform.hpp"
#include <stdexcept>

namespace Eugenix
{
    GameModuleLoader::GameModuleLoader() : library_(nullptr, SDL_UnloadObject)
    {
        const auto path =
            (SDLPlatform::GetApplicationDataDirectory() / EUGENIX_GAME_MODULE_NAME).u8string();
        const std::string filename(path.begin(), path.end());
        library_.reset(SDL_LoadObject(filename.c_str()));
        if (!library_)
            throw std::runtime_error("Cannot load game module " + filename + ": " + SDL_GetError());
        factory_ = reinterpret_cast<CreateInterfaceFn>(
            SDL_LoadFunction(library_.get(), "CreateInterface"));
        if (!factory_)
            throw std::runtime_error("Cannot find CreateInterface in " + filename + ": " +
                                     SDL_GetError());
    }

    CreateInterfaceFn GameModuleLoader::GetFactory() const noexcept
    {
        return factory_;
    }

    const ILevelInspection* GameModuleLoader::GetLevelInspection() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        const auto* inspection =
            static_cast<ILevelInspection*>(factory_(LevelInspectionVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? inspection : nullptr;
    }

    ILevelEditing* GameModuleLoader::GetLevelEditing() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* editor = static_cast<ILevelEditing*>(factory_(LevelEditingVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? editor : nullptr;
    }

    ILevelIoEditing* GameModuleLoader::GetLevelIoEditing() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* editor = static_cast<ILevelIoEditing*>(factory_(LevelIoEditingVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? editor : nullptr;
    }

    ILevelIoStructureEditing* GameModuleLoader::GetLevelIoStructureEditing() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* editor = static_cast<ILevelIoStructureEditing*>(
            factory_(LevelIoStructureEditingVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? editor : nullptr;
    }

    ILevelEntityEditing* GameModuleLoader::GetLevelEntityEditing() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* editor =
            static_cast<ILevelEntityEditing*>(factory_(LevelEntityEditingVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? editor : nullptr;
    }

    ILevelEntityRenaming* GameModuleLoader::GetLevelEntityRenaming() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* editor =
            static_cast<ILevelEntityRenaming*>(factory_(LevelEntityRenamingVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? editor : nullptr;
    }

    ILevelEntityDuplication* GameModuleLoader::GetLevelEntityDuplication() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* editor =
            static_cast<ILevelEntityDuplication*>(factory_(LevelEntityDuplicationVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? editor : nullptr;
    }

    ILevelEditHistory* GameModuleLoader::GetLevelEditHistory() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* editor = static_cast<ILevelEditHistory*>(factory_(LevelEditHistoryVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? editor : nullptr;
    }

    const ILevelViewport* GameModuleLoader::GetLevelViewport() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        const auto* viewport =
            static_cast<ILevelViewport*>(factory_(LevelViewportVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? viewport : nullptr;
    }

    ILevelEntityClasses* GameModuleLoader::GetLevelEntityClasses() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* classes =
            static_cast<ILevelEntityClasses*>(factory_(LevelEntityClassesVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? classes : nullptr;
    }

    ILevelOutputEditing* GameModuleLoader::GetLevelOutputEditing() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* editor =
            static_cast<ILevelOutputEditing*>(factory_(LevelOutputEditingVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? editor : nullptr;
    }

    ILevelParameterizedIo* GameModuleLoader::GetParameterizedIo() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* editor =
            static_cast<ILevelParameterizedIo*>(factory_(ParameterizedIoVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? editor : nullptr;
    }

    ILevelTransition* GameModuleLoader::GetLevelTransition() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* transition =
            static_cast<ILevelTransition*>(factory_(LevelTransitionVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? transition : nullptr;
    }

    ILevelSession* GameModuleLoader::GetLevelSession() const noexcept
    {
        int status = static_cast<int>(InterfaceResult::Unsupported);
        auto* session = static_cast<ILevelSession*>(factory_(LevelSessionVersion, &status));
        return status == static_cast<int>(InterfaceResult::Ok) ? session : nullptr;
    }

    IScene& GameModuleLoader::RegisterScene(SystemRegistry& systems,
                                            const GameLaunchOptions& options) const
    {
        auto& module =
            systems.RegisterFromFactory<IScene, IGameModule>(factory_, GameModuleVersion);
        systems.DependsOn<IScene, IFileSystem>();
        systems.UsesIfPresent<IScene, IAudioSystem>();
        module.Configure(options);
        return module;
    }
} // namespace Eugenix
