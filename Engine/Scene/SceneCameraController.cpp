#include "SceneCameraController.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace Eugenix
{
    namespace
    {
        struct CameraBasis
        {
            std::array<float, 3> right;
            std::array<float, 3> up;
            std::array<float, 3> back;
        };

        CameraBasis MakeCameraBasis(float yaw, float pitch)
        {
            const float cy = std::cos(yaw);
            const float sy = std::sin(yaw);
            const float cp = std::cos(pitch);
            const float sp = std::sin(pitch);
            return {{cy, 0.0f, -sy}, {-sy * sp, cp, -cy * sp}, {sy * cp, sp, cy * cp}};
        }

        float CameraAspect(RHI::Extent2D extent)
        {
            return static_cast<float>(extent.width) / static_cast<float>(extent.height);
        }

        float AdjustOrbitDistance(RHI::Extent2D extent, float distance)
        {
            return distance * std::max(1.0f, 1.55f / CameraAspect(extent));
        }

        std::array<float, 3>
        OrbitPosition(const std::array<float, 3>& target, const CameraBasis& basis, float distance)
        {
            return {target[0] + distance * basis.back[0],
                    target[1] + distance * basis.back[1],
                    target[2] + distance * basis.back[2]};
        }

        SceneCamera MakeCamera(RHI::Extent2D extent,
                               const std::array<float, 3>& position,
                               const CameraBasis& basis,
                               float orbitDistance)
        {
            const float aspect = CameraAspect(extent);
            const float focal = 1.0f / std::tan(0.5f);
            constexpr float nearPlane = 0.1f;
            const float farPlane = std::max(100.0f, orbitDistance + 10.0f);
            const float depth = farPlane / (nearPlane - farPlane);
            const auto translation = [&position](const std::array<float, 3>& axis)
            { return -(position[0] * axis[0] + position[1] * axis[1] + position[2] * axis[2]); };
            const auto& [right, up, back] = basis;
            return {
                {right[0],
                 up[0],
                 back[0],
                 0,
                 right[1],
                 up[1],
                 back[1],
                 0,
                 right[2],
                 up[2],
                 back[2],
                 0,
                 translation(right),
                 translation(up),
                 translation(back),
                 1},
                // Переворачиваем Y для положительной высоты viewport Vulkan.
                {focal / aspect,
                 0,
                 0,
                 0,
                 0,
                 -focal,
                 0,
                 0,
                 0,
                 0,
                 depth,
                 -1,
                 0,
                 0,
                 nearPlane * depth,
                 0},
            };
        }
    } // namespace

    void SceneCameraController::Reset(const SceneCameraSpawn& spawn)
    {
        orbitYaw_ = freeYaw_ = spawn.yaw;
        orbitPitch_ = freePitch_ = spawn.pitch;
        orbitDistance_ = spawn.orbitDistance;
        freePosition_ = spawn.position;
        orbitTarget_ = {0.0f, 0.25f, 0.0f};
        if (freePosition_)
        {
            // Центр орбиты лежит на луче взгляда из точки старта.
            const auto basis = MakeCameraBasis(spawn.yaw, spawn.pitch);
            orbitTarget_ = OrbitPosition(*freePosition_, basis, -orbitDistance_);
        }
    }

    SceneCamera SceneCameraController::Update(const SceneFrameInput& input,
                                              CharacterMovement* player,
                                              std::span<const AxisAlignedBox> obstacles)
    {
        const auto& controls = input.camera;
        const float orbitDistance = AdjustOrbitDistance(input.extent, orbitDistance_);
        constexpr float fullTurn = 2.0f * std::numbers::pi_v<float>;
        if (controls.mode == CameraMode::Orbit)
        {
            constexpr float orbitSpeed = 1.1f;
            constexpr float pitchLimit = 1.35f;
            orbitYaw_ = std::remainder(
                orbitYaw_ + controls.orbitHorizontal * orbitSpeed * input.deltaSeconds, fullTurn);
            orbitPitch_ =
                std::clamp(orbitPitch_ + controls.orbitVertical * orbitSpeed * input.deltaSeconds,
                           -pitchLimit,
                           pitchLimit);
            const auto basis = MakeCameraBasis(orbitYaw_, orbitPitch_);
            return MakeCamera(input.extent,
                              OrbitPosition(orbitTarget_, basis, orbitDistance),
                              basis,
                              orbitDistance);
        }

        // Если точка старта не задана, берём исходное положение орбитальной камеры.
        if (!freePosition_)
            freePosition_ =
                OrbitPosition(orbitTarget_, MakeCameraBasis(freeYaw_, freePitch_), orbitDistance);

        constexpr float mouseSensitivity = 0.0025f;
        constexpr float pitchLimit = 1.55334f;
        freeYaw_ = std::remainder(freeYaw_ - controls.mouseX * mouseSensitivity, fullTurn);
        freePitch_ =
            std::clamp(freePitch_ + controls.mouseY * mouseSensitivity, -pitchLimit, pitchLimit);
        const auto basis = MakeCameraBasis(freeYaw_, freePitch_);

        const float forward = static_cast<float>(controls.moveForward);
        const float right = static_cast<float>(controls.moveRight);
        if (player)
        {
            // При ходьбе взгляд вверх и вниз не меняет направление движения по полу.
            const auto heading = MakeCameraBasis(freeYaw_, 0.0f);
            player->Update({heading.right[0] * right - heading.back[0] * forward,
                            heading.right[2] * right - heading.back[2] * forward},
                           input.deltaSeconds,
                           obstacles);
            freePosition_ = player->GetEyePosition();
            return MakeCamera(input.extent, *freePosition_, basis, orbitDistance);
        }

        constexpr float moveSpeed = 3.0f;
        // Делим на длину ввода, чтобы два нажатия не ускоряли движение по диагонали.
        const float step =
            moveSpeed * input.deltaSeconds / std::max(1.0f, std::hypot(forward, right));
        for (std::size_t axis = 0; axis < freePosition_->size(); ++axis)
            (*freePosition_)[axis] +=
                (basis.right[axis] * right - basis.back[axis] * forward) * step;

        return MakeCamera(input.extent, *freePosition_, basis, orbitDistance);
    }
} // namespace Eugenix
