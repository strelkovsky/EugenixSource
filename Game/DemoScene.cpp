#include "DemoScene.hpp"
#include "Core/SystemRegistry.hpp"
#include "FileSystem/IFileSystem.hpp"
#include "Graphics/CubeGeometry.hpp"
#include "Graphics/GltfLoader.hpp"
#include "Platform/SDLPlatform.hpp"
#include "Scene/SceneLighting.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>

namespace Eugenix
{
    namespace
    {
        constexpr std::array<float, 3> DemoCubePosition{0.0f, 0.96f, 0.0f};
        constexpr std::size_t DemoCubeIndex = 2;

        // Объём направленной тени охватывает пол и весь путь вращающегося куба.
        const auto DemoDirectionalLight =
            MakeDirectionalLight({-0.52f, 1.10f, 0.22f}, 2.6f, {}, {5.6f, 5.1f, 6.0f});

        PointLight MakeDemoPointLight(float seconds)
        {
            constexpr float orbitPeriod = 7.0f;
            constexpr float angularSpeed = 2.0f * std::numbers::pi_v<float> / orbitPeriod;
            constexpr float startX = 1.60f;
            constexpr float startZ = 2.05f;
            const float angle = seconds * angularSpeed;
            const float cosine = std::cos(angle);
            const float sine = std::sin(angle);
            return {{DemoCubePosition[0] + startX * cosine - startZ * sine,
                     DemoCubePosition[1] + 1.10f + 0.22f * sine,
                     DemoCubePosition[2] + startX * sine + startZ * cosine},
                    5.40f,
                    {1.0f, 0.55f, 0.25f},
                    11.0f};
        }

        ImageData PackReflectionMaps(const ImageData& specular,
                                     const ImageData& roughness,
                                     const ImageData& metallic,
                                     const ImageData& ao)
        {
            // Размер самой крупной карты определяет общую цепочку mip-уровней.
            const auto* largest = std::max({&specular, &roughness, &metallic, &ao},
                                           [](const ImageData* a, const ImageData* b)
                                           { return a->pixels.size() < b->pixels.size(); });
            ImageData packed;
            packed.extent = largest->extent;
            packed.pixels.resize(largest->pixels.size());
            for (std::uint32_t y = 0; y < packed.extent.height; ++y)
            {
                for (std::uint32_t x = 0; x < packed.extent.width; ++x)
                {
                    const auto i = (static_cast<std::size_t>(y) * packed.extent.width + x) * 4;
                    packed.pixels[i] = SampleImageChannel(specular, packed.extent, x, y, 0);
                    packed.pixels[i + 1] = SampleImageChannel(roughness, packed.extent, x, y, 0);
                    packed.pixels[i + 2] = SampleImageChannel(metallic, packed.extent, x, y, 0);
                    packed.pixels[i + 3] = SampleImageChannel(ao, packed.extent, x, y, 0);
                }
            }
            return packed;
        }

        Material LoadTiles(DemoMaterialPaths paths,
                           const std::filesystem::path& assets,
                           const IFileSystem* files)
        {
            if (paths.albedo.empty())
            {
                paths.albedo = assets / "checker.png";
                if (paths.normal.empty())
                    paths.normal = assets / "checker_normal.png";
                if (paths.specular.empty())
                    paths.specular = assets / "checker_specular.png";
                if (paths.roughness.empty())
                    paths.roughness = assets / "checker_roughness.png";
                if (paths.metallic.empty())
                    paths.metallic = assets / "checker_metallic.png";
                if (paths.ao.empty())
                    paths.ao = assets / "checker_ao.png";
            }

            auto albedo = LoadImage(paths.albedo, files);
            auto normal = paths.normal.empty() ? ImageData{{1, 1}, {128, 128, 255, 255}}
                                               : LoadImage(paths.normal, files);
            const auto specular = paths.specular.empty() ? ImageData{{1, 1}, {255, 255, 255, 255}}
                                                         : LoadImage(paths.specular, files);
            // Средняя шероховатость по умолчанию для пользовательской плитки.
            const auto roughness = paths.roughness.empty() ? ImageData{{1, 1}, {107, 107, 107, 255}}
                                                           : LoadImage(paths.roughness, files);
            const auto metallic = paths.metallic.empty() ? ImageData{{1, 1}, {0, 0, 0, 255}}
                                                         : LoadImage(paths.metallic, files);
            const auto ao = paths.ao.empty() ? ImageData{{1, 1}, {255, 255, 255, 255}}
                                             : LoadImage(paths.ao, files);
            return {std::move(albedo),
                    std::move(normal),
                    PackReflectionMaps(specular, roughness, metallic, ao)};
        }

