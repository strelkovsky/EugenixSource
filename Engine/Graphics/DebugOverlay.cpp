#include "DebugOverlay.hpp"
#include "Core/Log.hpp"
#include "Debug/DebugConsole.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace Eugenix
{
    namespace
    {
        using Point = std::array<float, 2>;
        using ClipPoint = std::array<float, 4>;
        using Color = std::array<float, 3>;
        using Glyphs = std::array<std::array<std::uint8_t, 8>, 95>;

        Glyphs ReadDebugFont()
        {
            Glyphs glyphs{};
            constexpr int glyphSize = SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
            static_assert(glyphSize == 8);
            const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
                SDL_CreateSurface(
                    static_cast<int>(glyphs.size()) * glyphSize, glyphSize, SDL_PIXELFORMAT_RGBA32),
                SDL_DestroySurface);
            if (!surface)
                throw std::runtime_error(SDL_GetError());
            const std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
                SDL_CreateSoftwareRenderer(surface.get()), SDL_DestroyRenderer);
            std::string characters;
            for (char c = ' '; c <= '~'; ++c)
                characters.push_back(c);
            // Считываем маски встроенного шрифта SDL один раз для отрисовки через RHI.
            if (!renderer || !SDL_SetRenderDrawColor(renderer.get(), 0, 0, 0, 255) ||
                !SDL_RenderClear(renderer.get()) ||
                !SDL_SetRenderDrawColor(renderer.get(), 255, 255, 255, 255) ||
                !SDL_RenderDebugText(renderer.get(), 0, 0, characters.c_str()) ||
                !SDL_RenderPresent(renderer.get()) || !SDL_LockSurface(surface.get()))
                throw std::runtime_error(SDL_GetError());
            const auto* pixels = static_cast<const std::uint8_t*>(surface->pixels);
            for (std::size_t glyph = 0; glyph < glyphs.size(); ++glyph)
                for (int y = 0; y < glyphSize; ++y)
                    for (int x = 0; x < glyphSize; ++x)
                        if (pixels[y * surface->pitch + 4 * (glyph * glyphSize + x)] != 0)
                            glyphs[glyph][y] |= static_cast<std::uint8_t>(1u << x);
            SDL_UnlockSurface(surface.get());
            return glyphs;
        }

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

            void Rect(float left, float top, float right, float bottom, const Color& color)
            {
                Quad({left, top}, {right, top}, {right, bottom}, {left, bottom}, color);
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

            void Text(std::string_view text, float x, float y, float scale, const Color& color)
            {
                static const auto glyphs = ReadDebugFont();
                for (const unsigned char c : text)
                {
                    const auto& glyph = glyphs[(c >= ' ' && c <= '~' ? c : '?') - ' '];
                    for (std::size_t row = 0; row < glyph.size(); ++row)
                        for (int column = 0; column < 8; ++column)
                            if (glyph[row] & (1u << column))
                                Rect(x + column * scale,
                                     y + row * scale,
                                     x + (column + 1) * scale,
                                     y + (row + 1) * scale,
                                     color);
                    x += 8.0f * scale;
                }
            }
        };

        void DrawBox(Overlay& overlay, const SceneCamera& camera, const DebugBox& box)
        {
            constexpr std::array<Color, 5> colors{{
                {0.12f, 0.65f, 1.0f},
                {1.0f, 0.75f, 0.12f},
                {0.85f, 0.35f, 1.0f},
                {0.22f, 1.0f, 0.46f},
                {0.82f, 0.87f, 0.93f},
            }};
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
                                          1.5f);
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

        void DrawConsole(Overlay& overlay, const DebugConsole& console)
        {
            const auto [width, height] = overlay.extent;
            if (width < 88 || height < 64)
                return;
            const float scale = width >= 640 && height >= 360 ? 2.0f : 1.0f;
            const float rowHeight = 10.0f * scale;
            const float right = std::min(1100.0f, width - 12.0f);
            const auto columns = static_cast<std::size_t>((right - 36.0f) / (8.0f * scale));
            const auto log = GetRecentLog();
            const auto rows =
                std::min({log.size(),
                          std::size_t{8},
                          static_cast<std::size_t>((height - 36.0f) / rowHeight) - 1});
            const float bottom = 36.0f + (rows + 1) * rowHeight;
            overlay.Rect(12, 12, right, bottom, {0.020f, 0.027f, 0.038f});
            overlay.Rect(12, 12, right, 14, {0.18f, 0.58f, 0.85f});
            float y = 23.0f;
            for (std::size_t i = log.size() - rows; i < log.size(); ++i)
            {
                const auto& entry = log[i];
                const Color color = entry.level == LogLevel::Error     ? Color{1.0f, 0.40f, 0.34f}
                                    : entry.level == LogLevel::Warning ? Color{1.0f, 0.75f, 0.28f}
                                                                       : Color{0.78f, 0.86f, 0.93f};
                overlay.Text(std::string_view(entry.text).substr(0, columns), 24, y, scale, color);
                y += rowHeight;
            }
            const auto line = console.GetLine();
            const auto visible = line.substr(line.size() - std::min(line.size(), columns - 3));
            overlay.Text("> " + std::string(visible) + "_", 24, y, scale, {0.27f, 0.90f, 0.66f});
        }
    } // namespace

    std::vector<DebugOverlayVertex> BuildDebugOverlay(const IScene& scene,
                                                      const SceneCamera& camera,
                                                      const DebugConsole& console,
                                                      RHI::Extent2D extent)
    {
        Overlay overlay{extent, {}};
        if (console.ShowColliders())
        {
            std::vector<DebugBox> boxes;
            scene.CollectDebugBoxes(boxes);
            for (const auto& box : boxes)
                DrawBox(overlay, camera, box);
        }
        if (console.ShowUseRay())
            if (const auto ray = scene.GetDebugUseRay())
                DrawRay(overlay, camera, *ray);
        if (console.IsOpen())
            DrawConsole(overlay, console);
        return std::move(overlay.vertices);
    }
} // namespace Eugenix
