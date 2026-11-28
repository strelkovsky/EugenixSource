#version 450
#extension GL_GOOGLE_include_directive : require
#include "environment.glsl"

layout(early_fragment_tests) in;
layout(location = 0) in vec3 worldRay;
layout(set = 0, binding = 0) uniform sampler2D panorama;
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outSurface;
layout(location = 2) out vec4 outSpecular;

void main()
{
    // Записываем линейную яркость в HDR-кадр до экспозиции, bloom и тонемаппинга.
    outColor = vec4(SampleEnvironmentPanorama(panorama, normalize(worldRay)), 1.0);
    // Фон не запускает экранные лучи.
    outSurface = vec4(0.0);
    outSpecular = vec4(0.0);
}
