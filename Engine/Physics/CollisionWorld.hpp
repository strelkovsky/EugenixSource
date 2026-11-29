#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Eugenix
{
    struct AxisAlignedBox
    {
        std::array<float, 3> minimum;
        std::array<float, 3> maximum;
    };

    enum class CollisionLayer : std::uint8_t
    {
        Solid = 1 << 0,
        Interactable = 1 << 1,
        Character = 1 << 2
    };

    constexpr CollisionLayer operator|(CollisionLayer lhs, CollisionLayer rhs) noexcept
    {
        return static_cast<CollisionLayer>(static_cast<unsigned>(lhs) | static_cast<unsigned>(rhs));
    }

    using ColliderId = std::size_t;

    struct CollisionHit
    {
        ColliderId collider;
        double fraction;
        std::size_t axis;
        bool startsOverlapping;
    };

    [[nodiscard]] bool Overlaps(const AxisAlignedBox& a, const AxisAlignedBox& b);
    [[nodiscard]] std::optional<double> SegmentEntry(const AxisAlignedBox& bounds,
                                                     const std::array<float, 3>& start,
                                                     const std::array<float, 3>& end);

    class CollisionWorld final
    {
    public:
        ColliderId AddCollider(AxisAlignedBox bounds, CollisionLayer layer);
        void SetBounds(ColliderId collider, AxisAlignedBox bounds);
        [[nodiscard]] const AxisAlignedBox& GetBounds(ColliderId collider) const;

        // При равной дистанции выбирается коллайдер, добавленный раньше.
        [[nodiscard]] std::optional<CollisionHit> TraceRay(const std::array<float, 3>& start,
                                                           const std::array<float, 3>& end,
                                                           CollisionLayer mask) const;
        // Нулевое смещение проверяет начальное перекрытие. Касание боком допускает скольжение.
        [[nodiscard]] std::optional<CollisionHit> SweepBox(const AxisAlignedBox& bounds,
                                                           const std::array<float, 3>& displacement,
                                                           CollisionLayer mask) const;

    private:
        struct Collider
        {
            AxisAlignedBox bounds;
            CollisionLayer layer;
        };

        [[nodiscard]] std::optional<CollisionHit> Trace(const AxisAlignedBox& bounds,
                                                        const std::array<double, 3>& displacement,
                                                        CollisionLayer mask,
                                                        bool includeBoundary) const;

        std::vector<Collider> colliders_;
    };
} // namespace Eugenix
