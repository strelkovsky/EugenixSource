vec3 SsaoViewPosition(mat4 viewFromClip, vec2 pixel, ivec2 depthSize, float depth)
{
    // Глубина Vulkan уже находится в диапазоне NDC [0, 1].
    vec2 ndc = (pixel + 0.5) * (2.0 / vec2(depthSize)) - 1.0;
    vec4 view = viewFromClip * vec4(ndc, depth, 1.0);
    return view.xyz / view.w;
}

ivec2 SsaoDepthPixel(ivec2 halfPixel, ivec2 depthSize)
{
    // Выбираем одну и ту же опорную точку и на нечётных размерах окна.
    return min(2 * halfPixel + 1, depthSize - 1);
}
