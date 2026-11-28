#pragma once
#include "Graphics/RHI/RHI.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace Eugenix
{
    struct SceneBox
    {
        std::array<float, 3> position;
        std::array<float, 3> scale;
        std::array<float, 3> tint;
        float uvScale = 1.0f;
        float yaw = 0.0f;
        bool rotates = false;
    };

    // Scale is the half extent of each box before rotation.
    inline constexpr std::array<SceneBox, 6> DemoScene = {{
        // Floor, central plinth and the main exhibit.
        {{0.0f, -1.40f, 0.0f}, {4.1f, 0.12f, 2.9f}, {0.34f, 0.43f, 0.55f}, 3.0f},
        {{0.0f, -0.98f, 0.0f}, {1.30f, 0.30f, 1.15f}, {0.63f, 0.72f, 0.82f}},
        {{0.0f, 0.96f, 0.0f}, {0.84f, 0.84f, 0.84f}, {1.0f, 1.0f, 1.0f}, 1.0f, 0.5f, true},
        // Tall block on the left and a stepped display on the right.
        {{-2.48f, -0.57f, -0.40f}, {0.63f, 0.71f, 0.63f}, {0.70f, 0.88f, 1.0f}, 1.0f, 0.22f},
        {{2.42f, -0.87f, 0.42f}, {0.75f, 0.41f, 0.75f}, {0.71f, 0.60f, 0.53f}, 1.0f, -0.16f},
        {{2.42f, -0.12f, 0.42f}, {0.49f, 0.34f, 0.49f}, {1.0f, 0.83f, 0.71f}, 1.0f, -0.16f},
    }};

    inline constexpr float DemoCameraYaw = 0.16f;
    inline constexpr float DemoCameraPitch = 0.38f;

    struct SceneCamera
    {
        std::array<float, 16> view;
        std::array<float, 16> projection;
    };

    // GLSL std140 uses 16-byte columns for mat4 and a 16-byte vec4.
    struct alignas(16) SceneUniforms
    {
        std::array<float, 16> model;
        std::array<float, 16> view;
        std::array<float, 16> projection;
        std::array<float, 4> surface; // RGB tint and UV scale.
    };

    static_assert(offsetof(SceneUniforms, view) == 64);
    static_assert(offsetof(SceneUniforms, projection) == 128);
    static_assert(offsetof(SceneUniforms, surface) == 192);
    static_assert(sizeof(SceneUniforms) == 208);

    inline SceneCamera MakeDemoCamera(RHI::Extent2D extent, float yaw, float pitch)
    {
        const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
        const float focal = 1.0f / std::tan(0.5f);
        const float distance = 8.5f * std::max(1.0f, 1.55f / aspect);
        constexpr float targetHeight = 0.25f;
        constexpr float nearPlane = 0.1f;
        const float farPlane = std::max(100.0f, distance + 10.0f);
        const float depth = farPlane / (nearPlane - farPlane);

        const float cy = std::cos(yaw);
        const float sy = std::sin(yaw);
        const float cp = std::cos(pitch);
        const float sp = std::sin(pitch);
        return {
            {cy,
             -sy * sp,
             sy * cp,
             0,
             0,
             cp,
             sp,
             0,
             -sy,
             -cy * sp,
             cy * cp,
             0,
             0,
             -targetHeight * cp,
             -distance - targetHeight * sp,
             1},
            // Positive Vulkan viewport height requires a Y flip. NDC depth is [0, 1].
            {focal / aspect, 0, 0, 0, 0, -focal, 0, 0, 0, 0, depth, -1, 0, 0, nearPlane * depth, 0},
        };
    }

    inline SceneUniforms
    MakeSceneUniforms(const SceneBox& box, const SceneCamera& camera, float seconds)
    {
        const float pitch = box.rotates ? 0.4f + seconds * 0.7f : 0.0f;
        const float yaw = box.yaw + (box.rotates ? seconds * 1.1f : 0.0f);
        const float cx = std::cos(pitch);
        const float sx = std::sin(pitch);
        const float cy = std::cos(yaw);
        const float sy = std::sin(yaw);
        const auto& [scaleX, scaleY, scaleZ] = box.scale;
        return {
            {cy * scaleX,
             0,
             -sy * scaleX,
             0,
             sy * sx * scaleY,
             cx * scaleY,
             cy * sx * scaleY,
             0,
             sy * cx * scaleZ,
             -sx * scaleZ,
             cy * cx * scaleZ,
             0,
             box.position[0],
             box.position[1],
             box.position[2],
             1},
            camera.view,
            camera.projection,
            {box.tint[0], box.tint[1], box.tint[2], box.uvScale},
        };
    }
} // namespace Eugenix
