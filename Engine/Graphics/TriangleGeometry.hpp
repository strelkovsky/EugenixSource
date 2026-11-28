#pragma once
#include "Graphics/RHI/RHI.hpp"
#include <array>
#include <cstddef>

namespace Eugenix
{
    struct TriangleVertex
    {
        float position[2];
        float color[3];
    };

    inline constexpr std::array<TriangleVertex, 3> TriangleVertices = {{
        {{0.0f, -0.65f}, {1.0f, 0.15f, 0.12f}},
        {{0.65f, 0.55f}, {0.15f, 1.0f, 0.25f}},
        {{-0.65f, 0.55f}, {0.15f, 0.35f, 1.0f}},
    }};

    inline constexpr std::array<std::uint32_t, 3> TriangleIndices = {0, 1, 2};

    inline RHI::GraphicsPipelineDesc
    MakeTrianglePipelineDesc(RHI::Shader& vertex, RHI::Shader& fragment, RHI::Format format)
    {
        RHI::GraphicsPipelineDesc desc;
        desc.vertexShader = &vertex;
        desc.fragmentShader = &fragment;
        desc.colorFormat = format;
        desc.vertexBindings = {{0, sizeof(TriangleVertex), false}};
        desc.vertexAttributes = {
            {0, 0, RHI::Format::RG32_Float, offsetof(TriangleVertex, position)},
            {1, 0, RHI::Format::RGB32_Float, offsetof(TriangleVertex, color)},
        };
        return desc;
    }
} // namespace Eugenix
