#include "DemoScene.hpp"
#include "Graphics/CubeGeometry.hpp"
#include "Graphics/GltfLoader.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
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

        constexpr std::array<float, 3> DemoLightDirection{-0.52f, 1.10f, 0.22f};

        const std::array<float, 16> DemoLightViewProjection = []
        {
            const auto& [x, y, z] = DemoLightDirection;
            const float length = std::sqrt(x * x + y * y + z * z);
            const float horizontal = std::sqrt(x * x + z * z);
            const std::array<float, 3> back{x / length, y / length, z / length};
            const std::array<float, 3> right{z / horizontal, 0.0f, -x / horizontal};
            const std::array<float, 3> up{
                back[1] * right[2], back[2] * right[0] - back[0] * right[2], -back[1] * right[0]};

            // Объём направленной тени охватывает пол и весь путь вращающегося куба.
            constexpr float halfWidth = 5.6f;
            constexpr float halfHeight = 5.1f;
            constexpr float distance = 10.0f;
            constexpr float nearPlane = 4.0f;
            constexpr float farPlane = 16.0f;
            constexpr float depthScale = 1.0f / (nearPlane - farPlane);
            return std::array<float, 16>{
                right[0] / halfWidth,
                -up[0] / halfHeight,
                back[0] * depthScale,
                0,
                right[1] / halfWidth,
                -up[1] / halfHeight,
                back[1] * depthScale,
                0,
                right[2] / halfWidth,
                -up[2] / halfHeight,
                back[2] * depthScale,
                0,
                0,
                0,
                (nearPlane - distance) * depthScale,
                1,
            };
        }();

        struct CameraBasis
        {
            std::array<float, 3> right;
            std::array<float, 3> up;
            std::array<float, 3> back;
        };

        CameraBasis MakeCameraBasis(float yaw, float pitch)
        {
            const float cy = std::cos(yaw);
            const float sy = std::sin(yaw);
            const float cp = std::cos(pitch);
            const float sp = std::sin(pitch);
            return {{cy, 0.0f, -sy}, {-sy * sp, cp, -cy * sp}, {sy * cp, sp, cy * cp}};
        }

        float CameraAspect(RHI::Extent2D extent)
        {
            return static_cast<float>(extent.width) / static_cast<float>(extent.height);
        }

        float OrbitDistance(RHI::Extent2D extent)
        {
            return 8.5f * std::max(1.0f, 1.55f / CameraAspect(extent));
        }

        std::array<float, 3> OrbitPosition(RHI::Extent2D extent, const CameraBasis& basis)
        {
            constexpr float targetHeight = 0.25f;
            const float distance = OrbitDistance(extent);
            return {distance * basis.back[0],
                    targetHeight + distance * basis.back[1],
                    distance * basis.back[2]};
        }

        SceneCamera MakeDemoCamera(RHI::Extent2D extent,
                                   const std::array<float, 3>& position,
                                   const CameraBasis& basis)
        {
            const float aspect = CameraAspect(extent);
            const float focal = 1.0f / std::tan(0.5f);
            constexpr float nearPlane = 0.1f;
            const float farPlane = std::max(100.0f, OrbitDistance(extent) + 10.0f);
            const float depth = farPlane / (nearPlane - farPlane);
            const auto translation = [&position](const std::array<float, 3>& axis)
            { return -(position[0] * axis[0] + position[1] * axis[1] + position[2] * axis[2]); };
            const auto& [right, up, back] = basis;
            return {
                {right[0],
                 up[0],
                 back[0],
                 0,
                 right[1],
                 up[1],
                 back[1],
                 0,
                 right[2],
                 up[2],
                 back[2],
                 0,
                 translation(right),
                 translation(up),
                 translation(back),
                 1},
                // Переворачиваем Y для положительной высоты viewport Vulkan.
                {focal / aspect,
                 0,
                 0,
                 0,
                 0,
                 -focal,
                 0,
                 0,
                 0,
                 0,
                 depth,
                 -1,
                 0,
                 0,
                 nearPlane * depth,
                 0},
            };
        }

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

        std::filesystem::path AssetsDirectory()
        {
            const char* basePath = SDL_GetBasePath();
            if (!basePath)
                throw std::runtime_error(std::string("Cannot locate demo assets: ") +
                                         SDL_GetError());
            return std::filesystem::path(
                       std::u8string(basePath, basePath + std::strlen(basePath))) /
                   "Assets";
        }

        Material LoadTiles(DemoMaterialPaths paths)
        {
            if (paths.albedo.empty())
            {
                const auto assets = AssetsDirectory();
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

            auto albedo = LoadImage(paths.albedo);
            auto normal = paths.normal.empty() ? ImageData{{1, 1}, {128, 128, 255, 255}}
                                               : LoadImage(paths.normal);
            const auto specular = paths.specular.empty() ? ImageData{{1, 1}, {255, 255, 255, 255}}
                                                         : LoadImage(paths.specular);
            // Средняя шероховатость по умолчанию для пользовательской плитки.
            const auto roughness = paths.roughness.empty() ? ImageData{{1, 1}, {107, 107, 107, 255}}
                                                           : LoadImage(paths.roughness);
            const auto metallic = paths.metallic.empty() ? ImageData{{1, 1}, {0, 0, 0, 255}}
                                                         : LoadImage(paths.metallic);
            const auto ao =
                paths.ao.empty() ? ImageData{{1, 1}, {255, 255, 255, 255}} : LoadImage(paths.ao);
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

        EnvironmentMap MakeStudioEnvironment()
        {
            EnvironmentMap environment{.extent = {256, 128}};
            environment.radiance.reserve(environment.extent.width * environment.extent.height);
            const auto panel = [](float u,
                                  float v,
                                  float centerU,
                                  float centerV,
                                  float halfWidth,
                                  float halfHeight)
            {
                const float du = std::abs(std::remainder(u - centerU, 1.0f));
                const float edge = std::max(du / halfWidth, std::abs(v - centerV) / halfHeight);
                return std::clamp((1.0f - edge) * 7.0f, 0.0f, 1.0f);
            };
            for (std::uint32_t y = 0; y < environment.extent.height; ++y)
            {
                const float v = (y + 0.5f) / environment.extent.height;
                const float sky = std::max(std::cos(v * std::numbers::pi_v<float>), 0.0f);
                for (std::uint32_t x = 0; x < environment.extent.width; ++x)
                {
                    const float u = (x + 0.5f) / environment.extent.width;
                    // Длинная потолочная панель, тёплая боковая панель и холодный контровой свет.
                    const float main = panel(u, v, 0.73f, 0.25f, 0.11f, 0.049f);
                    const float warm = panel(u, v, 0.94f, 0.37f, 0.038f, 0.12f);
                    const float cool = panel(u, v, 0.41f, 0.31f, 0.049f, 0.095f);
                    environment.radiance.push_back(
                        {0.065f + 0.085f * sky + 2.8f * main + 1.25f * warm + 0.28f * cool,
                         0.070f + 0.105f * sky + 2.7f * main + 0.70f * warm + 0.60f * cool,
                         0.085f + 0.140f * sky + 2.5f * main + 0.33f * warm + 1.25f * cool});
                }
            }
            return environment;
        }
    } // namespace

    DemoScene::DemoScene(DemoMaterialPaths paths, std::filesystem::path modelPath)
        : paths_(std::move(paths)), modelPath_(std::move(modelPath))
    {
    }

    bool DemoScene::Initialize(SystemRegistry&)
    {
        assets_.environment = MakeStudioEnvironment();
        assets_.meshes.push_back(
            {{CubeVertices.begin(), CubeVertices.end()}, {CubeIndices.begin(), CubeIndices.end()}});
        assets_.meshes.push_back(MakeOctahedron());
        assets_.materials.push_back(LoadTiles(paths_));
        assets_.materials.push_back({{{1, 1}, {61, 232, 212, 255}},
                                     {{1, 1}, {128, 128, 255, 255}},
                                     {{1, 1}, {255, 125, 56, 255}}});

        instances_ = {
            {.transform = {{0.0f, -1.40f, 0.0f}, {4.1f, 0.12f, 2.9f}},
             .tint = {0.34f, 0.43f, 0.55f},
             .uvScale = 3.0f},
            {.transform = {{0.0f, -0.98f, 0.0f}, {1.30f, 0.30f, 1.15f}},
             .tint = {0.63f, 0.72f, 0.82f}},
            {.transform = {DemoCubePosition, {0.84f, 0.84f, 0.84f}}},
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

        auto model =
            LoadGltf(modelPath_.empty() ? AssetsDirectory() / "demo_beacon.glb" : modelPath_);
        const auto meshBase = assets_.meshes.size();
        const auto materialBase = assets_.materials.size();
        for (auto& mesh : model.assets.meshes)
            assets_.meshes.push_back(std::move(mesh));
        for (auto& material : model.assets.materials)
            assets_.materials.push_back(std::move(material));
        for (auto& instance : model.instances)
        {
            instance.mesh += meshBase;
            instance.material += materialBase;
            instance.transform.position = {2.02f, -1.28f, 1.94f};
            instance.transform.yaw = 0.22f;
            instances_.push_back(std::move(instance));
        }
        orbitYaw_ = freeYaw_ = 0.16f;
        orbitPitch_ = freePitch_ = 0.38f;
        freePosition_.reset();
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

    SceneCamera DemoScene::UpdateCamera(const SceneFrameInput& input)
    {
        const auto& controls = input.camera;
        constexpr float fullTurn = 2.0f * std::numbers::pi_v<float>;
        if (controls.mode == CameraMode::Orbit)
        {
            constexpr float orbitSpeed = 1.1f;
            constexpr float pitchLimit = 1.35f;
            orbitYaw_ = std::remainder(
                orbitYaw_ + controls.orbitHorizontal * orbitSpeed * input.deltaSeconds, fullTurn);
            orbitPitch_ =
                std::clamp(orbitPitch_ + controls.orbitVertical * orbitSpeed * input.deltaSeconds,
                           -pitchLimit,
                           pitchLimit);
            const auto basis = MakeCameraBasis(orbitYaw_, orbitPitch_);
            return MakeDemoCamera(input.extent, OrbitPosition(input.extent, basis), basis);
        }

        // Свободная камера начинает с того же ракурса, что и прежняя орбитальная.
        if (!freePosition_)
            freePosition_ = OrbitPosition(input.extent, MakeCameraBasis(freeYaw_, freePitch_));

        constexpr float mouseSensitivity = 0.0025f;
        constexpr float pitchLimit = 1.55334f;
        freeYaw_ = std::remainder(freeYaw_ - controls.mouseX * mouseSensitivity, fullTurn);
        freePitch_ =
            std::clamp(freePitch_ + controls.mouseY * mouseSensitivity, -pitchLimit, pitchLimit);
        const auto basis = MakeCameraBasis(freeYaw_, freePitch_);

        const float forward = static_cast<float>(controls.moveForward);
        const float right = static_cast<float>(controls.moveRight);
        constexpr float moveSpeed = 3.0f;
        // Делим на длину ввода, чтобы два нажатия не ускоряли движение по диагонали.
        const float step =
            moveSpeed * input.deltaSeconds / std::max(1.0f, std::hypot(forward, right));
        for (std::size_t axis = 0; axis < freePosition_->size(); ++axis)
            (*freePosition_)[axis] +=
                (basis.right[axis] * right - basis.back[axis] * forward) * step;

        return MakeDemoCamera(input.extent, *freePosition_, basis);
    }

    SceneFrame DemoScene::Update(const SceneFrameInput& input)
    {
        // Центральный куб вращается. Свет и камера обновляются тем же кадром сцены.
        auto& cube = instances_[DemoCubeIndex].transform;
        cube.yaw = 0.5f + input.animationSeconds * 1.1f;
        cube.pitch = 0.4f + input.animationSeconds * 0.7f;
        return {instances_,
                UpdateCamera(input),
                {DemoLightDirection, DemoLightViewProjection, 2.6f},
                MakeDemoPointLight(input.animationSeconds)};
    }
} // namespace Eugenix
