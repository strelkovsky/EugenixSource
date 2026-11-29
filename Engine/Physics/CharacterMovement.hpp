#pragma once
#include "CollisionWorld.hpp"

namespace Eugenix
{
    struct PlayerMovementSettings
    {
        float halfWidth = 0.28f;
        float height = 1.76f;
        float eyeHeight = 1.58f;
        float speed = 3.0f;
        float stepHeight = 0.24f;
    };

    class CharacterMovement final
    {
    public:
        CharacterMovement(const std::array<float, 3>& eyePosition, PlayerMovementSettings settings);

        void Update(const std::array<float, 2>& direction,
                    float deltaSeconds,
                    const CollisionWorld& collision);
        [[nodiscard]] AxisAlignedBox GetBounds() const;
        [[nodiscard]] std::array<float, 3> GetEyePosition() const;
        [[nodiscard]] const std::array<float, 3>& GetFeetPosition() const noexcept
        {
            return feet_;
        }

    private:
        [[nodiscard]] AxisAlignedBox BoundsAt(const std::array<float, 3>& feet) const;
        bool Slide(std::array<float, 3>& feet,
                   std::array<float, 3> displacement,
                   const CollisionWorld& collision) const;

        PlayerMovementSettings settings_;
        std::array<float, 3> feet_;
        float fallSpeed_ = 0.0f;
        bool grounded_ = false;
    };
} // namespace Eugenix
