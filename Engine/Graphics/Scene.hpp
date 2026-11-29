#pragma once
#include "Core/ISystem.hpp"
#include "Input/SceneCameraInput.hpp"
#include "Resources/ImageData.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Eugenix
{
    class IRenderer;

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
        // Вершины текущей скелетной позы действительны до следующего обновления сцены.
        std::span<const MeshVertex> deformedVertices;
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

    struct SceneTickInput
    {
        float deltaSeconds = 0.0f;
        SceneCameraInput camera{};
        bool pauseAnimation = false;
    };

    struct SceneFrame
    {
        // Список используется сразу и остаётся действительным до следующего обновления сцены.
        std::span<const RenderInstance> instances;
        SceneCamera camera;
        DirectionalLight directionalLight;
        PointLight pointLight;
    };

    enum class DebugBoxKind
    {
        Solid,
        Door,
        Trigger,
        Button,
        Player,
        Selection,
        TraceHit
    };

    struct DebugBox
    {
        std::array<float, 3> minimum;
        std::array<float, 3> maximum;
        DebugBoxKind kind;
    };

    enum class DebugRayResult
    {
        Miss,
        Blocked,
        Button
    };

    struct DebugUseRay
    {
        std::array<float, 3> start;
        std::array<float, 3> end;
        DebugRayResult result;
    };

    class IScene : public ISystem
    {
    public:
        // Индексы ресурсов стабильны между загрузками уровня.
        [[nodiscard]] virtual const SceneAssets& GetAssets() const noexcept = 0;
        virtual void Tick(const SceneTickInput& input) = 0;
        [[nodiscard]] virtual SceneFrame GetFrame(RHI::Extent2D extent) const = 0;
        virtual bool Reload(SystemRegistry&, IRenderer&)
        {
            return false;
        }
        virtual void CollectDebugBoxes(std::vector<DebugBox>&) const
        {
        }
        [[nodiscard]] virtual std::optional<DebugUseRay> GetDebugUseRay() const
        {
            return {};
        }
    };
} // namespace Eugenix
