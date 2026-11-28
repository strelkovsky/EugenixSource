#version 450
#extension GL_GOOGLE_include_directive : require
#include "point_shadow.glsl"
#include "ibl_atlas.glsl"
#include "reflection_surface.glsl"

layout(early_fragment_tests) in;
layout(location = 0) in vec3 viewNormal;
layout(location = 1) in vec2 textureCoordinate;
layout(location = 2) in vec3 viewPosition;
layout(location = 3) flat in vec4 viewDirectionalLight;
layout(location = 4) in vec4 viewTangent;
layout(location = 5) flat in vec3 materialTint;
layout(location = 6) in vec4 lightClipPosition;
layout(location = 7) flat in vec4 viewPointLightPositionRange;
layout(location = 8) flat in vec4 pointLightColorIntensity;
layout(location = 9) in vec3 fromPointLight;
layout(location = 10) flat in mat3 viewToWorld;
// Цвет, карта нормалей и свойства поверхности относятся к материалу экземпляра.
layout(set = 0, binding = 0) uniform sampler2D materialTextures[3];
// Карта направленного света и атлас точечного света общие для всех экземпляров кадра.
layout(set = 2, binding = 0) uniform sampler2D shadowMaps[2];
// Атлас освещения от окружения и полноразмерная видимость SSAO текущего кадра.
layout(set = 3, binding = 0) uniform sampler2D environmentInputs[2];
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outSurface;
layout(location = 2) out vec4 outSpecular;

float ShadowVisibility(vec4 lightClip, float facingLight)
{
    vec3 projected = lightClip.xyz / lightClip.w;
    vec2 uv = projected.xy * 0.5 + 0.5;
    if (projected.z < 0.0 || projected.z > 1.0 ||
        any(lessThan(uv, vec2(0.0))) || any(greaterThanEqual(uv, vec2(1.0))))
        return 1.0;

    // Смещение уменьшает ложное самозатенение, особенно при скользящем свете.
    float bias = mix(0.0014, 0.00036, clamp(facingLight, 0.0, 1.0));
    ivec2 size = textureSize(shadowMaps[0], 0);
    ivec2 center = ivec2(uv * vec2(size));
    float lit = 0.0;
    // Сравниваем девять соседних отсчётов и усредняем результат для мягкого края.
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            ivec2 texel = clamp(center + ivec2(x, y), ivec2(0), size - 1);
            float nearestDepth = texelFetch(shadowMaps[0], texel, 0).r;
            lit += projected.z - bias <= nearestDepth ? 1.0 : 0.0;
        }
    }
    return lit / 9.0;
}

float PointShadowVisibility(vec3 lightOffset, vec3 receiverNormal, float range)
{
    int face = PointShadowFace(lightOffset);
    vec3 facePosition = PointShadowFaceSpace(lightOffset, face);
    if (facePosition.z <= pointShadowNear)
        return 1.0;

    ivec2 size = textureSize(shadowMaps[1], 0) / pointShadowGrid;
    ivec2 tile = ivec2(face % pointShadowGrid.x, face / pointShadowGrid.x) * size;
    vec2 uv = facePosition.xy * (pointShadowProjectionScale * 0.5 / facePosition.z) + 0.5;
    ivec2 center = ivec2(uv * vec2(size));
    vec3 faceNormal = PointShadowFaceSpace(normalize(receiverNormal), face);
    float planeDistance = dot(faceNormal, facePosition);

    float lit = 0.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            ivec2 texel = clamp(center + ivec2(x, y), ivec2(0), size - 1);
            // Пересекаем луч отсчёта с плоскостью поверхности. Это убирает полосы на наклонном полу.
            vec2 sampleUV = (vec2(texel) + 0.5) / vec2(size);
            vec3 ray = vec3((sampleUV * 2.0 - 1.0) / pointShadowProjectionScale, 1.0);
            float slope = dot(faceNormal, ray);
            float receiverDepth = facePosition.z;
            if (slope < -0.02)
                receiverDepth = clamp(planeDistance / slope, facePosition.z - 0.06, facePosition.z + 0.06);

            // Небольшой отступ в единицах сцены компенсирует погрешность глубины.
            receiverDepth = max(receiverDepth - 0.009, pointShadowNear);
            float reference = PointShadowClipDepth(receiverDepth, range) / receiverDepth;
            float nearestDepth = texelFetch(shadowMaps[1], tile + texel, 0).r;
            lit += reference <= nearestDepth ? 1.0 : 0.0;
        }
    }
    return lit / 9.0;
}

