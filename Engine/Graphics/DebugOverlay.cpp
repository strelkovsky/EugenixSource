#include "DebugOverlay.hpp"
#include "Debug/DebugConsole.hpp"
#include <algorithm>
#include <cmath>

namespace Eugenix
{
    namespace
    {
        using Point = std::array<float, 2>;
        using ClipPoint = std::array<float, 4>;
        using Color = std::array<float, 3>;

        ClipPoint Transform(const std::array<float, 16>& matrix, const ClipPoint& point)
        {
            ClipPoint result{};
            for (std::size_t row = 0; row < result.size(); ++row)
                for (std::size_t column = 0; column < point.size(); ++column)
                    result[row] += matrix[4 * column + row] * point[column];
            return result;
        }

        ClipPoint Project(const SceneCamera& camera, const std::array<float, 3>& point)
        {
            return Transform(camera.projection,
                             Transform(camera.view, {point[0], point[1], point[2], 1.0f}));
        }

        std::array<float, 6> ClipPlanes(const ClipPoint& point)
        {
            const auto [x, y, z, w] = point;
            return {w + x, w - x, w + y, w - y, z, w - z};
        }

        struct Overlay
        {
            RHI::Extent2D extent;
            std::vector<DebugOverlayVertex> vertices;

            void Quad(Point a, Point b, Point c, Point d, const Color& color)
            {
                for (const auto& point : {a, b, c, a, c, d})
                    vertices.push_back({{2.0f * point[0] / extent.width - 1.0f,
                                         2.0f * point[1] / extent.height - 1.0f},
                                        color});
            }

            void Line(Point a, Point b, const Color& color, float thickness)
            {
                const float dx = b[0] - a[0];
                const float dy = b[1] - a[1];
                const float length = std::hypot(dx, dy);
                if (length < 0.1f)
                    return;
                const float x = -dy / length * thickness * 0.5f;
                const float y = dx / length * thickness * 0.5f;
                Quad({a[0] + x, a[1] + y},
                     {a[0] - x, a[1] - y},
                     {b[0] - x, b[1] - y},
                     {b[0] + x, b[1] + y},
                     color);
            }

            Point ToPixels(const ClipPoint& p) const
            {
                return {(p[0] / p[3] + 1.0f) * extent.width * 0.5f,
                        (p[1] / p[3] + 1.0f) * extent.height * 0.5f};
            }

            void WorldLine(const ClipPoint& a, const ClipPoint& b, const Color& color, float width)
            {
                // Отсекаем рёбра объёмов до деления на W. Камера может оказаться внутри AABB.
                const auto start = ClipPlanes(a);
                const auto end = ClipPlanes(b);
                float first = 0.0f, last = 1.0f;
                for (std::size_t i = 0; i < start.size(); ++i)
                {
                    if (start[i] < 0.0f && end[i] < 0.0f)
                        return;
                    if (start[i] < 0.0f)
                        first = std::max(first, start[i] / (start[i] - end[i]));
                    else if (end[i] < 0.0f)
                        last = std::min(last, start[i] / (start[i] - end[i]));
                }
                if (first > last)
                    return;
                ClipPoint from, to;
                for (std::size_t i = 0; i < a.size(); ++i)
                {
                    from[i] = std::lerp(a[i], b[i], first);
                    to[i] = std::lerp(a[i], b[i], last);
                }
                if (from[3] > 0.0f && to[3] > 0.0f)
                    Line(ToPixels(from), ToPixels(to), color, width);
            }
        };

        void DrawBox(Overlay& overlay, const SceneCamera& camera, const DebugBox& box)
        {
            constexpr std::array<Color, 7> colors{{
                {0.12f, 0.65f, 1.0f},
                {1.0f, 0.75f, 0.12f},
                {0.85f, 0.35f, 1.0f},
                {0.22f, 1.0f, 0.46f},
                {0.82f, 0.87f, 0.93f},
                {0.18f, 0.92f, 1.0f},
                {1.0f, 0.32f, 0.12f},
            }};
            const bool highlighted =
                box.kind == DebugBoxKind::Selection || box.kind == DebugBoxKind::TraceHit;
            std::array<ClipPoint, 8> corners;
            for (std::size_t bits = 0; bits < corners.size(); ++bits)
            {
                std::array<float, 3> position;
                for (std::size_t axis = 0; axis < position.size(); ++axis)
                    position[axis] = (bits & (1u << axis)) ? box.maximum[axis] : box.minimum[axis];
                corners[bits] = Project(camera, position);
            }
            for (std::size_t bits = 0; bits < corners.size(); ++bits)
                for (const std::size_t axis : {1u, 2u, 4u})
                    if ((bits & axis) == 0)
                        overlay.WorldLine(corners[bits],
                                          corners[bits | axis],
                                          colors[static_cast<std::size_t>(box.kind)],
                                          highlighted ? 2.5f : 1.5f);
        }

        void DrawRay(Overlay& overlay, const SceneCamera& camera, const DebugUseRay& ray)
        {
            constexpr std::array<Color, 3> colors{{
                {1.0f, 0.78f, 0.15f},
                {1.0f, 0.25f, 0.20f},
                {0.15f, 1.0f, 0.35f},
            }};
            const auto& color = colors[static_cast<std::size_t>(ray.result)];
            const auto end = Project(camera, ray.end);
            overlay.WorldLine(Project(camera, ray.start), end, color, 2.5f);
            if (end[3] <= 0.0f || std::ranges::min(ClipPlanes(end)) < 0.0f)
                return;
            // Метка остаётся видна при взгляде вдоль луча.
            const auto [x, y] = overlay.ToPixels(end);
            overlay.Line({x - 8, y}, {x + 8, y}, color, 2.5f);
            overlay.Line({x, y - 8}, {x, y + 8}, color, 2.5f);
        }

    } // namespace

    std::vector<DebugOverlayVertex> BuildDebugOverlay(const IScene& scene,
                                                      const SceneCamera& camera,
                                                      const DebugConsole* console,
                                                      RHI::Extent2D extent,
                                                      const std::optional<DebugBox>& selection)
    {
        Overlay overlay{extent, {}};
        if (console && console->ShowColliders())
        {
            std::vector<DebugBox> boxes;
            scene.CollectDebugBoxes(boxes);
            for (const auto& box : boxes)
                if (box.kind != DebugBoxKind::TraceHit || console->ShowUseRay())
                    DrawBox(overlay, camera, box);
        }
        if (console && console->ShowUseRay())
            if (const auto ray = scene.GetDebugUseRay())
                DrawRay(overlay, camera, *ray);
        if (selection)
            DrawBox(overlay, camera, *selection);
        return std::move(overlay.vertices);
    }
} // namespace Eugenix
