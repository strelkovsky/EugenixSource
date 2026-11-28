#include "CharacterMovement.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace Eugenix
{
    bool Overlaps(const AxisAlignedBox& a, const AxisAlignedBox& b)
    {
        for (std::size_t axis = 0; axis < a.minimum.size(); ++axis)
            if (a.minimum[axis] >= b.maximum[axis] || a.maximum[axis] <= b.minimum[axis])
                return false;
        return true;
    }

    std::optional<BoxContact> SweepBox(const AxisAlignedBox& moving,
                                       const std::array<float, 3>& displacement,
                                       const AxisAlignedBox& obstacle)
    {
        BoxContact contact{-std::numeric_limits<double>::infinity(), 0};
        double leave = std::numeric_limits<double>::infinity();
        for (std::size_t axis = 0; axis < displacement.size(); ++axis)
        {
            const double distance = displacement[axis];
            if (distance == 0.0)
            {
                if (moving.minimum[axis] >= obstacle.maximum[axis] ||
                    moving.maximum[axis] <= obstacle.minimum[axis])
                    return std::nullopt;
                continue;
            }
            // На каждой оси находим интервал времени перекрытия объёмов.
            const double first =
                (static_cast<double>(obstacle.minimum[axis]) - moving.maximum[axis]) / distance;
            const double last =
                (static_cast<double>(obstacle.maximum[axis]) - moving.minimum[axis]) / distance;
            const double enter = std::min(first, last);
            if (enter > contact.fraction)
                contact = {enter, axis};
            leave = std::min(leave, std::max(first, last));
            if (contact.fraction >= leave)
                return std::nullopt;
        }
        if (contact.fraction < 0.0 || contact.fraction > 1.0)
            return std::nullopt;
        return contact;
    }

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
                                  std::span<const AxisAlignedBox> obstacles) const
    {
        bool blocked = false;
        // Одно столкновение убирает компоненту по одной оси. Остаток даёт скольжение.
        for (std::size_t iteration = 0; iteration < displacement.size(); ++iteration)
        {
            if (displacement[0] == 0.0f && displacement[1] == 0.0f && displacement[2] == 0.0f)
                break;
            const auto bounds = BoundsAt(feet);
            const AxisAlignedBox* hitBox = nullptr;
            BoxContact hit{1.0, 0};
            for (const auto& obstacle : obstacles)
            {
                const auto candidate = SweepBox(bounds, displacement, obstacle);
                if (candidate && (!hitBox || candidate->fraction < hit.fraction))
                {
                    hit = *candidate;
                    hitBox = &obstacle;
                }
            }
            for (std::size_t axis = 0; axis < feet.size(); ++axis)
                feet[axis] += static_cast<float>(displacement[axis] * hit.fraction);
            if (!hitBox)
                break;

            blocked = true;
            const auto axis = hit.axis;
            const float skin = std::min(0.001f, settings_.halfWidth * 0.05f);
            // Ставим объём точно у препятствия с малым зазором против ошибок округления.
            if (displacement[axis] > 0.0f)
            {
                const float upper = axis == 1 ? settings_.height : settings_.halfWidth;
                feet[axis] = hitBox->minimum[axis] - upper - skin;
            }
            else
            {
                const float lower = axis == 1 ? 0.0f : settings_.halfWidth;
                feet[axis] = hitBox->maximum[axis] + lower + skin;
            }
            for (auto& value : displacement)
                value *= static_cast<float>(1.0 - hit.fraction);
            displacement[axis] = 0.0f;
        }
        return blocked;
    }

    void CharacterMovement::Update(const std::array<float, 2>& direction,
                                   float deltaSeconds,
                                   std::span<const AxisAlignedBox> obstacles)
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
            if (Slide(feet_, horizontal, obstacles) && grounded_ && settings_.stepHeight > 0.0f)
            {
                auto raised = start;
                // Потолок может ограничить подъём. Используем доступную высоту.
                Slide(raised, {0.0f, settings_.stepHeight, 0.0f}, obstacles);
                const float rise = raised[1] - start[1];
                if (rise > 0.0f)
                {
                    Slide(raised, horizontal, obstacles);
                    const float gained = (raised[0] - feet_[0]) * horizontal[0] +
                                         (raised[2] - feet_[2]) * horizontal[2];
                    if (gained > 0.0f && Slide(raised, {0.0f, -rise - 0.002f, 0.0f}, obstacles))
                        feet_ = raised;
                }
            }

            constexpr float gravity = 9.81f;
            fallSpeed_ += gravity * dt;
            grounded_ = Slide(feet_, {0.0f, -fallSpeed_ * dt, 0.0f}, obstacles);
            if (grounded_)
                fallSpeed_ = 0.0f;
        }
    }
} // namespace Eugenix
