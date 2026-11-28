#version 450

layout(location = 0) in vec2 markerPosition;
layout(location = 1) flat in vec3 lightColor;
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outSurface;
layout(location = 2) out vec4 outSpecular;

void main()
{
    float radius = length(markerPosition);
    // Ядро ярче экранного белого. Этот запас яркости питает ореол в HDR-проходе.
    float core = 1.0 - smoothstep(0.12, 0.8, radius);
    vec3 glow = mix(lightColor * 0.95, vec3(5.25, 4.72, 3.50), core);
    outColor = vec4(glow, 1.0);
    // Маркер виден в отражении как источник цвета, но сам отражений не строит.
    outSurface = vec4(0.0);
    outSpecular = vec4(0.0);
}
