#pragma once
#include "Graphics/RHI/RHI.hpp"
#include <array>
#include <cmath>
#include <cstddef>

namespace Eugenix
{
    struct CubeVertex
    {
        std::array<float, 3> position;
        std::array<float, 3> normal;
        std::array<float, 2> uv;
    };

    constexpr auto MakeCubeVertices()
    {
        constexpr std::array<std::array<float, 3>, 8> corners = {{
            {-1, -1, -1},
            {1, -1, -1},
            {1, 1, -1},
            {-1, 1, -1},
            {-1, -1, 1},
            {1, -1, 1},
            {1, 1, 1},
            {-1, 1, 1},
        }};
        struct Face
        {
            std::array<std::size_t, 4> corners;
            std::array<float, 3> normal;
        };

        constexpr std::array<Face, 6> faces = {{
            {{7, 6, 5, 4}, {0, 0, 1}},
            {{2, 3, 0, 1}, {0, 0, -1}},
            {{6, 2, 1, 5}, {1, 0, 0}},
            {{3, 7, 4, 0}, {-1, 0, 0}},
            {{3, 2, 6, 7}, {0, 1, 0}},
            {{4, 5, 1, 0}, {0, -1, 0}},
        }};
        constexpr std::array<std::array<float, 2>, 4> uv = {{
            {0, 0},
            {1, 0},
            {1, 1},
            {0, 1},
        }};

        std::array<CubeVertex, 24> vertices{};
        for (std::size_t face = 0; face < faces.size(); ++face)
        {
            const auto& side = faces[face];
            for (std::size_t corner = 0; corner < uv.size(); ++corner)
                vertices[face * 4 + corner] = {
                    corners[side.corners[corner]], side.normal, uv[corner]};
        }
        return vertices;
    }

    constexpr auto MakeCubeIndices()
    {
        constexpr std::array<std::uint32_t, 6> face = {0, 1, 2, 0, 2, 3};
        std::array<std::uint32_t, 36> indices{};
        for (std::uint32_t side = 0; side < 6; ++side)
        {
            for (std::size_t i = 0; i < face.size(); ++i)
                indices[side * face.size() + i] = side * 4 + face[i];
        }
        return indices;
    }

    inline constexpr auto CubeVertices = MakeCubeVertices();
    inline constexpr auto CubeIndices = MakeCubeIndices();

    // GLSL std140 mat4 values are stored as four aligned columns.
    struct alignas(16) CubeMatrices
    {
        std::array<float, 16> model;
        std::array<float, 16> view;
        std::array<float, 16> projection;
    };

    static_assert(sizeof(CubeMatrices) == 192);

    inline CubeMatrices
    MakeCubeMatrices(float seconds, RHI::Extent2D extent, float cameraYaw, float cameraPitch)
    {
        const float x = 0.4f + seconds * 0.7f;
        const float y = 0.5f + seconds * 1.1f;
        const float cx = std::cos(x);
        const float sx = std::sin(x);
        const float cy = std::cos(y);
        const float sy = std::sin(y);
        const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
        const float focal = 1.0f / std::tan(0.5f);
        constexpr float nearPlane = 0.1f;
        constexpr float farPlane = 100.0f;
        const float depth = farPlane / (nearPlane - farPlane);

        // The orbit camera stays at a fixed distance and looks at the origin.
        const float yawCos = std::cos(cameraYaw);
        const float yawSin = std::sin(cameraYaw);
        const float pitchCos = std::cos(cameraPitch);
        const float pitchSin = std::sin(cameraPitch);
        constexpr float cameraDistance = 4.5f;
        return {
            {cy, 0, -sy, 0, sy * sx, cx, cy * sx, 0, sy * cx, -sx, cy * cx, 0, 0, 0, 0, 1},
            {yawCos,
             -yawSin * pitchSin,
             yawSin * pitchCos,
             0,
             0,
             pitchCos,
             pitchSin,
             0,
             -yawSin,
             -yawCos * pitchSin,
             yawCos * pitchCos,
             0,
             0,
             0,
             -cameraDistance,
             1},
            // Positive Vulkan viewport height requires a Y flip. NDC depth is [0, 1].
            {focal / aspect, 0, 0, 0, 0, -focal, 0, 0, 0, 0, depth, -1, 0, 0, nearPlane * depth, 0},
        };
    }

    inline RHI::GraphicsPipelineDesc MakeCubePipelineDesc(RHI::Shader& vertex,
                                                          RHI::Shader& fragment,
                                                          RHI::Format format,
                                                          RHI::BindingLayout& texture,
                                                          RHI::BindingLayout& matrices)
    {
        RHI::GraphicsPipelineDesc desc;
        desc.vertexShader = &vertex;
        desc.fragmentShader = &fragment;
        desc.colorFormat = format;
        desc.depthFormat = RHI::Format::D32_Float;
        desc.vertexBindings = {{0, sizeof(CubeVertex), false}};
        desc.vertexAttributes = {
            {0, 0, RHI::Format::RGB32_Float, offsetof(CubeVertex, position)},
            {1, 0, RHI::Format::RGB32_Float, offsetof(CubeVertex, normal)},
            {2, 0, RHI::Format::RG32_Float, offsetof(CubeVertex, uv)},
        };
        desc.bindingLayouts = {&texture, &matrices};
        return desc;
    }
} // namespace Eugenix
