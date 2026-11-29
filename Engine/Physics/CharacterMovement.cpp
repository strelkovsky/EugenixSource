#include "CharacterMovement.hpp"
#include <algorithm>
#include <cmath>

namespace Eugenix
{
    CharacterMovement::CharacterMovement(const std::array<float, 3>& eyePosition,
                                         PlayerMovementSettings settings)
        : settings_(settings), feet_(eyePosition)
    {
        feet_[1] -= settings_.eyeHeight;
    }

    AxisAlignedBox CharacterMovement::BoundsAt(const std::array<float, 3>& feet) const
    {
        const auto& [x, y, z] = feet;
        const float half = settings_.halfWidth;
        return {{x - half, y, z - half}, {x + half, y + settings_.height, z + half}};
    }

    AxisAlignedBox CharacterMovement::GetBounds() const
    {
        return BoundsAt(feet_);
    }

    std::array<float, 3> CharacterMovement::GetEyePosition() const
    {
        return {feet_[0], feet_[1] + settings_.eyeHeight, feet_[2]};
    }

    bool CharacterMovement::Slide(std::array<float, 3>& feet,
                                  std::array<float, 3> displacement,
                                  const CollisionWorld& collision) const
    {
        bool blocked = false;
        // Одно столкновение убирает компоненту по одной оси. Остаток даёт скольжение.
        for (std::size_t iteration = 0; iteration < displacement.size(); ++iteration)
        {
            if (displacement[0] == 0.0f && displacement[1] == 0.0f && displacement[2] == 0.0f)
                break;
            const auto hit =
                collision.SweepBox(BoundsAt(feet), displacement, CollisionLayer::Solid);
            const double fraction = hit ? hit->fraction : 1.0;
            for (std::size_t axis = 0; axis < feet.size(); ++axis)
                feet[axis] += static_cast<float>(displacement[axis] * fraction);
            if (!hit)
                break;
            if (hit->startsOverlapping)
                return true;

            blocked = true;
            const auto& hitBox = collision.GetBounds(hit->collider);
            const auto axis = hit->axis;
            const float skin = std::min(0.001f, settings_.halfWidth * 0.05f);
            // Ставим объём точно у препятствия с малым зазором против ошибок округления.
            if (displacement[axis] > 0.0f)
            {
                const float upper = axis == 1 ? settings_.height : settings_.halfWidth;
                feet[axis] = hitBox.minimum[axis] - upper - skin;
            }
            else
            {
                const float lower = axis == 1 ? 0.0f : settings_.halfWidth;
                feet[axis] = hitBox.maximum[axis] + lower + skin;
            }
            for (auto& value : displacement)
                value *= static_cast<float>(1.0 - fraction);
            displacement[axis] = 0.0f;
        }
        return blocked;
    }

    void CharacterMovement::Update(const std::array<float, 2>& direction,
                                   float deltaSeconds,
                                   const CollisionWorld& collision)
    {
        if (!(deltaSeconds > 0.0f) || !std::isfinite(deltaSeconds))
            return;
        const float interval = std::min(deltaSeconds, 2.0f);
        const int substeps = static_cast<int>(std::ceil(interval * 60.0f));
        const float dt = interval / static_cast<float>(substeps);
        const float length = std::max(1.0f, std::hypot(direction[0], direction[1]));
        const float distance = settings_.speed * dt / length;
        const std::array<float, 3> horizontal{
            direction[0] * distance, 0.0f, direction[1] * distance};

        for (int step = 0; step < substeps; ++step)
        {
            const auto start = feet_;
            if (Slide(feet_, horizontal, collision) && grounded_ && settings_.stepHeight > 0.0f)
            {
                auto raised = start;
                // Потолок может ограничить подъём. Используем доступную высоту.
                Slide(raised, {0.0f, settings_.stepHeight, 0.0f}, collision);
                const float rise = raised[1] - start[1];
                if (rise > 0.0f)
                {
                    Slide(raised, horizontal, collision);
                    const float gained = (raised[0] - feet_[0]) * horizontal[0] +
                                         (raised[2] - feet_[2]) * horizontal[2];
                    if (gained > 0.0f && Slide(raised, {0.0f, -rise - 0.002f, 0.0f}, collision))
                        feet_ = raised;
                }
            }

            constexpr float gravity = 9.81f;
            fallSpeed_ += gravity * dt;
            grounded_ = Slide(feet_, {0.0f, -fallSpeed_ * dt, 0.0f}, collision);
            if (grounded_)
                fallSpeed_ = 0.0f;
        }
    }
} // namespace Eugenix
