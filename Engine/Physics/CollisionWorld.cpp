#include "CollisionWorld.hpp"
#include <algorithm>
#include <limits>

namespace Eugenix
{
    namespace
    {
        struct BoxContact
        {
            double fraction;
            std::size_t axis;
        };

        std::array<double, 3> Difference(const std::array<float, 3>& end,
                                         const std::array<float, 3>& start)
        {
            return {static_cast<double>(end[0]) - start[0],
                    static_cast<double>(end[1]) - start[1],
                    static_cast<double>(end[2]) - start[2]};
        }

        std::optional<BoxContact> IntersectBox(const AxisAlignedBox& moving,
                                               const std::array<double, 3>& displacement,
                                               const AxisAlignedBox& obstacle,
                                               bool includeBoundary)
        {
            double enter = -std::numeric_limits<double>::infinity();
            double leave = std::numeric_limits<double>::infinity();
            std::size_t hitAxis = 0;
            for (std::size_t axis = 0; axis < displacement.size(); ++axis)
            {
                // На каждой оси находим интервал времени перекрытия объёмов.
                const double minimum =
                    static_cast<double>(obstacle.minimum[axis]) - moving.maximum[axis];
                const double maximum =
                    static_cast<double>(obstacle.maximum[axis]) - moving.minimum[axis];
                const double step = displacement[axis];
                if (step == 0.0)
                {
                    if (includeBoundary ? minimum > 0.0 || maximum < 0.0
                                        : minimum >= 0.0 || maximum <= 0.0)
                        return std::nullopt;
                    continue;
                }

                const double first = minimum / step;
                const double last = maximum / step;
                const double entry = std::min(first, last);
                if (entry > enter)
                {
                    enter = entry;
                    hitAxis = axis;
                }
                leave = std::min(leave, std::max(first, last));
                if (includeBoundary ? enter > leave : enter >= leave)
                    return std::nullopt;
            }

            if (enter > 1.0 || (includeBoundary ? leave < 0.0 : leave <= 0.0))
                return std::nullopt;
            return BoxContact{std::max(0.0, enter), hitAxis};
        }
    } // namespace

    bool Overlaps(const AxisAlignedBox& a, const AxisAlignedBox& b)
    {
        for (std::size_t axis = 0; axis < a.minimum.size(); ++axis)
            if (a.minimum[axis] >= b.maximum[axis] || a.maximum[axis] <= b.minimum[axis])
                return false;
        return true;
    }

    std::optional<double> SegmentEntry(const AxisAlignedBox& bounds,
                                       const std::array<float, 3>& start,
                                       const std::array<float, 3>& end)
    {
        const auto contact = IntersectBox({start, start}, Difference(end, start), bounds, true);
        return contact ? std::optional{contact->fraction} : std::nullopt;
    }

    ColliderId CollisionWorld::AddCollider(AxisAlignedBox bounds, CollisionLayer layer)
    {
        const auto id = colliders_.size();
        colliders_.push_back({bounds, layer});
        return id;
    }

    void CollisionWorld::SetBounds(ColliderId collider, AxisAlignedBox bounds)
    {
        colliders_[collider].bounds = bounds;
    }

    const AxisAlignedBox& CollisionWorld::GetBounds(ColliderId collider) const
    {
        return colliders_[collider].bounds;
    }

    std::optional<CollisionHit> CollisionWorld::TraceRay(const std::array<float, 3>& start,
                                                         const std::array<float, 3>& end,
                                                         CollisionLayer mask) const
    {
        return Trace({start, start}, Difference(end, start), mask, true);
    }

    std::optional<CollisionHit> CollisionWorld::SweepBox(const AxisAlignedBox& bounds,
                                                         const std::array<float, 3>& displacement,
                                                         CollisionLayer mask) const
    {
        return Trace(bounds, {displacement[0], displacement[1], displacement[2]}, mask, false);
    }

    std::optional<CollisionHit> CollisionWorld::Trace(const AxisAlignedBox& bounds,
                                                      const std::array<double, 3>& displacement,
                                                      CollisionLayer mask,
                                                      bool includeBoundary) const
    {
        std::optional<CollisionHit> best;
        for (ColliderId id = 0; id < colliders_.size(); ++id)
        {
            const auto& collider = colliders_[id];
            if ((static_cast<unsigned>(mask) & static_cast<unsigned>(collider.layer)) == 0)
                continue;
            const auto hit = IntersectBox(bounds, displacement, collider.bounds, includeBoundary);
            if (hit && (!best || hit->fraction < best->fraction))
            {
                const bool startsOverlapping =
                    hit->fraction == 0.0 && Overlaps(bounds, collider.bounds);
                best = CollisionHit{id, hit->fraction, hit->axis, startsOverlapping};
            }
        }
        return best;
    }
} // namespace Eugenix
