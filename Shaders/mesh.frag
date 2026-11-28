#version 450
#extension GL_GOOGLE_include_directive : require
#include "point_shadow.glsl"

layout(location = 0) in vec3 viewNormal;
layout(location = 1) in vec2 textureCoordinate;
layout(location = 2) in vec3 viewPosition;
layout(location = 3) flat in vec3 viewLightDirection;
layout(location = 4) in vec4 viewTangent;
layout(location = 5) flat in vec3 materialTint;
layout(location = 6) in vec4 lightClipPosition;
layout(location = 7) flat in vec4 viewPointLightPositionRange;
layout(location = 8) flat in vec4 pointLightColorIntensity;
layout(location = 9) in vec3 fromPointLight;
// Цвет, карта нормалей и свойства поверхности относятся к материалу экземпляра.
layout(set = 0, binding = 0) uniform sampler2D materialTextures[3];
// Карта направленного света и атлас точечного света общие для всех экземпляров кадра.
layout(set = 2, binding = 0) uniform sampler2D shadowMaps[2];
layout(location = 0) out vec4 outColor;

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

vec3 DirectLighting(vec3 normal, vec3 toLight, vec3 toCamera, float shininess,
                    vec3 diffuseColor, vec3 specularColor)
{
    // Нормаль из карты влияет и на рассеянный свет, и на блик Блинна–Фонга.
    float diffuse = max(dot(normal, toLight), 0.0);
    float specular = 0.0;
    if (diffuse > 0.0 && dot(normal, toCamera) > 0.0)
    {
        vec3 halfway = normalize(toLight + toCamera);
        specular = pow(max(dot(normal, halfway), 0.0), shininess);
    }
    return diffuseColor * diffuse + specularColor * specular;
}

void main()
{
    const float ambient = 0.20;
    const float specularStrength = 0.65;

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
    vec3 toDirectionalLight = normalize(viewLightDirection);
    // В координатах камеры её позиция совпадает с началом отсчёта.
    vec3 toCamera = normalize(-viewPosition);
    vec4 reflection = texture(materialTextures[2], textureCoordinate);
    vec4 albedo = texture(materialTextures[0], textureCoordinate);
    albedo.rgb *= materialTint;

    // Чем выше шероховатость, тем меньше показатель степени и тем шире блик.
    float shininess = exp2(mix(7.0, 3.0, reflection.g));
    vec3 diffuseColor = albedo.rgb * (1.0 - ambient);
    // У металла блик принимает оттенок материала. Карта бликов задаёт его силу.
    vec3 specularColor = mix(vec3(1.0), albedo.rgb, reflection.b) * (specularStrength * reflection.r);

    // Угол для смещения берём по плоскости треугольника. Карта нормалей не меняет глубину.
    vec3 faceNormal = normalize(cross(dFdx(viewPosition), dFdy(viewPosition)));
    if (dot(faceNormal, surfaceNormal) < 0.0)
        faceNormal = -faceNormal;
    float visibility = ShadowVisibility(lightClipPosition, dot(faceNormal, toDirectionalLight));
    // AO влияет на фон, а карта теней ослабляет вклад направленного света.
    vec3 lighting = albedo.rgb * (ambient * reflection.a);
    lighting += DirectLighting(normal, toDirectionalLight, toCamera, shininess,
                               diffuseColor, specularColor) * visibility;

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
            lighting += DirectLighting(normal, toPointLight, toCamera, shininess,
                                       diffuseColor, specularColor) * radiance * pointVisibility;
        }
    }
    outColor = vec4(lighting, albedo.a);
}
