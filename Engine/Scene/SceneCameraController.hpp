#pragma once
#include "Graphics/Scene.hpp"
#include "Physics/CharacterMovement.hpp"

namespace Eugenix
{
    struct SceneCameraSpawn
    {
        std::optional<std::array<float, 3>> position;
        float yaw = 0.0f;
        float pitch = 0.0f;
        float orbitDistance = 8.5f;
    };

    struct FreeCameraPose
    {
        std::array<float, 3> position;
        float yaw;
        float pitch;
    };

    class SceneCameraController final
    {
    public:
        void Reset(const SceneCameraSpawn& spawn);
        void Tick(const SceneCameraInput& controls,
                  float deltaSeconds,
                  CharacterMovement* player = nullptr,
                  const CollisionWorld& collision = {});
        [[nodiscard]] SceneCamera GetCamera(RHI::Extent2D extent) const;
        [[nodiscard]] std::array<float, 3> GetFreeForward() const;
        [[nodiscard]] FreeCameraPose GetFreePose() const noexcept;
        void SetFreePose(const FreeCameraPose& pose) noexcept;

        [[nodiscard]] const std::array<float, 3>& GetFreePosition() const noexcept
        {
            return freePosition_;
        }

    private:
        std::array<float, 3> orbitTarget_{0.0f, 0.25f, 0.0f};
        float orbitDistance_ = 8.5f;
        float orbitYaw_ = 0.0f;
        float orbitPitch_ = 0.0f;
        float freeYaw_ = 0.0f;
        float freePitch_ = 0.0f;
        std::array<float, 3> freePosition_{};
        CameraMode mode_ = CameraMode::Free;
    };
} // namespace Eugenix