vec3 DirectLighting(vec3 normal, vec3 toLight, vec3 toCamera, float alphaSquared,
                    vec3 diffuseColor, vec3 f0, float specularMask)
{
    const float pi = 3.141592654;
    float nDotL = clamp(dot(normal, toLight), 0.0, 1.0);
    float nDotV = clamp(dot(normal, toCamera), 0.0, 1.0);
    if (nDotL <= 0.0 || nDotV <= 0.0)
        return vec3(0.0);

    vec3 halfway = toLight + toCamera;
    halfway *= inversesqrt(max(dot(halfway, halfway), 1e-8));
    float nDotH = clamp(dot(normal, halfway), 0.0, 1.0);
    float vDotH = clamp(dot(toCamera, halfway), 0.0, 1.0);

    // GGX задаёт распределение микрограней, а видимость Смита учитывает их взаимное затенение.
    float nDotHSquared = nDotH * nDotH;
    float denominator = (1.0 - nDotHSquared) + nDotHSquared * alphaSquared;
    float distribution = alphaSquared / (pi * denominator * denominator);
    float visibility = GgxVisibility(nDotL, nDotV, alphaSquared);

    // Френель Шлика меняет долю отражённого света с углом. Карта бликов ослабляет этот вклад.
    float grazing = 1.0 - vDotH;
    float grazingSquared = grazing * grazing;
    vec3 fresnel = mix(f0, vec3(1.0), grazingSquared * grazingSquared * grazing) * specularMask;
    vec3 diffuse = (1.0 - fresnel) * (diffuseColor / pi);
    vec3 specular = fresnel * (distribution * visibility);
    return (diffuse + specular) * nDotL;
}

vec3 EnvironmentLighting(vec3 normal, vec3 toCamera, float roughness,
                         vec3 diffuseColor, vec3 f0, float specularMask, float ao,
                         out vec3 specularResponse)
{
    float nDotV = clamp(dot(normal, toCamera), 0.0, 1.0);
    // Для сцены без панорамы рендерер привязывает пустую текстуру 1 × 1.
    if (textureSize(environmentInputs[0], 0).x == 1)
    {
        specularResponse = mix(f0, vec3(1.0), pow(1.0 - nDotV, 5.0)) * (specularMask * ao);
        return diffuseColor * (0.20 * ao);
    }

    vec3 worldNormal = normalize(viewToWorld * normal);
    vec3 worldReflection = normalize(viewToWorld * reflect(-toCamera, normal));
    vec3 irradiance = IblSampleLayer(environmentInputs[0], EnvironmentPanoramaUV(worldNormal),
                                   iblDiffuseLayer).rgb;
    vec3 radiance = IblReflectionRadiance(environmentInputs[0], worldReflection, roughness);
    vec2 brdf = IblSampleLayer(environmentInputs[0], vec2(nDotV, roughness), iblBrdfLayer).rg;
    // Сохраняем отклик поверхности, чтобы SSR мог заменить только отражённый свет от IBL.
    specularResponse = (f0 * brdf.x + brdf.y) * (specularMask * ao);
    vec3 diffuse = irradiance * diffuseColor * (1.0 - f0 * specularMask);
    return diffuse * ao + radiance * specularResponse;
}

