#version 450

layout(location = 0) flat in vec3 viewNormal;
layout(location = 1) in vec2 textureCoordinate;
layout(location = 2) in vec3 viewPosition;
layout(location = 3) flat in vec3 viewLightDirection;
layout(location = 4) flat in vec4 viewTangent;
layout(location = 5) flat in vec3 materialTint;
layout(set = 0, binding = 0) uniform sampler2D colorTexture;
// Каналы карты нормалей хранят компоненты вектора. Читаем их без преобразования sRGB.
layout(set = 2, binding = 0) uniform sampler2D normalTexture;
// Каналы RGBA хранят силу блика, шероховатость, металличность и AO без преобразования sRGB.
layout(set = 3, binding = 0) uniform sampler2D reflectionTexture;
layout(location = 0) out vec4 outColor;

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
    vec4 reflection = texture(reflectionTexture, textureCoordinate);
    // AO ослабляет только фоновый свет. Прямой свет и блики рассчитываются отдельно.
    float lighting = ambient * reflection.a + (1.0 - ambient) * diffuse;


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
    vec3 reflectedLight = specularTint * (specular * reflection.r);
    outColor = vec4(albedo.rgb * lighting + reflectedLight, albedo.a);
}
