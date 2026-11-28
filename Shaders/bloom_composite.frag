#version 450

layout(location = 0) in vec3 screen;
layout(set = 0, binding = 0) uniform sampler2D inputs[2];
layout(location = 0) out vec4 outColor;

vec3 MapHighlights(vec3 color)
{
    const float shoulder = 0.86;
    float peak = max(color.r, max(color.g, color.b));
    // Плавно сжимаем только верхнюю часть диапазона. Общий масштаб сохраняет оттенок.
    float excess = max(peak - shoulder, 0.0);
    float mapped = min(peak, shoulder) + excess / (1.0 + excess / (1.0 - shoulder));
    return color * (mapped / max(peak, 0.00001));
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
    // Добавляем ореол в линейном пространстве перед преобразованием в экранный диапазон.
    vec3 color = MapHighlights(scene.rgb + glow * bloomStrength);
    // Для sRGB-буфера кодирование выполняет Vulkan. Для UNORM выполняем его здесь.
    if (screen.z > 0.5)
        color = LinearToSrgb(color);
    outColor = vec4(color, scene.a);
}
