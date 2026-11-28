#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
// xyz направлен вдоль роста U. Знак w определяет ориентацию базиса UV.
layout(location = 3) in vec4 tangent;

// Каждая грань куба использует свой базис, одинаковый для всех её вершин.
layout(location = 0) flat out vec3 viewNormal;
layout(location = 1) out vec2 textureCoordinate;
layout(location = 2) out vec3 viewPosition;
layout(location = 3) flat out vec3 viewLightDirection;
layout(location = 4) flat out vec4 viewTangent;

layout(std140, set = 1, binding = 0) uniform Matrices
{
    mat4 model;
    mat4 view;
    mat4 projection;
} transforms;

void main()
{
    vec4 point = transforms.view * transforms.model * vec4(position, 1.0);
    gl_Position = transforms.projection * point;

    // Матрицы модели и вида не масштабируют объект, поэтому нормаль достаточно повернуть.
    mat3 viewRotation = mat3(transforms.view);
    mat3 modelViewRotation = viewRotation * mat3(transforms.model);
    viewNormal = modelViewRotation * normal;
    // Вращение сохраняет ориентацию базиса. Передаём знак для восстановления битангента.
    viewTangent = vec4(modelViewRotation * tangent.xyz, tangent.w);
    viewPosition = point.xyz;
    // Переводим направление неподвижного света из мировых координат в координаты камеры.
    viewLightDirection = viewRotation * normalize(vec3(-0.60, 0.85, 0.55));
    textureCoordinate = uv;
}
