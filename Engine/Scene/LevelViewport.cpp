#include "LevelScene.hpp"
#include "Graphics/TransformMatrix.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace Eugenix
{
    namespace
    {
        using Point = std::array<float, 3>;
        using Vector = std::array<double, 3>;
        using Matrix = std::array<float, 16>;

        struct RaySegment
        {
            Point start;
            Point end;
        };

        std::optional<RaySegment> MakeViewportRay(const SceneCamera& camera,
                                                  const std::array<float, 2>& ndc)
        {
            if (!std::ranges::all_of(ndc, [](float axis) { return std::abs(axis) <= 1.0f; }))
                return std::nullopt;
            const auto& projection = camera.projection;
            const auto& view = camera.view;
            // Глубины 0 и 1 задают границы луча для перспективной матрицы камеры Vulkan.
            const float nearZ = -projection[14] / projection[10];
            const float farZ = -projection[14] / (projection[10] + 1.0f);
            if (projection[0] == 0.0f || projection[5] == 0.0f || !std::isfinite(nearZ) ||
                !std::isfinite(farZ) || farZ >= nearZ)
                return std::nullopt;
            const auto worldPoint = [&](float z)
            {
                const Point cameraPoint{-z * ndc[0] / projection[0] - view[12],
                                        -z * ndc[1] / projection[5] - view[13],
                                        z - view[14]};
                Point result{};
                // Обратное вращение камеры задаёт транспонированная матрица вида.
                for (std::size_t axis = 0; axis < result.size(); ++axis)
                    for (std::size_t row = 0; row < cameraPoint.size(); ++row)
                        result[axis] += view[axis * 4 + row] * cameraPoint[row];
                return result;
            };
            return RaySegment{worldPoint(nearZ), worldPoint(farZ)};
        }

        Point TransformPoint(const Matrix& matrix, const Point& point)
        {
            Point result{};
            for (std::size_t row = 0; row < result.size(); ++row)
                result[row] = matrix[12 + row] + matrix[row] * point[0] +
                              matrix[4 + row] * point[1] + matrix[8 + row] * point[2];
            return result;
        }

        AxisAlignedBox EmptyBounds()
        {
            constexpr auto inf = std::numeric_limits<float>::infinity();
            return {{inf, inf, inf}, {-inf, -inf, -inf}};
        }

        void ExpandBounds(AxisAlignedBox& bounds, const Point& point)
        {
            for (std::size_t axis = 0; axis < point.size(); ++axis)
            {
                bounds.minimum[axis] = std::min(bounds.minimum[axis], point[axis]);
                bounds.maximum[axis] = std::max(bounds.maximum[axis], point[axis]);
            }
        }

        AxisAlignedBox WorldBounds(const AxisAlignedBox& meshBounds, const Matrix& model)
        {
            auto bounds = EmptyBounds();
            for (unsigned mask = 0; mask < 8; ++mask)
            {
                Point corner;
                for (std::size_t axis = 0; axis < corner.size(); ++axis)
                    corner[axis] =
                        (mask & (1u << axis)) ? meshBounds.maximum[axis] : meshBounds.minimum[axis];
                ExpandBounds(bounds, TransformPoint(model, corner));
            }
            return bounds;
        }

        Vector Difference(const Point& a, const Point& b)
        {
            return {static_cast<double>(a[0]) - b[0],
                    static_cast<double>(a[1]) - b[1],
                    static_cast<double>(a[2]) - b[2]};
        }

        Vector Cross(const Vector& a, const Vector& b)
        {
            return {
                a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        }

        double Dot(const Vector& a, const Vector& b)
        {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }

        std::optional<double> TriangleEntry(
            const Point& start, const Vector& ray, const Point& a, const Point& b, const Point& c)
        {
            const auto edge1 = Difference(b, a);
            const auto edge2 = Difference(c, a);
            const auto p = Cross(ray, edge2);
            const auto determinant = Dot(edge1, p);
            if (std::abs(determinant) < 1e-10)
                return std::nullopt;
            const auto offset = Difference(start, a);
            const double u = Dot(offset, p) / determinant;
            if (u < 0.0 || u > 1.0)
                return std::nullopt;
            const auto q = Cross(offset, edge1);
            const double v = Dot(ray, q) / determinant;
            const double hit = Dot(edge2, q) / determinant;
            if (v < 0.0 || u + v > 1.0 || hit < 0.0 || hit > 1.0)
                return std::nullopt;
            return hit;
        }
    } // namespace

    void LevelScene::BuildMeshBounds()
    {
        meshBounds_.clear();
        meshBounds_.reserve(level_.assets.meshes.size());
        for (const auto& mesh : level_.assets.meshes)
        {
            auto bounds = EmptyBounds();
            for (const auto& vertex : mesh.vertices)
                ExpandBounds(bounds, vertex.position);
            meshBounds_.push_back(bounds);
        }
    }

    AxisAlignedBox LevelScene::GetInstanceBounds(const RenderInstance& instance) const
    {
        if (instance.deformedVertices.empty())
            return meshBounds_[instance.mesh];
        auto bounds = EmptyBounds();
        for (const auto& vertex : instance.deformedVertices)
            ExpandBounds(bounds, vertex.position);
        return bounds;
    }

    const AxisAlignedBox* LevelScene::InteractionBounds(std::size_t entity) const
    {
        const auto index = level_.placements[entity].objectIndex;
        switch (level_.entities[entity].kind)
        {
        case InspectionEntityKind::Trigger:
            return &level_.triggers[index].bounds;
        case InspectionEntityKind::Button:
            return &level_.buttons[index].bounds;
        default:
            return nullptr;
        }
    }

    bool LevelScene::IsInInspector(const InspectionEntity& entity) const
    {
        if (!entityDraft_)
            return true;
        // Черновик может содержать другое имя до сохранения и перезагрузки сцены.
        return std::ranges::any_of(
            entityDraft_->scene->level_.entities,
            [&](const auto& candidate)
            { return candidate.name == entity.name && candidate.kind == entity.kind; });
    }

    std::optional<std::string> LevelScene::PickEntity(const SceneCamera& camera,
                                                      std::array<float, 2> ndc) const
    {
        const auto segment = MakeViewportRay(camera, ndc);
        if (!segment)
            return std::nullopt;
        const auto direction = Difference(segment->end, segment->start);
        double closest = std::numeric_limits<double>::infinity();
        std::optional<std::size_t> closestInstance;
        // Проверяем также геометрию без сущности, чтобы стены перекрывали объекты за ними.
        for (std::size_t i = 0; i < level_.instances.size(); ++i)
        {
            const auto& instance = level_.instances[i];
            const auto model = MakeModelMatrix(instance);
            const auto bounds = WorldBounds(GetInstanceBounds(instance), model);
            const auto broadHit = SegmentEntry(bounds, segment->start, segment->end);
            if (!broadHit || *broadHit > closest)
                continue;
            const auto& mesh = level_.assets.meshes[instance.mesh];
            const std::span<const MeshVertex> vertices =
                instance.deformedVertices.empty() ? std::span<const MeshVertex>{mesh.vertices}
                                                  : instance.deformedVertices;
            for (std::size_t j = 0; j < mesh.indices.size(); j += 3)
            {
                const auto a = TransformPoint(model, vertices[mesh.indices[j]].position);
                const auto b = TransformPoint(model, vertices[mesh.indices[j + 1]].position);
                const auto c = TransformPoint(model, vertices[mesh.indices[j + 2]].position);
                const auto hit = TriangleEntry(segment->start, direction, a, b, c);
                if (hit && *hit < closest)
                {
                    closest = *hit;
                    closestInstance = i;
                }
            }
        }
        const InspectionEntity* selected = nullptr;
        for (std::size_t i = 0; i < level_.placements.size(); ++i)
        {
            const auto& placement = level_.placements[i];
            if (placement.instanceCount != 0)
            {
                if (closestInstance && *closestInstance >= placement.firstInstance &&
                    *closestInstance - placement.firstInstance < placement.instanceCount)
                    selected = &level_.entities[i];
            }
            else if (const auto* bounds = InteractionBounds(i))
            {
                const auto hit = SegmentEntry(*bounds, segment->start, segment->end);
                if (hit && *hit > 0.0 && *hit < closest)
                {
                    closest = *hit;
                    closestInstance.reset();
                    selected = &level_.entities[i];
                }
            }
        }
        return selected && IsInInspector(*selected) ? std::optional{selected->name} : std::nullopt;
    }

    std::optional<DebugBox> LevelScene::GetSelectionBounds(std::string_view name) const
    {
        const auto entity = std::ranges::find(level_.entities, name, &InspectionEntity::name);
        if (entity == level_.entities.end() || !IsInInspector(*entity))
            return std::nullopt;
        const auto index = static_cast<std::size_t>(entity - level_.entities.begin());
        const auto& placement = level_.placements[index];
        if (placement.instanceCount == 0)
        {
            const auto* bounds = InteractionBounds(index);
            return bounds ? std::optional{DebugBox{
                                bounds->minimum, bounds->maximum, DebugBoxKind::Selection}}
                          : std::nullopt;
        }
        auto bounds = EmptyBounds();
        for (std::size_t i = placement.firstInstance;
             i < placement.firstInstance + placement.instanceCount;
             ++i)
        {
            const auto& instance = level_.instances[i];
            const auto part = WorldBounds(GetInstanceBounds(instance), MakeModelMatrix(instance));
            ExpandBounds(bounds, part.minimum);
            ExpandBounds(bounds, part.maximum);
        }
        return DebugBox{bounds.minimum, bounds.maximum, DebugBoxKind::Selection};
    }
} // namespace Eugenix
