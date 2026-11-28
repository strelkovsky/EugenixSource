#version 450
#extension GL_GOOGLE_include_directive : require
#include "ibl_atlas.glsl"

layout(location = 0) in vec3 screen;
layout(set = 0, binding = 0) uniform sampler2D panorama;
layout(location = 0) out vec4 outColor;

const uint sampleCount = 128u;

vec2 SampleSequence(uint i)
{
    return vec2((float(i) + 0.5) / float(sampleCount),
                float(bitfieldReverse(i)) * 2.3283064365386963e-10);
}

vec3 SampleGgx(vec2 xi, float alphaSquared)
{
    float phi = 2.0 * iblPi * xi.x;
    float cosine = sqrt((1.0 - xi.y) / (1.0 + (alphaSquared - 1.0) * xi.y));
    float sine = sqrt(max(0.0, 1.0 - cosine * cosine));
    return vec3(cos(phi) * sine, sin(phi) * sine, cosine);
}

vec3 ReadRadiance(vec3 direction)
{
    vec2 uv = IblPanoramaUV(direction);
    float halfTexel = 0.5 / float(textureSize(panorama, 0).y);
    // Горизонталь повторяется по долготе, вертикаль прижимаем к полюсам.
    uv.y = clamp(uv.y, halfTexel, 1.0 - halfTexel);
    return textureLod(panorama, uv, 0.0).rgb;
}

mat3 HemisphereBasis(vec3 normal)
{
    vec3 axis = abs(normal.y) < 0.95 ? vec3(0, 1, 0) : vec3(1, 0, 0);
    vec3 tangent = normalize(cross(axis, normal));
    return mat3(tangent, cross(normal, tangent), normal);
}

vec3 PrefilterReflection(vec3 direction, float roughness)
{
    // В предварительной фильтрации направление взгляда совмещено с нормалью.
    float alpha = roughness * roughness;
    mat3 basis = HemisphereBasis(direction);
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (uint i = 0u; i < sampleCount; ++i)
    {
        vec3 halfway = SampleGgx(SampleSequence(i), alpha * alpha);
        vec3 light = reflect(vec3(0.0, 0.0, -1.0), halfway);
        if (light.z > 0.0)
        {
            sum += ReadRadiance(normalize(basis * light)) * light.z;
            weight += light.z;
        }
    }
    return sum / max(weight, 1e-6);
}

vec3 DiffuseIrradiance(vec3 direction)
{
    mat3 basis = HemisphereBasis(direction);
    vec3 sum = vec3(0.0);
    for (uint i = 0u; i < sampleCount; ++i)
    {
        vec2 xi = SampleSequence(i);
        float phi = 2.0 * iblPi * xi.x;
        float r = sqrt(xi.y);
        vec3 light = vec3(r * cos(phi), r * sin(phi), sqrt(1.0 - xi.y));
        sum += ReadRadiance(normalize(basis * light));
    }
    // Косинусное распределение уже включает косинус и деление на π из BRDF Ламберта.
    return sum / float(sampleCount);
}

vec2 IntegrateBrdf(vec2 coordinates)
{
    float nDotV = max(coordinates.x, 1e-4);
    float roughness = max(coordinates.y, 0.10);
    float alpha = roughness * roughness;
    float alphaSquared = alpha * alpha;
    vec3 view = vec3(sqrt(max(0.0, 1.0 - nDotV * nDotV)), 0.0, nDotV);
    vec2 result = vec2(0.0);
    for (uint i = 0u; i < sampleCount; ++i)
    {
        vec3 halfway = SampleGgx(SampleSequence(i), alphaSquared);
        vec3 light = reflect(-view, halfway);
        float vDotH = clamp(dot(view, halfway), 0.0, 1.0);
        if (light.z > 0.0 && vDotH > 0.0)
        {
            float weight = 4.0 * light.z * GgxVisibility(light.z, nDotV, alphaSquared) *
                           vDotH / max(halfway.z, 1e-6);
            // Храним множитель для F0 и остальную часть Френеля Шлика отдельно.
            float fresnel = pow(1.0 - vDotH, 5.0);
            result += vec2(1.0 - fresnel, fresnel) * weight;
        }
    }
    return result / float(sampleCount);
}

void main()
{
    int layer = int(gl_FragCoord.y) / iblTileExtent.y;
    vec2 uv = (gl_FragCoord.xy - vec2(1.0, float(layer * iblTileExtent.y + 1))) /
              vec2(iblTileExtent - 2);
    vec2 margin = 0.5 / vec2(iblTileExtent - 2);
    if (layer == iblBrdfLayer)
    {
        outColor = vec4(IntegrateBrdf(clamp(uv, margin, 1.0 - margin)), 0.0, 1.0);
        return;
    }

    // Крайние столбцы повторяют долготу, а крайние строки дублируют ближайшую широту.
    float longitude = (fract(uv.x) - 0.5) * 2.0 * iblPi;
    float latitude = clamp(uv.y, margin.y, 1.0 - margin.y) * iblPi;
    vec3 direction = vec3(cos(longitude) * sin(latitude), cos(latitude),
                          sin(longitude) * sin(latitude));
    if (layer == 0)
        outColor = vec4(ReadRadiance(direction), 1.0);
    else if (layer == iblDiffuseLayer)
        outColor = vec4(DiffuseIrradiance(direction), 1.0);
    else
        outColor = vec4(PrefilterReflection(direction, float(layer) / float(iblReflectionCount - 1)), 1.0);
}
