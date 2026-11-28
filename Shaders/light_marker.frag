#version 450

layout(location = 0) in vec2 markerPosition;
layout(location = 1) flat in vec3 lightColor;
layout(location = 0) out vec4 outColor;

void main()
{
    float radius = length(markerPosition);
    // У маркера светлое ядро и тёплый край цвета источника.
    float core = 1.0 - smoothstep(0.12, 0.8, radius);
    vec3 glow = mix(lightColor * 0.8, vec3(1.0, 0.98, 0.85), core);
    outColor = vec4(glow, 1.0);
}
