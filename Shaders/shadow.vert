#version 450

layout(location = 0) in vec3 position;

// Общий буфер объекта. Для карты теней нужны только матрицы модели и света.
layout(std140, set = 0, binding = 0) uniform SceneObject
{
    mat4 model;
    layout(offset = 192) mat4 lightViewProjection;
} object;

void main()
{
    // Карта хранит ближайшую глубину вдоль лучей направленного света.
    gl_Position = object.lightViewProjection * object.model * vec4(position, 1.0);
}
