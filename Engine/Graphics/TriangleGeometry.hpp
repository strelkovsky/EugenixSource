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
        float uv[2];
    };

    inline constexpr std::array<TriangleVertex, 3> TriangleVertices = {{
        {{0.0f, -0.65f}, {1.0f, 1.0f, 1.0f}, {0.5f, 0.0f}},
        {{0.65f, 0.55f}, {1.0f, 1.0f, 1.0f}, {1.0f, 1.0f}},
        {{-0.65f, 0.55f}, {1.0f, 1.0f, 1.0f}, {0.0f, 1.0f}},
    }};

    inline constexpr std::array<std::uint32_t, 3> TriangleIndices = {0, 1, 2};

    inline constexpr std::uint32_t TriangleTextureWidth = 8;
    inline constexpr std::uint32_t TriangleTextureHeight = 8;

    constexpr auto MakeTriangleTexture()
    {
        std::array<std::uint8_t, TriangleTextureWidth * TriangleTextureHeight * 4> pixels{};
        for (std::uint32_t y = 0; y < TriangleTextureHeight; ++y)
        {
            for (std::uint32_t x = 0; x < TriangleTextureWidth; ++x)
            {
                const auto offset = (y * TriangleTextureWidth + x) * 4;
                const bool bright = ((x / 2) + (y / 2)) % 2 == 0;
                pixels[offset] = bright ? 245 : 25;
                pixels[offset + 1] = bright ? 185 : 115;
                pixels[offset + 2] = bright ? 65 : 235;
                pixels[offset + 3] = 255;
            }
        }
        return pixels;
    }

    inline constexpr auto TriangleTexturePixels = MakeTriangleTexture();

    inline RHI::GraphicsPipelineDesc MakeTrianglePipelineDesc(RHI::Shader& vertex,
                                                              RHI::Shader& fragment,
                                                              RHI::Format format,
                                                              RHI::BindingLayout& textureLayout)
    {
        RHI::GraphicsPipelineDesc desc;
        desc.vertexShader = &vertex;
        desc.fragmentShader = &fragment;
        desc.colorFormat = format;
        desc.vertexBindings = {{0, sizeof(TriangleVertex), false}};
        desc.vertexAttributes = {
            {0, 0, RHI::Format::RG32_Float, offsetof(TriangleVertex, position)},
            {1, 0, RHI::Format::RGB32_Float, offsetof(TriangleVertex, color)},
            {2, 0, RHI::Format::RG32_Float, offsetof(TriangleVertex, uv)},
        };
        desc.bindingLayouts = {&textureLayout};
        return desc;
    }
} // namespace Eugenix
