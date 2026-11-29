#pragma once
#include <cstdint>

namespace Eugenix
{
    enum class CameraMode : std::uint8_t
    {
        Free,
        Orbit
    };

    struct SceneCameraInput
    {
        CameraMode mode = CameraMode::Free;
        float mouseX = 0.0f;
        float mouseY = 0.0f;
        int moveRight = 0;
        int moveForward = 0;
        int orbitHorizontal = 0;
        int orbitVertical = 0;
        bool usePressed = false;
        bool jumpPressed = false;
        bool crouchHeld = false;
    };
} // namespace Eugenix
