#include "SceneLighting.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Eugenix
{
    DirectionalLight MakeDirectionalLight(const std::array<float, 3>& direction,
                                          float intensity,
                                          const std::array<float, 3>& shadowCenter,
                                          const std::array<float, 3>& shadowHalfExtent)
    {
        const auto& [x, y, z] = direction;
        const double length = std::hypot(static_cast<double>(x), y, z);
        if (!(length > 0.0) || !std::isfinite(length))
            throw std::invalid_argument("direction must be a finite, nonzero vector");
        if (std::any_of(shadowHalfExtent.begin(),
                        shadowHalfExtent.end(),
                        [](float half) { return !(half > 0.0f) || !std::isfinite(half); }))
            throw std::invalid_argument("shadowHalfExtent components must be positive");

        const std::array<float, 3> back{static_cast<float>(x / length),
                                        static_cast<float>(y / length),
                                        static_cast<float>(z / length)};
        const float horizontal = std::hypot(back[0], back[2]);
        // Для вертикального света выбираем ось, которая не совпадает с направлением лучей.
        const std::array<float, 3> right =
            horizontal > 1e-6f
                ? std::array<float, 3>{back[2] / horizontal, 0.0f, -back[0] / horizontal}
                : std::array<float, 3>{1.0f, 0.0f, 0.0f};
        const std::array<float, 3> up{
            back[1] * right[2], back[2] * right[0] - back[0] * right[2], -back[1] * right[0]};
        const auto dotCenter = [&](const std::array<float, 3>& axis)
        {
            return axis[0] * shadowCenter[0] + axis[1] * shadowCenter[1] +
                   axis[2] * shadowCenter[2];
        };
        const auto& [halfWidth, halfHeight, halfDepth] = shadowHalfExtent;
        const float depthScale = -0.5f / halfDepth;
        return {
            back,
            {right[0] / halfWidth,
             -up[0] / halfHeight,
             back[0] * depthScale,
             0,
             right[1] / halfWidth,
             -up[1] / halfHeight,
             back[1] * depthScale,
             0,
             right[2] / halfWidth,
             -up[2] / halfHeight,
             back[2] * depthScale,
             0,
             -dotCenter(right) / halfWidth,
             dotCenter(up) / halfHeight,
             0.5f - dotCenter(back) * depthScale,
             1},
            intensity,
        };
    }
} // namespace Eugenix
