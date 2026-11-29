#pragma once
#include "Scene.hpp"
#include <cmath>

namespace Eugenix
{
    // Матрица в порядке столбцов. Масштаб применяется перед pitch и yaw.
    inline std::array<float, 16> MakeTransformMatrix(const Transform& transform)
    {
        const float cx = std::cos(transform.pitch);
        const float sx = std::sin(transform.pitch);
        const float cy = std::cos(transform.yaw);
        const float sy = std::sin(transform.yaw);
        const auto& [x, y, z] = transform.scale;
        return {cy * x,
                0,
                -sy * x,
                0,
                sy * sx * y,
                cx * y,
                cy * sx * y,
                0,
                sy * cx * z,
                -sx * z,
                cy * cx * z,
                0,
                transform.position[0],
                transform.position[1],
                transform.position[2],
                1};
    }

    inline std::array<float, 16> MultiplyTransformMatrices(const std::array<float, 16>& left,
                                                           const std::array<float, 16>& right)
    {
        std::array<float, 16> result{};
        for (std::size_t column = 0; column < 4; ++column)
            for (std::size_t row = 0; row < 4; ++row)
                for (std::size_t k = 0; k < 4; ++k)
                    result[column * 4 + row] += left[k * 4 + row] * right[column * 4 + k];
        return result;
    }

    inline std::array<float, 16> MakeModelMatrix(const RenderInstance& instance)
    {
        const auto model = MakeTransformMatrix(instance.transform);
        return instance.nodeMatrix ? MultiplyTransformMatrices(model, *instance.nodeMatrix) : model;
    }
} // namespace Eugenix
