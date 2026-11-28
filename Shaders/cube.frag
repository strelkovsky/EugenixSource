#version 450

layout(location = 0) flat in vec3 viewNormal;
layout(location = 1) in vec2 textureCoordinate;
layout(location = 2) in vec3 viewPosition;
layout(location = 3) flat in vec3 viewLightDirection;
layout(location = 4) flat in vec4 viewTangent;
layout(location = 5) flat in vec3 materialTint;
layout(location = 6) in vec4 lightClipPosition;
layout(set = 0, binding = 0) uniform sampler2D colorTexture;
// Каналы карты нормалей хранят компоненты вектора. Читаем их без преобразования sRGB.
layout(set = 2, binding = 0) uniform sampler2D normalTexture;
// Первая текстура хранит свойства материала в RGBA, вторая — глубину с позиции света.
layout(set = 3, binding = 0) uniform sampler2D materialAndShadow[2];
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
    ivec2 size = textureSize(materialAndShadow[1], 0);
    ivec2 center = ivec2(uv * vec2(size));
    float lit = 0.0;
    // Сравниваем девять соседних отсчётов и усредняем результат для мягкого края.
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            ivec2 texel = clamp(center + ivec2(x, y), ivec2(0), size - 1);
            float nearestDepth = texelFetch(materialAndShadow[1], texel, 0).r;
            lit += projected.z - bias <= nearestDepth ? 1.0 : 0.0;
        }
    }
    return lit / 9.0;
}

void main()
{
    const float ambient = 0.20;
    const float specularStrength = 0.65;

    // Строим базис для перевода нормали в координаты камеры. Знак направляет битангент вдоль роста V.
    vec3 geometricNormal = normalize(viewNormal);
    vec3 tangent = normalize(viewTangent.xyz - geometricNormal * dot(geometricNormal, viewTangent.xyz));
    vec3 bitangent = cross(geometricNormal, tangent) * viewTangent.w;
    // Декодируем RGB в диапазон [-1, 1]. После фильтрации нормализуем вектор.
    vec3 tangentNormal = texture(normalTexture, textureCoordinate).rgb * 2.0 - 1.0;
    if (dot(tangentNormal, tangentNormal) < 0.000001)
        tangentNormal = vec3(0.0, 0.0, 1.0);
    vec3 normal = normalize(mat3(tangent, bitangent, geometricNormal) * tangentNormal);
    vec3 toLight = normalize(viewLightDirection);
    // В координатах камеры её позиция совпадает с началом отсчёта.
    vec3 toCamera = normalize(-viewPosition);
    float diffuse = max(dot(normal, toLight), 0.0);
    vec4 reflection = texture(materialAndShadow[0], textureCoordinate);
    // Для смещения берём нормаль геометрии. Рельеф материала не меняет глубину поверхности.
    float visibility = ShadowVisibility(lightClipPosition, dot(geometricNormal, toLight));
    // AO влияет на фон, а тень ослабляет прямой свет и связанный с ним блик.
    float lighting = ambient * reflection.a + (1.0 - ambient) * diffuse * visibility;

    // Чем выше шероховатость, тем меньше показатель степени и тем шире блик.
    float shininess = exp2(mix(7.0, 3.0, reflection.g));

    // Нормаль из карты влияет и на рассеянное освещение, и на блик Блинна–Фонга.
    float specular = 0.0;
    if (diffuse > 0.0 && dot(normal, toCamera) > 0.0)
    {
        vec3 halfway = normalize(toLight + toCamera);
        specular = specularStrength * pow(max(dot(normal, halfway), 0.0), shininess);
    }

    vec4 albedo = texture(colorTexture, textureCoordinate);
    albedo.rgb *= materialTint;
    // У неметалла блик белый, у металла он принимает цвет материала.
    vec3 specularTint = mix(vec3(1.0), albedo.rgb, reflection.b);
    // Маска ослабляет только зеркальный вклад. Рассеянный свет остаётся и в швах.
    vec3 reflectedLight = specularTint * (specular * reflection.r * visibility);
    outColor = vec4(albedo.rgb * lighting + reflectedLight, albedo.a);
}
