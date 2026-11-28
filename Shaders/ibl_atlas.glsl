// В атласе шесть уровней отражений, диффузная освещённость и таблица BRDF.
const int iblReflectionCount = 6;
const int iblDiffuseLayer = iblReflectionCount;
const int iblBrdfLayer = iblDiffuseLayer + 1;
const ivec2 iblTileExtent = ivec2(258, 130);
const float iblPi = 3.141592654;

vec2 IblPanoramaUV(vec3 direction)
{
    float longitude = abs(direction.x) + abs(direction.z) > 1e-6
        ? atan(direction.z, direction.x) : 0.0;
    return vec2(fract(longitude / (2.0 * iblPi) + 0.5),
                acos(clamp(direction.y, -1.0, 1.0)) / iblPi);
}

vec4 IblSampleLayer(sampler2D atlas, vec2 uv, int layer)
{
    // Кайма в один тексель позволяет фильтровать стык панорамы без чтения соседнего слоя.
    vec2 position = vec2(1.0, float(layer * iblTileExtent.y + 1)) + uv * vec2(iblTileExtent - 2);
    return textureLod(atlas, position / vec2(textureSize(atlas, 0)), 0.0);
}

float GgxVisibility(float nDotL, float nDotV, float alphaSquared)
{
    float viewTerm = nDotL * sqrt(mix(alphaSquared, 1.0, nDotV * nDotV));
    float lightTerm = nDotV * sqrt(mix(alphaSquared, 1.0, nDotL * nDotL));
    return 0.5 / max(viewTerm + lightTerm, 1e-6);
}
