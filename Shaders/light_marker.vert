#version 450

layout(location = 0) out vec2 markerPosition;
layout(location = 1) flat out vec3 lightColor;

layout(std140, set = 0, binding = 0) uniform LightMarker
{
    mat4 view;
    mat4 projection;
    vec4 pointLightPositionRange;
    vec4 pointLightColorIntensity;
} marker;

void main()
{
    // Строим круг из 24 треугольников. Каждая тройка вершин начинается в центре.
    int corner = gl_VertexIndex % 3;
    int segment = gl_VertexIndex / 3;
    float angle = float(segment + corner - 1) * (6.28318530718 / 24.0);
    markerPosition = corner == 0 ? vec2(0.0) : vec2(cos(angle), sin(angle));
    lightColor = marker.pointLightColorIntensity.rgb;

    // Смещение в координатах камеры разворачивает маркер к зрителю на всей орбите.
    vec4 center = marker.view * vec4(marker.pointLightPositionRange.xyz, 1.0);
    center.xy += markerPosition * 0.13;
    gl_Position = marker.projection * center;
}
