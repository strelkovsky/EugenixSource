#include "LevelLoader.hpp"
#include "Graphics/TransformMatrix.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace Eugenix
{
    namespace
    {
        using Position = std::array<float, 3>;

        float CheckedCoordinate(double value)
        {
            if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
                throw std::runtime_error("Transformed coordinates are out of range");
            return static_cast<float>(value);
        }

        AxisAlignedBox
        TranslateBounds(AxisAlignedBox bounds, const Position& from, const Position& to)
        {
            for (std::size_t axis = 0; axis < from.size(); ++axis)
            {
                const double shift = static_cast<double>(to[axis]) - from[axis];
                bounds.minimum[axis] = CheckedCoordinate(bounds.minimum[axis] + shift);
                bounds.maximum[axis] = CheckedCoordinate(bounds.maximum[axis] + shift);
                if (bounds.minimum[axis] >= bounds.maximum[axis])
                    throw std::runtime_error("Transformed bounds collapse");
            }
            return bounds;
        }

        AxisAlignedBox TransformBounds(const AxisAlignedBox& box,
                                       const Transform& reference,
                                       const Transform& transform)
        {
            if (reference.yaw == transform.yaw && reference.pitch == transform.pitch &&
                reference.scale == transform.scale)
                return TranslateBounds(box, reference.position, transform.position);

            // Исходный объём задан в мировых осях. Применяем изменение позы и снова строим AABB.
            auto from = reference;
            from.scale = {1.0f, 1.0f, 1.0f};
            const auto rotation = MakeTransformMatrix(from);
            const auto matrix = MakeTransformMatrix(transform);
            constexpr float inf = std::numeric_limits<float>::infinity();
            AxisAlignedBox result{{inf, inf, inf}, {-inf, -inf, -inf}};
            for (unsigned corner = 0; corner < 8; ++corner)
            {
                std::array<double, 3> offset, local{};
                for (std::size_t axis = 0; axis < offset.size(); ++axis)
                {
                    const auto value =
                        (corner & (1u << axis)) ? box.maximum[axis] : box.minimum[axis];
                    offset[axis] = static_cast<double>(value) - reference.position[axis];
                }
                for (std::size_t axis = 0; axis < local.size(); ++axis)
                {
                    for (std::size_t row = 0; row < offset.size(); ++row)
                        local[axis] += rotation[axis * 4 + row] * offset[row];
                    local[axis] /= reference.scale[axis];
                }
                for (std::size_t row = 0; row < local.size(); ++row)
                {
                    double coordinate = transform.position[row];
                    for (std::size_t axis = 0; axis < local.size(); ++axis)
                        coordinate += matrix[axis * 4 + row] * local[axis];
                    const auto value = CheckedCoordinate(coordinate);
                    result.minimum[row] = std::min(result.minimum[row], value);
                    result.maximum[row] = std::max(result.maximum[row], value);
                }
            }
            for (std::size_t axis = 0; axis < result.minimum.size(); ++axis)
                if (result.minimum[axis] >= result.maximum[axis])
                    throw std::runtime_error("Transformed bounds collapse");
            return result;
        }

        bool OverlapsSolid(const LoadedLevel& level, const AxisAlignedBox& bounds)
        {
            return std::ranges::any_of(level.colliders,
                                       [&](const auto& box) { return Overlaps(box, bounds); }) ||
                   std::ranges::any_of(
                       level.doors,
                       [&](const auto& door)
                       { return door.collider && Overlaps(*door.collider, bounds); });
        }
    } // namespace

    std::optional<AxisAlignedBox> ApplyEntityTransform(LoadedLevel& level,
                                                       std::size_t index,
                                                       Transform transform,
                                                       float doorFraction,
                                                       const AxisAlignedBox* playerBounds)
    {
        auto& entity = level.entities.at(index);
        const auto& placement = level.placements.at(index);
        if (!entity.transform)
            throw std::runtime_error("Entity has no transform");
        if (!std::ranges::all_of(transform.position, [](float x) { return std::isfinite(x); }) ||
            !std::ranges::all_of(transform.scale,
                                 [](float x) { return std::isfinite(x) && x != 0; }) ||
            !std::isfinite(transform.yaw) || !std::isfinite(transform.pitch))
            throw std::runtime_error("Transform must be finite and scale must be nonzero");
        constexpr float turn = 2.0f * std::numbers::pi_v<float>;
        transform.yaw = std::remainder(transform.yaw, turn);
        transform.pitch = std::remainder(transform.pitch, turn);

        if (entity.kind == InspectionEntityKind::Spawn)
        {
            constexpr float pitchLimit = 89.0f * (std::numbers::pi_v<float> / 180.0f);
            if (std::abs(transform.pitch) > pitchLimit)
                throw std::runtime_error("Spawn pitch must be between -89 and 89 degrees");
            if (level.cameraSpawnEntity == index)
            {
                if (level.player &&
                    OverlapsSolid(level,
                                  CharacterMovement(transform.position, *level.player).GetBounds()))
                    throw std::runtime_error("Player spawn overlaps a solid collider");
                level.camera.position = transform.position;
            }
            transform.scale = entity.transform->scale;
            entity.transform = transform;
            return {};
        }

        const auto bounds = placement.referenceBounds
                                ? std::optional{TransformBounds(
                                      *placement.referenceBounds, placement.reference, transform)}
                                : std::nullopt;
        auto world = transform;
        std::optional<AxisAlignedBox> movingBounds;
        if (entity.kind == InspectionEntityKind::Door)
        {
            auto& door = level.doors[placement.objectIndex];
            Position opened;
            for (std::size_t axis = 0; axis < opened.size(); ++axis)
            {
                opened[axis] = CheckedCoordinate(static_cast<double>(transform.position[axis]) +
                                                 door.openOffset[axis]);
                world.position[axis] =
                    std::lerp(transform.position[axis], opened[axis], doorFraction);
            }
            if (opened == transform.position)
                throw std::runtime_error("openOffset must move the door");
            if (bounds)
            {
                (void)TranslateBounds(*bounds, transform.position, opened);
                movingBounds = TranslateBounds(*bounds, transform.position, world.position);
                if (playerBounds && Overlaps(*movingBounds, *playerBounds))
                    throw std::runtime_error("Door collider overlaps the player");
                if (level.player &&
                    Overlaps(*bounds,
                             CharacterMovement(*level.camera.position, *level.player).GetBounds()))
                    throw std::runtime_error("Door collider overlaps the player spawn");
            }
            door.closedPosition = transform.position;
            door.openPosition = opened;
            door.collider = bounds;
        }
        else if (entity.kind == InspectionEntityKind::Trigger)
            level.triggers[placement.objectIndex].bounds = *bounds;
        else if (entity.kind == InspectionEntityKind::Button)
            level.buttons[placement.objectIndex].bounds = *bounds;

        for (std::size_t i = placement.firstInstance;
             i < placement.firstInstance + placement.instanceCount;
             ++i)
            level.instances[i].transform = world;
        entity.transform = transform;
        return movingBounds;
    }
} // namespace Eugenix
