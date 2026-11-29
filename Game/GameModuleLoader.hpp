#pragma once
#include "Core/InterfaceFactory.hpp"
#include <SDL3/SDL_loadso.h>
#include <memory>

namespace Eugenix
{
    class IScene;
    class SystemRegistry;
    struct GameLaunchOptions;

    class GameModuleLoader final
    {
    public:
        GameModuleLoader();

        [[nodiscard]] CreateInterfaceFn GetFactory() const noexcept;
        IScene& RegisterScene(SystemRegistry& systems, const GameLaunchOptions& options) const;

    private:
        std::unique_ptr<SDL_SharedObject, decltype(&SDL_UnloadObject)> library_;
        CreateInterfaceFn factory_ = nullptr;
    };
} // namespace Eugenix