void main()
{
    // Строим базис для перевода нормали в координаты камеры. Знак направляет битангент вдоль роста V.
    vec3 surfaceNormal = normalize(viewNormal);
    vec3 tangent = normalize(viewTangent.xyz - surfaceNormal * dot(surfaceNormal, viewTangent.xyz));
    float tangentSign = viewTangent.w < 0.0 ? -1.0 : 1.0;
    vec3 bitangent = cross(surfaceNormal, tangent) * tangentSign;
    // Декодируем RGB в диапазон [-1, 1]. После фильтрации нормализуем вектор.
    vec3 tangentNormal = texture(materialTextures[1], textureCoordinate).rgb * 2.0 - 1.0;
    if (dot(tangentNormal, tangentNormal) < 0.000001)
        tangentNormal = vec3(0.0, 0.0, 1.0);
    vec3 normal = normalize(mat3(tangent, bitangent, surfaceNormal) * tangentNormal);
    vec3 toDirectionalLight = normalize(viewDirectionalLight.xyz);
    // В координатах камеры её позиция совпадает с началом отсчёта.
    vec3 toCamera = normalize(-viewPosition);
    vec4 properties = texture(materialTextures[2], textureCoordinate);
    vec4 albedo = texture(materialTextures[0], textureCoordinate);
    albedo.rgb *= materialTint;

    // Ограничиваем минимальную шероховатость, чтобы не получать вырожденный зеркальный блик.
    float roughness = max(properties.g, 0.10);
    float alpha = roughness * roughness;
    float alphaSquared = alpha * alpha;
    // У металла отражение окрашено базовым цветом, а диффузного вклада нет.
    vec3 f0 = mix(vec3(0.04), albedo.rgb, properties.b);
    vec3 diffuseColor = albedo.rgb * (1.0 - properties.b);

    // Угол для смещения берём по плоскости треугольника. Карта нормалей не меняет глубину.
    vec3 faceNormal = normalize(cross(dFdx(viewPosition), dFdy(viewPosition)));
    if (dot(faceNormal, surfaceNormal) < 0.0)
        faceNormal = -faceNormal;
    // AO материала и SSAO перемножаются для вклада окружения. Прямой свет добавляется ниже.
    float ambientVisibility = texelFetch(environmentInputs[1], ivec2(gl_FragCoord.xy), 0).r;
    vec3 specularResponse;
    vec3 lighting = EnvironmentLighting(normal, toCamera, roughness, diffuseColor,
                                        f0, properties.r, properties.a * ambientVisibility,
                                        specularResponse);
    float facingDirectional = dot(faceNormal, toDirectionalLight);
    if (facingDirectional > 0.0)
    {
        float visibility = ShadowVisibility(lightClipPosition, facingDirectional);
        lighting += DirectLighting(normal, toDirectionalLight, toCamera, alphaSquared,
                                   diffuseColor, f0, properties.r) * (viewDirectionalLight.w * visibility);
    }

    vec3 pointOffset = viewPointLightPositionRange.xyz - viewPosition;
    // Для выборок атласа нужна плоскость того же треугольника в мировых координатах.
    vec3 receiverPlaneNormal = cross(dFdx(fromPointLight), dFdy(fromPointLight));
    if (dot(receiverPlaneNormal, fromPointLight) > 0.0)
        receiverPlaneNormal = -receiverPlaneNormal;
    float distanceSquared = dot(pointOffset, pointOffset);
    float rangeSquared = viewPointLightPositionRange.w * viewPointLightPositionRange.w;
    if (distanceSquared < rangeSquared)
    {
        // Свет слабеет с расстоянием и плавно достигает нуля на границе радиуса.
        float fade = 1.0 - distanceSquared / rangeSquared;
        float attenuation = fade * fade / (1.0 + distanceSquared);
        vec3 toPointLight = pointOffset * inversesqrt(max(distanceSquared, 0.000001));
        if (dot(faceNormal, toPointLight) > 0.0)
        {
            float pointVisibility = PointShadowVisibility(fromPointLight, receiverPlaneNormal,
                                                           viewPointLightPositionRange.w);
            // Атлас ослабляет только подсветку и блик от точечного источника.
            vec3 radiance = pointLightColorIntensity.rgb * (pointLightColorIntensity.w * attenuation);
            lighting += DirectLighting(normal, toPointLight, toCamera, alphaSquared,
                                       diffuseColor, f0, properties.r) * radiance * pointVisibility;
        }
    }
    outColor = vec4(lighting, albedo.a);
    // Нормаль материала нужна для точной замены IBL, нормаль поверхности стабилизирует луч SSR.
    outSurface = vec4(EncodeReflectionNormal(normal), EncodeReflectionNormal(surfaceNormal));
    outSpecular = vec4(specularResponse, roughness);
}
