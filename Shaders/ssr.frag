#version 450
#extension GL_GOOGLE_include_directive : require
#include "ibl_atlas.glsl"
#include "reflection_surface.glsl"

layout(location = 0) flat in mat4 viewFromClip;
layout(location = 4) flat in mat4 clipFromView;
layout(location = 8) flat in mat3 worldFromView;
// HDR-кадр, глубина, нормали, зеркальный отклик с шероховатостью и атлас IBL.
layout(set = 0, binding = 0) uniform sampler2D inputs[5];
layout(location = 0) out vec4 outColor;

const float rayLength = 12.0;
const int maxSteps = 96;

vec3 ViewPosition(vec3 point)
{
    vec4 view = viewFromClip * vec4(point.xy * 2.0 - 1.0, point.z, 1.0);
    return view.xyz / view.w;
}

float ClipEnd(float start, float end)
{
    return end < 0.0 ? start / (start - end) : 1.0;
}

ivec2 PixelAt(vec2 uv, ivec2 size)
{
    return clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1);
}

float DepthAt(vec2 uv, ivec2 size)
{
    return texelFetch(inputs[1], PixelAt(uv, size), 0).r;
}

bool TraceReflection(vec3 surface, vec3 normal, vec3 direction, ivec2 size,
                     out vec3 hit, out float confidence)
{
    // Отступ над поверхностью уменьшает ложные попадания в исходный объект.
    vec3 origin = surface + normal * 0.028;
    vec4 startClip = clipFromView * vec4(origin + direction * 0.045, 1.0);
    vec4 endClip = clipFromView * vec4(origin + direction * rayLength, 1.0);
    vec4 startEdges = startClip.wwww + vec4(startClip.xy, -startClip.xy);
    if (startClip.z <= 0.0 || startClip.z >= startClip.w ||
        any(lessThanEqual(startEdges, vec4(0.0))))
        return false;

    // Обрезаем отрезок по шести плоскостям пирамиды видимости до деления на W.
    vec4 endEdges = endClip.wwww + vec4(endClip.xy, -endClip.xy);
    float endFraction = min(ClipEnd(startClip.z, endClip.z),
                            ClipEnd(startClip.w - startClip.z, endClip.w - endClip.z));
    for (int plane = 0; plane < 4; ++plane)
        endFraction = min(endFraction, ClipEnd(startEdges[plane], endEdges[plane]));
    endClip = mix(startClip, endClip, endFraction);

    vec3 start = startClip.xyz / startClip.w;
    vec3 end = endClip.xyz / endClip.w;
    start.xy = start.xy * 0.5 + 0.5;
    end.xy = end.xy * 0.5 + 0.5;
    vec2 pixelSpan = abs(end.xy - start.xy) * vec2(size);
    float span = max(pixelSpan.x, pixelSpan.y);
    if (span < 2.0)
        return false;

    // В экранной проекции глубина линейна вдоль отрезка. Шаг ограничен числом пикселей.
    int steps = int(clamp(ceil(span / 2.0), 1.0, float(maxSteps)));
    float previousT = 0.0;
    float previousDelta = start.z - DepthAt(start.xy, size);
    for (int step = 1; step <= steps; ++step)
    {
        float t = float(step) / float(steps);
        vec3 point = mix(start, end, t);
        float delta = point.z - DepthAt(point.xy, size);
        if (previousDelta <= 0.0 && delta > 0.0)
        {
            // Уточняем переход за поверхность. Проверка толщины отсекает скачки на силуэтах.
            float low = previousT;
            float high = t;
            for (int refinement = 0; refinement < 5; ++refinement)
            {
                float mid = (low + high) * 0.5;
                vec3 test = mix(start, end, mid);
                if (test.z > DepthAt(test.xy, size))
                    high = mid;
                else
                    low = mid;
            }
            vec3 rayPoint = mix(start, end, high);
            hit = vec3(rayPoint.xy, DepthAt(rayPoint.xy, size));
            if (hit.z >= 1.0)
                return false;
            vec3 hitPosition = ViewPosition(hit);
            float gap = hitPosition.z - ViewPosition(rayPoint).z;
            float distanceAlongRay = dot(hitPosition - surface, direction);
            float thickness = clamp(0.035 + 0.014 * abs(hitPosition.z), 0.055, 0.19);
            if (gap >= 0.0 && gap < thickness && distanceAlongRay > 0.11)
            {
                ivec2 hitPixel = PixelAt(hit.xy, size);
                vec3 hitNormal = DecodeReflectionNormal(texelFetch(inputs[2], hitPixel, 0).zw);
                // У маркера света нет нормали, но его цвет можно отразить.
                bool isSurface = texelFetch(inputs[3], hitPixel, 0).a > 0.0;
                float facing = isSurface ? smoothstep(0.015, 0.27, dot(hitNormal, -direction)) : 1.0;
                vec2 edge = min(hit.xy, 1.0 - hit.xy);
                confidence = facing * smoothstep(0.0, 0.075, min(edge.x, edge.y)) *
                             (1.0 - smoothstep(rayLength * 0.65, rayLength, distanceAlongRay)) *
                             (1.0 - smoothstep(thickness * 0.3, thickness, gap));
                if (confidence > 0.001)
                    return true;
            }
        }
        previousT = t;
        previousDelta = delta;
    }
    return false;
}

