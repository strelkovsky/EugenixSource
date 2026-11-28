#version 450

layout(location = 0) in vec3 screen;
layout(set = 0, binding = 0) uniform sampler2D highlights;
layout(location = 0) out vec4 outColor;

void main()
{
    // Первый проход размывает по горизонтали, второй — по вертикали.
    vec2 axis = screen.z < 0.5 ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    vec2 stepUV = axis / vec2(textureSize(highlights, 0));
    vec2 uv = screen.xy;
    // Линейная фильтрация объединяет соседние веса гауссова ядра в одном отсчёте.
    vec3 color = texture(highlights, uv).rgb * 0.227027;
    color += (texture(highlights, uv + stepUV * 1.384615).rgb +
              texture(highlights, uv - stepUV * 1.384615).rgb) * 0.316216;
    color += (texture(highlights, uv + stepUV * 3.230769).rgb +
              texture(highlights, uv - stepUV * 3.230769).rgb) * 0.070270;
    outColor = vec4(color, 1.0);
}
