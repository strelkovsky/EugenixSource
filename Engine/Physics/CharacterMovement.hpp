#pragma once
#include "CollisionWorld.hpp"
#include <bitset>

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

    struct CharacterMovementInput
    {
        std::array<float, 2> direction{};
        bool jumpPressed = false;
        bool crouchHeld = false;
    };

    struct CharacterMovementState
    {
        std::array<float, 3> feet;
        std::array<float, 2> horizontalVelocity;
        float verticalVelocity;
        bool crouched;
    };

    class CharacterMovement final
    {
    public:
        CharacterMovement(const std::array<float, 3>& eyePosition, PlayerMovementSettings settings);

        void Update(const CharacterMovementInput& input,
                    float deltaSeconds,
                    const CollisionWorld& collision);
        [[nodiscard]] AxisAlignedBox GetBounds() const;
        [[nodiscard]] std::array<float, 3> GetEyePosition() const;
        [[nodiscard]] CharacterMovementState GetState() const noexcept;
        void RestoreState(const CharacterMovementState& state) noexcept;
        [[nodiscard]] const std::array<float, 3>& GetFeetPosition() const noexcept
        {
            return feet_;
        }

    private:
        [[nodiscard]] AxisAlignedBox BoundsAt(const std::array<float, 3>& feet, float height) const;
        [[nodiscard]] float GetHeight() const noexcept;
        void UpdateHorizontalVelocity(const std::array<float, 2>& direction,
                                      float deltaSeconds,
                                      bool grounded);
        std::bitset<3> Slide(std::array<float, 3>& feet,
                             std::array<float, 3> displacement,
                             const CollisionWorld& collision) const;
        void MoveHorizontal(float deltaSeconds, bool grounded, const CollisionWorld& collision);

        PlayerMovementSettings settings_;
        std::array<float, 3> feet_;
        std::array<float, 2> horizontalVelocity_{};
        float verticalVelocity_ = 0.0f;
        bool crouched_ = false;
    };
} // namespace Eugenix