vec3 ReflectionColor(vec3 hit, ivec2 size, float roughness, out float continuity)
{
    ivec2 pixel = PixelAt(hit.xy, size);
    vec3 center = texelFetch(inputs[0], pixel, 0).rgb;
    // Шероховатость размывает отражение. На разрыве глубины берём цвет точки попадания.
    float spread = roughness * roughness * 13.0;
    float centerZ = ViewPosition(hit).z;
    vec3 sum = center * 2.0;
    float weightSum = 0.0;
    const vec2 offsets[4] = vec2[](vec2(1, 0), vec2(-1, 0), vec2(0, 1), vec2(0, -1));
    for (int tap = 0; tap < 4; ++tap)
    {
        vec2 uv = hit.xy + offsets[tap] * spread / vec2(size);
        float depth = DepthAt(uv, size);
        float weight = 0.0;
        if (depth < 1.0)
        {
            float depthDelta = abs(ViewPosition(vec3(uv, depth)).z - centerZ);
            weight = 1.0 - smoothstep(0.045, 0.22, depthDelta);
        }
        sum += mix(center, texelFetch(inputs[0], PixelAt(uv, size), 0).rgb, weight);
        weightSum += weight;
    }
    continuity = mix(0.40, 1.0, weightSum * 0.25);
    return sum / 6.0;
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 color = texelFetch(inputs[0], pixel, 0);
    outColor = color;
    vec4 response = texelFetch(inputs[3], pixel, 0);
    float roughness = response.a;
    float glossy = 1.0 - smoothstep(0.24, 0.58, roughness);
    if (glossy < 0.001 || max(response.r, max(response.g, response.b)) < 0.002)
        return;

    float depth = texelFetch(inputs[1], pixel, 0).r;
    if (depth >= 1.0)
        return;
    ivec2 size = textureSize(inputs[1], 0);
    vec3 point = ViewPosition(vec3(gl_FragCoord.xy / vec2(size), depth));
    vec4 surface = texelFetch(inputs[2], pixel, 0);
    vec3 normal = DecodeReflectionNormal(surface.zw);
    vec3 mappedNormal = DecodeReflectionNormal(surface.xy);
    vec3 incident = normalize(point);
    // Микрорельеф слегка отклоняет луч. Основное направление задаёт геометрия.
    vec3 direction = reflect(incident, normalize(mix(normal, mappedNormal, 0.28)));
    float rayWeight = smoothstep(0.025, 0.19, min(dot(normal, direction), dot(normal, -incident)));
    if (rayWeight < 0.001)
        return;
    vec3 hit;
    float confidence;
    if (!TraceReflection(point, normal, direction, size, hit, confidence))
        return;

    float continuity;
    vec3 reflected = ReflectionColor(hit, size, roughness, continuity);
    vec3 iblDirection = normalize(worldFromView * reflect(incident, mappedNormal));
    vec3 environment = IblReflectionRadiance(inputs[4], iblDirection, roughness);
    // В исходном кадре уже есть IBL. Подменяем только его зеркальную составляющую.
    vec3 correction = (reflected - environment) * response.rgb *
                      (confidence * rayWeight * glossy * continuity);
    outColor.rgb = clamp(color.rgb + correction, vec3(0.0), vec3(65504.0));
}
