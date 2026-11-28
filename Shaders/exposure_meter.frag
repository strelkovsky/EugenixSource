#version 450

layout(location = 0) in vec3 screen;
layout(set = 0, binding = 0) uniform sampler2D sceneColor;
layout(location = 0) out vec4 outColor;

void main()
{
    const float minimumLogLuminance = -12.0;
    const float maximumLogLuminance = 8.0;
    const vec3 luminanceWeights = vec3(0.2126, 0.7152, 0.0722);
    vec2 offset = 0.25 * vec2(dFdx(screen.x), dFdy(screen.y));
    float logLuminance = 0.0;

    // Четыре отсчёта на ячейку уменьшают влияние мелких деталей при движении камеры.
    for (int y = -1; y <= 1; y += 2)
    {
        for (int x = -1; x <= 1; x += 2)
        {
            vec2 uv = screen.xy + vec2(x, y) * offset;
            float luminance = dot(texture(sceneColor, uv).rgb, luminanceWeights);
            logLuminance += log2(max(luminance, exp2(minimumLogLuminance)));
        }
    }

    // Логарифм снижает влияние отдельных ярких пикселей. Старший и младший байты идут в R и G.
    float encoded = clamp((logLuminance * 0.25 - minimumLogLuminance) /
                          (maximumLogLuminance - minimumLogLuminance), 0.0, 1.0);
    uint value = uint(round(encoded * 65535.0));
    outColor = vec4(float(value >> 8u), float(value & 255u), 0.0, 255.0) / 255.0;
}
