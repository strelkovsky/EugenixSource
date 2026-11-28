#version 450

layout(std140, set = 1, binding = 0) uniform Skybox
{
    mat4 view;
    mat4 projection;
} skybox;

layout(location = 0) out vec3 worldRay;

void main()
{
    // Полноэкранный треугольник лежит на дальней границе глубины Vulkan.
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vec2 ndc = uv * 2.0 - 1.0;
    gl_Position = vec4(ndc, 1.0, 1.0);

    mat4 viewFromClip = inverse(skybox.projection);
    vec4 nearPoint = viewFromClip * vec4(ndc, 0.0, 1.0);
    vec4 farPoint = viewFromClip * vec4(ndc, 1.0, 1.0);
    // Вычитаем точки в однородных координатах, чтобы поддержать бесконечную дальнюю плоскость.
    vec3 viewRay = farPoint.xyz * nearPoint.w - nearPoint.xyz * farPoint.w;
    // Используем только поворот камеры, чтобы перемещение не сдвигало небо.
    worldRay = transpose(mat3(skybox.view)) * viewRay;
}
