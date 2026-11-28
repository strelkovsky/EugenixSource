#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene_position.glsl"

invariant gl_Position;

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
// xyz направлен вдоль роста U. Знак w определяет ориентацию базиса UV.
layout(location = 3) in vec4 tangent;

// Интерполяция нормали и тангента поддерживает сглаженные вершины.
layout(location = 0) out vec3 viewNormal;
layout(location = 1) out vec2 textureCoordinate;
layout(location = 2) out vec3 viewPosition;
layout(location = 3) flat out vec4 viewDirectionalLight;
layout(location = 4) out vec4 viewTangent;
layout(location = 5) flat out vec3 materialTint;
layout(location = 6) out vec4 lightClipPosition;
layout(location = 7) flat out vec4 viewPointLightPositionRange;
layout(location = 8) flat out vec4 pointLightColorIntensity;
layout(location = 9) out vec3 fromPointLight;
layout(location = 10) flat out mat3 viewToWorld;

layout(std140, set = 1, binding = 0) uniform SceneObject
{
    mat4 model;
    mat4 view;
    mat4 projection;
    mat4 lightViewProjection;
    vec4 lightDirection;
    // RGB задаёт оттенок объекта, W — число повторений текстуры.
    vec4 surface;
    vec4 pointLightPositionRange;
    vec4 pointLightColorIntensity;
} object;

void main()
{
    vec4 worldPoint = object.model * vec4(position, 1.0);
    vec4 point;
    gl_Position = SceneClipPosition(object.projection, object.view, worldPoint, point);
    // Передаём положение в координатах света для сравнения с картой теней.
    lightClipPosition = object.lightViewProjection * worldPoint;

    mat3 viewRotation = mat3(object.view);
    // Поворот камеры ортонормален. Транспонирование возвращает направления в мировые координаты.
    viewToWorld = transpose(viewRotation);
    mat3 model = mat3(object.model);
    // Нормаль преобразуем обратной транспонированной матрицей, чтобы учесть разный масштаб по осям.
    vec3 worldNormal = transpose(inverse(model)) * normal;
    viewNormal = viewRotation * worldNormal;
    // Тангент направлен вдоль поверхности, поэтому к нему применяем обычное преобразование.
    // Зеркальная трансформация меняет ориентацию тангенциального базиса.
    float handedness = determinant(model) < 0.0 ? -tangent.w : tangent.w;
    viewTangent = vec4(viewRotation * (model * tangent.xyz), handedness);
    viewPosition = point.xyz;
    // Переводим направление в координаты камеры. В W сохраняем интенсивность света.
    viewDirectionalLight = vec4(viewRotation * normalize(object.lightDirection.xyz), object.lightDirection.w);
    // Текущую позицию точечного света переводим в координаты камеры, сохраняя радиус в W.
    vec3 viewPointLightPosition = (object.view * vec4(object.pointLightPositionRange.xyz, 1.0)).xyz;
    viewPointLightPositionRange = vec4(viewPointLightPosition, object.pointLightPositionRange.w);
    pointLightColorIntensity = object.pointLightColorIntensity;
    fromPointLight = worldPoint.xyz - object.pointLightPositionRange.xyz;
    textureCoordinate = uv * object.surface.w;
    materialTint = object.surface.rgb;
}
