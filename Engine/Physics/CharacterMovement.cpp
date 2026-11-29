#include "CharacterMovement.hpp"
#include <algorithm>
#include <cmath>

namespace Eugenix
{
    namespace
    {
        constexpr float CrouchHeightScale = 0.60f;
        constexpr float CrouchSpeedScale = 0.50f;
        constexpr float Gravity = 9.81f;
        constexpr float JumpHeight = 0.45f;
    } // namespace

    CharacterMovement::CharacterMovement(const std::array<float, 3>& eyePosition,
                                         PlayerMovementSettings settings)
        : settings_(settings), feet_(eyePosition)
    {
        feet_[1] -= settings_.eyeHeight;
    }

    AxisAlignedBox CharacterMovement::BoundsAt(const std::array<float, 3>& feet, float height) const
    {
        const auto& [x, y, z] = feet;
        const float half = settings_.halfWidth;
        return {{x - half, y, z - half}, {x + half, y + height, z + half}};
    }

    float CharacterMovement::GetHeight() const noexcept
    {
        return settings_.height * (crouched_ ? CrouchHeightScale : 1.0f);
    }

    AxisAlignedBox CharacterMovement::GetBounds() const
    {
        return BoundsAt(feet_, GetHeight());
    }

    std::array<float, 3> CharacterMovement::GetEyePosition() const
    {
        const float eyeHeight = settings_.eyeHeight * (crouched_ ? CrouchHeightScale : 1.0f);
        return {feet_[0], feet_[1] + eyeHeight, feet_[2]};
    }

    CharacterMovementState CharacterMovement::GetState() const noexcept
    {
        return {feet_, horizontalVelocity_, verticalVelocity_, crouched_};
    }

    void CharacterMovement::RestoreState(const CharacterMovementState& state) noexcept
    {
        feet_ = state.feet;
        horizontalVelocity_ = state.horizontalVelocity;
        verticalVelocity_ = state.verticalVelocity;
        crouched_ = state.crouched;
    }

    void CharacterMovement::UpdateHorizontalVelocity(const std::array<float, 2>& direction,
                                                     float deltaSeconds,
                                                     bool grounded)
    {
        const float maxSpeed = settings_.speed * (crouched_ ? CrouchSpeedScale : 1.0f);
        auto& [vx, vz] = horizontalVelocity_;
        const float speed = std::hypot(vx, vz);
        if (grounded && speed > 0.0f)
        {
            constexpr float friction = 10.0f;
            const float stopSpeed = maxSpeed * 0.4f;
            // Минимальная скорость в формуле трения позволяет остановиться за конечное время.
            const float drop = std::max(speed, stopSpeed) * friction * deltaSeconds;
            const float scale = std::max(0.0f, speed - drop) / speed;
            vx *= scale;
            vz *= scale;
        }

        const float length = std::hypot(direction[0], direction[1]);
        if (length > 0.0f)
        {
            const float x = direction[0] / length;
            const float z = direction[1] / length;
            const float wishSpeed = maxSpeed * std::min(1.0f, length);
            const float targetSpeed = grounded ? wishSpeed : wishSpeed * 0.4f;
            // Добавляем скорость только вдоль ввода, сохраняя инерцию поперёк него.
            const float remaining = targetSpeed - (vx * x + vz * z);
            const float acceleration = grounded ? 18.0f : 3.0f;
            const float gain = std::clamp(remaining, 0.0f, acceleration * wishSpeed * deltaSeconds);
            vx += x * gain;
            vz += z * gain;
        }

        const float newSpeed = std::hypot(vx, vz);
        if (grounded && newSpeed > maxSpeed)
        {
            vx *= maxSpeed / newSpeed;
            vz *= maxSpeed / newSpeed;
        }
    }

