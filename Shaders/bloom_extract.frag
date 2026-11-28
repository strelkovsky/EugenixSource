#version 450

layout(location = 0) in vec3 screen;
layout(set = 0, binding = 0) uniform sampler2D sceneColor;
layout(std140, set = 1, binding = 0) uniform Exposure
{
    float multiplier;
} exposure;
layout(location = 0) out vec4 outColor;

vec3 ExtractHighlights(vec3 color)
{
    const float threshold = 0.78;
    const float knee = 0.25;
    // Мягкий порог помогает сохранить тонкие блики при движении куба.
    float peak = max(color.r, max(color.g, color.b));
    float soft = clamp(peak - threshold + knee, 0.0, 2.0 * knee);
    soft = soft * soft / (4.0 * knee);
    return color * (max(peak - threshold, soft) / max(peak, 0.00001));
}

void main()
{
    vec2 texel = 1.0 / vec2(textureSize(sceneColor, 0));
    vec3 highlights = vec3(0.0);
    // Четыре линейных отсчёта покрывают область 4 × 4 пикселя исходного кадра.
    for (int y = -1; y <= 1; y += 2)
    {
        for (int x = -1; x <= 1; x += 2)
        {
            vec3 color = texture(sceneColor, screen.xy + vec2(x, y) * texel).rgb;
            // Порог применяется к экспонированному цвету. При снижении EV слабые блики гаснут.
            highlights += ExtractHighlights(color * exposure.multiplier);
        }
    }
    // Яркие источники на HDR-панораме после экспозиции могут выйти за пределы RGBA16F.
    outColor = vec4(min(highlights * 0.25, vec3(65504.0)), 1.0);
}
