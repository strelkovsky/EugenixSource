#pragma once
#include <array>
#include <cstddef>
#include <optional>
#include <span>

namespace Eugenix
{
    struct AxisAlignedBox
    {
        std::array<float, 3> minimum;
        std::array<float, 3> maximum;
    };

    struct BoxContact
    {
        double fraction;
        std::size_t axis;
    };

    [[nodiscard]] bool Overlaps(const AxisAlignedBox& a, const AxisAlignedBox& b);
    [[nodiscard]] std::optional<BoxContact> SweepBox(const AxisAlignedBox& moving,
                                                     const std::array<float, 3>& displacement,
                                                     const AxisAlignedBox& obstacle);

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
                    std::span<const AxisAlignedBox> obstacles);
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
                   std::span<const AxisAlignedBox> obstacles) const;

        PlayerMovementSettings settings_;
        std::array<float, 3> feet_;
        float fallSpeed_ = 0.0f;
        bool grounded_ = false;
    };
} // namespace Eugenix
