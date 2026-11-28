#pragma once
#include "Core/ISystem.hpp"
#include "Graphics/ImageLoader.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Eugenix
{
    struct MeshVertex
    {
        std::array<float, 3> position;
        std::array<float, 3> normal;
        std::array<float, 2> uv;
        std::array<float, 4> tangent;
    };

    struct Mesh
    {
        std::vector<MeshVertex> vertices;
        std::vector<std::uint32_t> indices;
    };

    struct Material
    {
        ImageData albedo;
        ImageData normal;
        // Каналы RGBA хранят силу блика, шероховатость, металличность и AO.
        ImageData surface;
    };

    struct EnvironmentMap
    {
        RHI::Extent2D extent;
        // Линейная яркость RGB. Долгота растёт от −π до π, верхняя строка соответствует +Y.
        std::vector<std::array<float, 3>> radiance;
    };

    struct SceneAssets
    {
        std::vector<Mesh> meshes;
        std::vector<Material> materials;
        std::optional<EnvironmentMap> environment;
    };

    struct Transform
    {
        std::array<float, 3> position{};
        std::array<float, 3> scale{1.0f, 1.0f, 1.0f};
        float yaw = 0.0f;
        float pitch = 0.0f;
    };

    struct RenderInstance
    {
        std::size_t mesh = 0;
        std::size_t material = 0;
        Transform transform;
        std::array<float, 3> tint{1.0f, 1.0f, 1.0f};
        float uvScale = 1.0f;
        // Матрица узла в порядке столбцов применяется перед размещением экземпляра.
        std::optional<std::array<float, 16>> nodeMatrix;
    };

    struct SceneCamera
    {
        std::array<float, 16> view;
        std::array<float, 16> projection;
    };

    struct DirectionalLight
    {
        std::array<float, 3> direction;
        std::array<float, 16> viewProjection;
        float intensity = 1.0f;
    };

    struct PointLight
    {
        std::array<float, 3> position;
        float range;
        std::array<float, 3> color;
        float intensity;
    };

    enum class CameraMode : std::uint8_t
    {
        Free,
        Orbit
    };

    struct SceneCameraInput
    {
        CameraMode mode = CameraMode::Free;
        float mouseX = 0.0f;
        float mouseY = 0.0f;
        int moveRight = 0;
        int moveForward = 0;
        int orbitHorizontal = 0;
        int orbitVertical = 0;
    };

    struct SceneFrameInput
    {
        RHI::Extent2D extent;
        float animationSeconds;
        float deltaSeconds;
        SceneCameraInput camera;
    };

    struct SceneFrame
    {
        // Список используется сразу и остаётся действительным до следующего обновления сцены.
        std::span<const RenderInstance> instances;
        SceneCamera camera;
        DirectionalLight directionalLight;
        PointLight pointLight;
    };

    class IScene : public ISystem
    {
    public:
        // Рендерер загружает ресурсы при инициализации. Индексы ресурсов стабильны до остановки.
        [[nodiscard]] virtual const SceneAssets& GetAssets() const noexcept = 0;
        [[nodiscard]] virtual SceneFrame Update(const SceneFrameInput&) = 0;
    };
} // namespace Eugenix
