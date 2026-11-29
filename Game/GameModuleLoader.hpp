#pragma once
#include "Core/InterfaceFactory.hpp"
#include <SDL3/SDL_loadso.h>
#include <memory>

namespace Eugenix
{
    class IScene;
    class ILevelInspection;
    class ILevelEditing;
    class ILevelIoEditing;
    class ILevelIoStructureEditing;
    class ILevelEntityEditing;
    class ILevelEntityRenaming;
    class ILevelEntityDuplication;
    class ILevelEditHistory;
    class ILevelViewport;
    class ILevelEntityClasses;
    class ILevelOutputEditing;
    class ILevelParameterizedIo;
    class ILevelTransition;
    class ILevelSession;
    class SystemRegistry;
    struct GameLaunchOptions;

    class GameModuleLoader final
    {
    public:
        GameModuleLoader();

        [[nodiscard]] CreateInterfaceFn GetFactory() const noexcept;
        [[nodiscard]] const ILevelInspection* GetLevelInspection() const noexcept;
        [[nodiscard]] ILevelEditing* GetLevelEditing() const noexcept;
        [[nodiscard]] ILevelIoEditing* GetLevelIoEditing() const noexcept;
        [[nodiscard]] ILevelIoStructureEditing* GetLevelIoStructureEditing() const noexcept;
        [[nodiscard]] ILevelEntityEditing* GetLevelEntityEditing() const noexcept;
        [[nodiscard]] ILevelEntityRenaming* GetLevelEntityRenaming() const noexcept;
        [[nodiscard]] ILevelEntityDuplication* GetLevelEntityDuplication() const noexcept;
        [[nodiscard]] ILevelEditHistory* GetLevelEditHistory() const noexcept;
        [[nodiscard]] const ILevelViewport* GetLevelViewport() const noexcept;
        [[nodiscard]] ILevelEntityClasses* GetLevelEntityClasses() const noexcept;
        [[nodiscard]] ILevelOutputEditing* GetLevelOutputEditing() const noexcept;
        [[nodiscard]] ILevelParameterizedIo* GetParameterizedIo() const noexcept;
        [[nodiscard]] ILevelTransition* GetLevelTransition() const noexcept;
        [[nodiscard]] ILevelSession* GetLevelSession() const noexcept;
        IScene& RegisterScene(SystemRegistry& systems, const GameLaunchOptions& options) const;

    private:
        std::unique_ptr<SDL_SharedObject, decltype(&SDL_UnloadObject)> library_;
        CreateInterfaceFn factory_ = nullptr;
    };
} // namespace Eugenix
