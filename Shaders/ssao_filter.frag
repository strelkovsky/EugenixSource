#version 450
#extension GL_GOOGLE_include_directive : require
#include "ssao_depth.glsl"

layout(location = 0) flat in mat4 viewFromClip;
layout(set = 0, binding = 0) uniform sampler2D inputs[2];
layout(location = 0) out float outVisibility;

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 depthSize = textureSize(inputs[0], 0);
    float depth = texelFetch(inputs[0], pixel, 0).r;
    if (depth >= 1.0)
    {
        outVisibility = 1.0;
        return;
    }

    float centerZ = SsaoViewPosition(viewFromClip, vec2(pixel), depthSize, depth).z;
    float depthTolerance = clamp(abs(centerZ) * 0.018, 0.04, 0.18);
    ivec2 aoSize = textureSize(inputs[1], 0);
    float visibility = 0.0;
    float weightSum = 0.0;
    // Увеличиваем разрешение AO и сглаживаем его, отбрасывая отсчёты за разрывом глубины.
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            ivec2 tap = pixel / 2 + ivec2(x, y);
            if (any(lessThan(tap, ivec2(0))) || any(greaterThanEqual(tap, aoSize)))
                continue;
            ivec2 tapPixel = SsaoDepthPixel(tap, depthSize);
            float tapDepth = texelFetch(inputs[0], tapPixel, 0).r;
            if (tapDepth >= 1.0)
                continue;
            float tapZ = SsaoViewPosition(viewFromClip, vec2(tapPixel), depthSize, tapDepth).z;
            float depthWeight = 1.0 - smoothstep(depthTolerance * 0.3, depthTolerance,
                                                abs(tapZ - centerZ));
            vec2 offset = vec2(tapPixel - pixel);
            float weight = depthWeight * exp2(-0.26 * dot(offset, offset));
            visibility += texelFetch(inputs[1], tap, 0).r * weight;
            weightSum += weight;
        }
    }
    outVisibility = weightSum > 1e-5 ? visibility / weightSum : 1.0;
}
