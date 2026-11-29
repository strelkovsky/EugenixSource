#pragma once
#include "Core/Log.hpp"
#include "Graphics/Scene.hpp"
#include <array>
#include <filesystem>

namespace Eugenix
{
    inline constexpr char GameModuleVersion[] = "EugenixGame001";

    struct GameLaunchOptions
    {
        std::filesystem::path levelPath;
        std::filesystem::path environmentPath;
        std::filesystem::path modelPath;
        std::array<std::filesystem::path, 6> textures{};
        LogFunction log = nullptr;
    };

    class IGameModule : public IScene
    {
    public:
        // Настройки принимаются до запуска. Модуль хранит собственную копию.
        virtual void Configure(const GameLaunchOptions& options) = 0;
    };
} // namespace Eugenix
