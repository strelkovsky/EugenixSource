#pragma once
#include "Scene.hpp"

namespace Eugenix
{
    class DebugConsole;

    struct DebugOverlayVertex
    {
        std::array<float, 2> position;
        std::array<float, 3> color;
    };

    [[nodiscard]] std::vector<DebugOverlayVertex> BuildDebugOverlay(const IScene& scene,
                                                                    const SceneCamera& camera,
                                                                    const DebugConsole& console,
                                                                    RHI::Extent2D extent);
} // namespace Eugenix
