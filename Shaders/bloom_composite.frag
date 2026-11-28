#version 450

layout(location = 0) in vec3 screen;
layout(set = 0, binding = 0) uniform sampler2D inputs[2];
layout(std140, set = 1, binding = 0) uniform Exposure
{
    float multiplier;
} exposure;
layout(location = 0) out vec4 outColor;

vec3 ToneMapACES(vec3 color)
{
    // Аппроксимация плёночной кривой ACES Кшиштофа Нарковича. Выход остаётся линейным.
    // https://knarkowicz.wordpress.com/2016/01/06/aces-filmic-tone-mapping-curve/
    vec3 numerator = color * (2.51 * color + 0.03);
    vec3 denominator = color * (2.43 * color + 0.59) + 0.14;
    return clamp(numerator / denominator, 0.0, 1.0);
}

vec3 LinearToSrgb(vec3 color)
{
    vec3 low = 12.92 * color;
    vec3 high = 1.055 * pow(color, vec3(1.0 / 2.4)) - 0.055;
    return mix(high, low, lessThanEqual(color, vec3(0.0031308)));
}

void main()
{
    const float bloomStrength = 0.32;
    vec4 scene = texture(inputs[0], screen.xy);
    vec3 glow = texture(inputs[1], screen.xy).rgb;
    // Ореол уже экспонирован на этапе выделения ярких областей. Складываем его со сценой до ACES.
    vec3 color = ToneMapACES(scene.rgb * exposure.multiplier + glow * bloomStrength);
    // Для sRGB-буфера кодирование выполняет Vulkan. Для UNORM выполняем его здесь.
    if (screen.z > 0.5)
        color = LinearToSrgb(color);
    outColor = vec4(color, scene.a);
}
