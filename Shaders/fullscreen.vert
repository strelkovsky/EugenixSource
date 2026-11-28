#version 450

layout(location = 0) out vec3 screen;

void main()
{
    // Один треугольник перекрывает весь экран. Обе тройки вершин задают одни и те же UV.
    int vertex = gl_VertexIndex % 3;
    vec2 uv = vec2((vertex << 1) & 2, vertex & 2);
    // Первая вершина 0 или 3 выбирает вариант прохода, не меняя покрытие треугольника.
    screen = vec3(uv, float(gl_VertexIndex / 3));
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
