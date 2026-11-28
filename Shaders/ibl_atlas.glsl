#include "environment.glsl"

// В атласе шесть уровней отражений, диффузная освещённость и таблица BRDF.
const int iblReflectionCount = 6;
const int iblDiffuseLayer = iblReflectionCount;
const int iblBrdfLayer = iblDiffuseLayer + 1;
const ivec2 iblTileExtent = ivec2(258, 130);

vec4 IblSampleLayer(sampler2D atlas, vec2 uv, int layer)
{
    // Кайма в один тексель позволяет фильтровать стык панорамы без чтения соседнего слоя.
    vec2 position = vec2(1.0, float(layer * iblTileExtent.y + 1)) + uv * vec2(iblTileExtent - 2);
    return textureLod(atlas, position / vec2(textureSize(atlas, 0)), 0.0);
}

vec3 IblReflectionRadiance(sampler2D atlas, vec3 worldReflection, float roughness)
{
    if (textureSize(atlas, 0).x == 1)
        return vec3(0.0);
    vec2 uv = EnvironmentPanoramaUV(worldReflection);
    float level = roughness * float(iblReflectionCount - 1);
    int low = int(level);
    int high = min(low + 1, iblReflectionCount - 1);
    return mix(IblSampleLayer(atlas, uv, low).rgb,
               IblSampleLayer(atlas, uv, high).rgb, fract(level));
}

float GgxVisibility(float nDotL, float nDotV, float alphaSquared)
{
    float viewTerm = nDotL * sqrt(mix(alphaSquared, 1.0, nDotV * nDotV));
    float lightTerm = nDotV * sqrt(mix(alphaSquared, 1.0, nDotL * nDotL));
    return 0.5 / max(viewTerm + lightTerm, 1e-6);
}
