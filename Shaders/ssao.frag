#version 450
#extension GL_GOOGLE_include_directive : require
#include "ssao_depth.glsl"

layout(location = 0) flat in mat4 viewFromClip;
layout(set = 0, binding = 0) uniform sampler2D sceneDepth;
layout(location = 0) out float outVisibility;

const float radius = 0.55;
const float surfaceBias = 0.018;
const int directionCount = 8;
const int stepsPerDirection = 4;

vec3 NeighborOffset(ivec2 pixel, ivec2 size, vec3 center)
{
    if (any(lessThan(pixel, ivec2(0))) || any(greaterThanEqual(pixel, size)))
        return vec3(0.0, 0.0, 1e6);
    float depth = texelFetch(sceneDepth, pixel, 0).r;
    if (depth >= 1.0)
        return vec3(0.0, 0.0, 1e6);
    return SsaoViewPosition(viewFromClip, vec2(pixel), size, depth) - center;
}

float Visibility(ivec2 halfPixel)
{
    ivec2 size = textureSize(sceneDepth, 0);
    ivec2 pixel = SsaoDepthPixel(halfPixel, size);
    float depth = texelFetch(sceneDepth, pixel, 0).r;
    if (depth >= 1.0)
        return 1.0;

    vec3 center = SsaoViewPosition(viewFromClip, vec2(pixel), size, depth);
    vec3 left = NeighborOffset(pixel + ivec2(-1, 0), size, center);
    vec3 right = NeighborOffset(pixel + ivec2(1, 0), size, center);
    vec3 top = NeighborOffset(pixel + ivec2(0, -1), size, center);
    vec3 bottom = NeighborOffset(pixel + ivec2(0, 1), size, center);
    // Восстанавливаем геометрическую нормаль по соседям с ближайшей глубиной.
    vec3 dx = abs(left.z) < abs(right.z) ? -left : right;
    vec3 dy = abs(top.z) < abs(bottom.z) ? -top : bottom;
    vec3 normal = cross(dx, dy);
    float normalLength = length(normal);
    if (max(abs(dx.z), abs(dy.z)) > radius || normalLength < 1e-10)
        return 1.0;
    normal /= normalLength;
    if (dot(normal, center) > 0.0)
        normal = -normal;

    vec3 diagonal = SsaoViewPosition(viewFromClip, vec2(pixel) + 1.0, size, depth);
    vec2 radiusPixels = radius / max(abs((diagonal - center).xy), vec2(1e-6));
    const float sector = 6.283185307 / float(directionCount);
    // Соседние пиксели используют разные углы. Рисунок стабилен между кадрами.
    float angleOffset = sector * float((halfPixel.x & 1) + 2 * (halfPixel.y & 1)) * 0.25;
    float occlusion = 0.0;
    for (int direction = 0; direction < directionCount; ++direction)
    {
        float angle = angleOffset + sector * float(direction);
        vec2 ray = vec2(cos(angle), sin(angle)) * radiusPixels;
        float horizon = 0.0;
        for (int step = 0; step < stepsPerDirection; ++step)
        {
            float t = (float(step) + 1.0) / float(stepsPerDirection);
            ivec2 samplePixel = pixel + ivec2(round(ray * (t * t * 0.84 + 0.08)));
            vec3 offset = NeighborOffset(samplePixel, size, center);
            float distanceSquared = dot(offset, offset);
            if (distanceSquared <= 1e-10 || distanceSquared >= radius * radius)
                continue;

            // Поверхности выше касательной плоскости закрывают часть полусферы.
            float elevation = max(dot(normal, offset) - surfaceBias, 0.0);
            float falloff = 1.0 - distanceSquared / (radius * radius);
            horizon = max(horizon, elevation * inversesqrt(distanceSquared) * falloff);
        }
        occlusion += horizon;
    }
    return clamp(1.0 - occlusion * (2.35 / float(directionCount)), 0.32, 1.0);
}

void main()
{
    outVisibility = Visibility(ivec2(gl_FragCoord.xy));
}