        Mesh MakeOctahedron()
        {
            constexpr std::array<float, 3> top{0.0f, 1.0f, 0.0f};
            constexpr std::array<float, 3> bottom{0.0f, -1.0f, 0.0f};
            constexpr std::array<std::array<float, 3>, 4> equator{{
                {1.0f, 0.0f, 0.0f},
                {0.0f, 0.0f, -1.0f},
                {-1.0f, 0.0f, 0.0f},
                {0.0f, 0.0f, 1.0f},
            }};
            Mesh mesh;
            mesh.vertices.reserve(24);
            mesh.indices.reserve(24);
            const auto addFace = [&](const auto& tip, const auto& left, const auto& right)
            {
                // Все грани равносторонние. Тангент идёт вдоль основания, V — от вершины к нему.
                constexpr float normalScale = 0.577350269f;
                constexpr float tangentScale = 0.707106781f;
                const std::array<float, 3> normal{(left[0] + right[0]) * normalScale,
                                                  tip[1] * normalScale,
                                                  (left[2] + right[2]) * normalScale};
                const std::array<float, 4> tangent{(right[0] - left[0]) * tangentScale,
                                                   0.0f,
                                                   (right[2] - left[2]) * tangentScale,
                                                   -1.0f};
                auto index = static_cast<std::uint32_t>(mesh.vertices.size());
                mesh.vertices.push_back({tip, normal, {0.5f, 0.0f}, tangent});
                mesh.vertices.push_back({left, normal, {0.0f, 1.0f}, tangent});
                mesh.vertices.push_back({right, normal, {1.0f, 1.0f}, tangent});
                mesh.indices.insert(mesh.indices.end(), {index, index + 1, index + 2});
            };
            for (std::size_t i = 0; i < equator.size(); ++i)
            {
                const auto& a = equator[i];
                const auto& b = equator[(i + 1) % equator.size()];
                addFace(top, a, b);
                addFace(bottom, b, a);
            }
            return mesh;
        }

        Mesh MakeMaterialSphere()
        {
            constexpr std::uint32_t sides = 40;
            constexpr std::uint32_t rings = 20;
            constexpr float pi = std::numbers::pi_v<float>;
            Mesh mesh;
            mesh.vertices.reserve((rings + 1) * (sides + 1));
            mesh.indices.reserve(6 * (rings - 1) * sides);
            for (std::uint32_t ring = 0; ring <= rings; ++ring)
            {
                const float v = static_cast<float>(ring) / rings;
                const float latitude = pi * v;
                const float radius = ring == 0 || ring == rings ? 0.0f : std::sin(latitude);
                for (std::uint32_t side = 0; side <= sides; ++side)
                {
                    const float u = static_cast<float>(side) / sides;
                    const float longitude = 2.0f * pi * (side == sides ? 0.0f : u);
                    const float x = std::cos(longitude);
                    const float z = std::sin(longitude);
                    const std::array<float, 3> normal{radius * x, std::cos(latitude), radius * z};
                    mesh.vertices.push_back({normal, normal, {u, v}, {-z, 0.0f, x, 1.0f}});
                }
            }
            // На полюсах оставляем по одному треугольнику на сектор, чтобы не создавать нулевые
            // площади.
            for (std::uint32_t ring = 0; ring < rings; ++ring)
            {
                for (std::uint32_t side = 0; side < sides; ++side)
                {
                    const auto top = ring * (sides + 1) + side;
                    const auto bottom = top + sides + 1;
                    if (ring != 0)
                        mesh.indices.insert(mesh.indices.end(), {top, top + 1, bottom});
                    if (ring + 1 != rings)
                        mesh.indices.insert(mesh.indices.end(), {top + 1, bottom + 1, bottom});
                }
            }
            return mesh;
        }
    } // namespace

    DemoScene::DemoScene(DemoMaterialPaths paths,
                         std::filesystem::path modelPath,
                         std::filesystem::path environmentPath)
        : paths_(std::move(paths)), modelPath_(std::move(modelPath)),
          environmentPath_(std::move(environmentPath))
    {
    }

