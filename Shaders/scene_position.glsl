// Одинаковый порядок преобразований сохраняет глубину между проходами.
vec4 SceneClipPosition(mat4 projection, mat4 view, vec4 worldPoint, out vec4 viewPoint)
{
    viewPoint = view * worldPoint;
    return projection * viewPoint;
}
