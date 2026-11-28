#pragma once
#include "Graphics/Scene.hpp"

namespace Eugenix
{
    // Полуразмеры объёма тени заданы вдоль осей камеры света.
    DirectionalLight MakeDirectionalLight(const std::array<float, 3>& direction,
                                          float intensity,
                                          const std::array<float, 3>& shadowCenter,
                                          const std::array<float, 3>& shadowHalfExtent);
} // namespace Eugenix
