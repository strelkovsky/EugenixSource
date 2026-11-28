#version 450

layout(std140, set = 1, binding = 0) uniform ScreenCamera
{
    mat4 view;
    mat4 projection;
} camera;

layout(location = 0) flat out mat4 viewFromClip;
layout(location = 4) flat out mat4 clipFromView;
layout(location = 8) flat out mat3 worldFromView;

void main()
{
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
    // Матрицы постоянны для всего кадра. Обращаем проекцию только на вершинах.
    viewFromClip = inverse(camera.projection);
    clipFromView = camera.projection;
    worldFromView = transpose(mat3(camera.view));
}
