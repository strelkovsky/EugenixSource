#version 450

layout(location = 0) in vec3 screen;
layout(set = 0, binding = 0) uniform sampler2D sceneColor;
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
            highlights += ExtractHighlights(texture(sceneColor, screen.xy + vec2(x, y) * texel).rgb);
    }
    outColor = vec4(highlights * 0.25, 1.0);
}
