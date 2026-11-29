#pragma once

namespace Eugenix
{
    class SystemRegistry;
    class IRenderer;
    inline constexpr char LevelTransitionVersion[] = "EugenixLevelTransition001";

    class ILevelTransition
    {
    public:
        virtual ~ILevelTransition() = default;
        // Замена сцены выполняется между симуляцией и отрисовкой.
        virtual bool ApplyPendingLevelChange(SystemRegistry& systems, IRenderer& renderer) = 0;
    };
} // namespace Eugenix