    bool DemoScene::Initialize(SystemRegistry& systems)
    {
        const auto* files = systems.TryGet<IFileSystem>();
        const auto directory = files ? std::filesystem::path("assets:/")
                                     : SDLPlatform::GetApplicationDataDirectory() / "Assets";
        assets_.environment = LoadHdrPanorama(
            environmentPath_.empty() ? directory / "studio.hdr" : environmentPath_, files);
        assets_.meshes.push_back(
            {{CubeVertices.begin(), CubeVertices.end()}, {CubeIndices.begin(), CubeIndices.end()}});
        assets_.meshes.push_back(MakeOctahedron());
        assets_.materials.push_back(LoadTiles(paths_, directory, files));
        assets_.materials.push_back({{{1, 1}, {61, 232, 212, 255}},
                                     {{1, 1}, {128, 128, 255, 255}},
                                     {{1, 1}, {255, 125, 56, 255}}});

        std::size_t floorMaterial = 0;
        const bool defaultFloor =
            paths_.albedo.empty() && paths_.specular.empty() && paths_.roughness.empty();
        if (defaultFloor)
        {
            auto glazedTiles = assets_.materials.front();
            auto& properties = glazedTiles.surface.pixels;
            for (std::size_t i = 0; i < properties.size(); i += 4)
            {
                // Глазурь сглаживает только плитки. Маска бликов оставляет швы матовыми.
                const float glaze = properties[i] / 255.0f;
                properties[i + 1] = static_cast<std::uint8_t>(
                    std::lround(std::lerp(static_cast<float>(properties[i + 1]), 32.0f, glaze)));
            }
            floorMaterial = assets_.materials.size();
            assets_.materials.push_back(std::move(glazedTiles));
        }

        instances_ = {
            {.material = floorMaterial,
             .transform = {{0.0f, -1.40f, 0.43f}, {4.1f, 0.12f, 3.33f}},
             .tint = {0.34f, 0.43f, 0.55f},
             // Крупная плитка демосцены даёт больше места для читаемых отражений.
             .uvScale = defaultFloor ? 1.65f : 3.0f},
            {.transform = {{0.0f, -0.98f, 0.0f}, {1.30f, 0.30f, 1.15f}},
             .tint = {0.63f, 0.72f, 0.82f}},
            {.transform = {DemoCubePosition, {0.84f, 0.84f, 0.84f}, 0.5f, 0.4f}},
            {.transform = {{-2.48f, -0.57f, -0.40f}, {0.63f, 0.71f, 0.63f}, 0.22f},
             .tint = {0.70f, 0.88f, 1.0f}},
            {.transform = {{2.42f, -0.87f, 0.42f}, {0.75f, 0.41f, 0.75f}, -0.16f},
             .tint = {0.71f, 0.60f, 0.53f}},
            {.transform = {{2.42f, -0.12f, 0.42f}, {0.49f, 0.34f, 0.49f}, -0.16f},
             .tint = {1.0f, 0.83f, 0.71f}},
            {.mesh = 1,
             .material = 1,
             .transform = {{-2.05f, -0.54f, 1.46f}, {0.72f, 0.74f, 0.72f}, -0.58f}},
        };
        const auto sphereMesh = assets_.meshes.size();
        assets_.meshes.push_back(MakeMaterialSphere());
        // Общий цвет и форма помогают сравнить шероховатость и металличность по отдельности.
        constexpr std::array<std::array<std::uint8_t, 2>, 3> samples{
            {{64, 255}, {150, 255}, {150, 0}}};
        for (std::size_t i = 0; i < samples.size(); ++i)
        {
            const auto [roughness, metallic] = samples[i];
            const auto material = assets_.materials.size();
            assets_.materials.push_back({{{1, 1}, {220, 153, 86, 255}},
                                         {{1, 1}, {128, 128, 255, 255}},
                                         {{1, 1}, {255, roughness, metallic, 255}}});
            instances_.push_back(
                {.mesh = sphereMesh,
                 .material = material,
                 .transform = {{-1.0f + static_cast<float>(i) * 0.94f, -0.96f, 2.08f},
                               {0.32f, 0.32f, 0.32f}}});
        }

        auto model = AppendGltf(
            assets_, modelPath_.empty() ? directory / "demo_beacon.glb" : modelPath_, files);
        for (auto& instance : model)
        {
            instance.transform.position = {2.02f, -1.28f, 1.94f};
            instance.transform.yaw = 0.22f;
            instances_.push_back(std::move(instance));
        }
        camera_.Reset({.yaw = 0.16f, .pitch = 0.38f});
        animationSeconds_ = 0.0;
        return true;
    }

    void DemoScene::Shutdown() noexcept
    {
        instances_.clear();
        assets_ = {};
    }

    const SceneAssets& DemoScene::GetAssets() const noexcept
    {
        return assets_;
    }

    void DemoScene::Tick(const SceneTickInput& input)
    {
        camera_.Tick(input.camera, input.deltaSeconds);
        if (input.pauseAnimation)
            return;

        animationSeconds_ += input.deltaSeconds;
        const auto animationSeconds = static_cast<float>(animationSeconds_);
        auto& cube = instances_[DemoCubeIndex].transform;
        cube.yaw = 0.5f + animationSeconds * 1.1f;
        cube.pitch = 0.4f + animationSeconds * 0.7f;
    }

    SceneFrame DemoScene::GetFrame(RHI::Extent2D extent) const
    {
        return {instances_,
                camera_.GetCamera(extent),
                DemoDirectionalLight,
                MakeDemoPointLight(static_cast<float>(animationSeconds_))};
    }
} // namespace Eugenix
