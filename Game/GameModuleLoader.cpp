#include "GameModuleLoader.hpp"
#include "Core/SystemRegistry.hpp"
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

    IScene& GameModuleLoader::RegisterScene(SystemRegistry& systems,
                                            const GameLaunchOptions& options) const
    {
        auto& module =
            systems.RegisterFromFactory<IScene, IGameModule>(factory_, GameModuleVersion);
        systems.DependsOn<IScene, IFileSystem>();
        module.Configure(options);
        return module;
    }
} // namespace Eugenix