    std::bitset<3> CharacterMovement::Slide(std::array<float, 3>& feet,
                                            std::array<float, 3> displacement,
                                            const CollisionWorld& collision) const
    {
        std::bitset<3> blocked;
        const float height = GetHeight();
        // Одно столкновение убирает компоненту по одной оси. Остаток даёт скольжение.
        for (std::size_t iteration = 0; iteration < displacement.size(); ++iteration)
        {
            if (displacement[0] == 0.0f && displacement[1] == 0.0f && displacement[2] == 0.0f)
                break;
            const auto hit =
                collision.SweepBox(BoundsAt(feet, height), displacement, CollisionLayer::Solid);
            const double fraction = hit ? hit->fraction : 1.0;
            for (std::size_t axis = 0; axis < feet.size(); ++axis)
                feet[axis] += static_cast<float>(displacement[axis] * fraction);
            if (!hit)
                break;
            if (hit->startsOverlapping)
                return std::bitset<3>{0b111};

            const auto& hitBox = collision.GetBounds(hit->collider);
            const auto axis = hit->axis;
            blocked.set(axis);
            const float skin = std::min(0.001f, settings_.halfWidth * 0.05f);
            // Ставим объём точно у препятствия с малым зазором против ошибок округления.
            if (displacement[axis] > 0.0f)
            {
                const float upper = axis == 1 ? height : settings_.halfWidth;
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

    void CharacterMovement::MoveHorizontal(float deltaSeconds,
                                           bool grounded,
                                           const CollisionWorld& collision)
    {
        const std::array<float, 3> displacement{
            horizontalVelocity_[0] * deltaSeconds, 0.0f, horizontalVelocity_[1] * deltaSeconds};
        const auto start = feet_;
        auto blocked = Slide(feet_, displacement, collision);
        if (blocked.any() && grounded && settings_.stepHeight > 0.0f)
        {
            auto raised = start;
            // Сравниваем обычное скольжение с проходом через ступень на доступной высоте.
            Slide(raised, {0.0f, settings_.stepHeight, 0.0f}, collision);
            const float rise = raised[1] - start[1];
            if (rise > 0.0f)
            {
                const auto stepBlocked = Slide(raised, displacement, collision);
                const float gained = (raised[0] - feet_[0]) * displacement[0] +
                                     (raised[2] - feet_[2]) * displacement[2];
                if (gained > 0.0f && Slide(raised, {0.0f, -rise - 0.002f, 0.0f}, collision).test(1))
                {
                    feet_ = raised;
                    blocked = stepBlocked;
                }
            }
        }
        if (blocked.test(0))
            horizontalVelocity_[0] = 0.0f;
        if (blocked.test(2))
            horizontalVelocity_[1] = 0.0f;
    }

    void CharacterMovement::Update(const CharacterMovementInput& input,
                                   float deltaSeconds,
                                   const CollisionWorld& collision)
    {
        if (!(deltaSeconds > 0.0f) || !std::isfinite(deltaSeconds))
            return;
        const float interval = std::min(deltaSeconds, 2.0f);
        const int substeps = static_cast<int>(std::ceil(interval * 60.0f));
        const float dt = interval / static_cast<float>(substeps);
        for (int step = 0; step < substeps; ++step)
        {
            // Стопы остаются на месте. При вставании проверяем полный стоячий объём.
            crouched_ =
                input.crouchHeld ||
                (crouched_ &&
                 collision.SweepBox(BoundsAt(feet_, settings_.height), {}, CollisionLayer::Solid));
            bool grounded =
                verticalVelocity_ <= 0.0f &&
                collision.SweepBox(GetBounds(), {0.0f, -0.002f, 0.0f}, CollisionLayer::Solid);
            // Нажатие расходуется в первом подшаге, в том числе если игрок уже в воздухе.
            if (step == 0 && input.jumpPressed && grounded)
            {
                verticalVelocity_ = std::sqrt(2.0f * Gravity * JumpHeight);
                grounded = false;
            }

            UpdateHorizontalVelocity(input.direction, dt, grounded);
            MoveHorizontal(dt, grounded, collision);

            // Половина гравитации учитывается до перемещения, вторая половина — после.
            const float verticalStep = (verticalVelocity_ - Gravity * dt * 0.5f) * dt;
            verticalVelocity_ -= Gravity * dt;
            if (Slide(feet_, {0.0f, verticalStep, 0.0f}, collision).test(1))
                verticalVelocity_ = 0.0f;
        }
    }
} // namespace Eugenix
