#pragma once
#include <filesystem>

namespace Eugenix
{
    class SystemRegistry;
    class IRenderer;
    inline constexpr char LevelSessionVersion[] = "EugenixLevelSession001";

    class ILevelSession
    {
    public:
        virtual ~ILevelSession() = default;
        // Снимок записывается между тиками симуляции.
        virtual bool SaveSession(const std::filesystem::path& path) const = 0;
        virtual void LoadSession(const std::filesystem::path& path,
                                 SystemRegistry& systems,
                                 IRenderer& renderer) = 0;
    };
} // namespace Eugenix
