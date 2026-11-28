// Глубина хранится в атласе 3 × 2. Грани идут в порядке +X, -X, +Y, -Y, +Z, -Z.
const ivec2 pointShadowGrid = ivec2(3, 2);
const float pointShadowNear = 0.04;
// Угол чуть шире 90° оставляет место для фильтра у стыков граней.
const float pointShadowProjectionScale = 0.985;

int PointShadowFace(vec3 direction)
{
    vec3 axis = abs(direction);
    if (axis.x >= max(axis.y, axis.z))
        return direction.x >= 0.0 ? 0 : 1;
    if (axis.y >= axis.z)
        return direction.y >= 0.0 ? 2 : 3;
    return direction.z >= 0.0 ? 4 : 5;
}

vec3 PointShadowFaceSpace(vec3 direction, int face)
{
    switch (face)
    {
        case 0: return vec3(-direction.z, -direction.y, direction.x);
        case 1: return vec3(direction.z, -direction.y, -direction.x);
        case 2: return vec3(direction.x, direction.z, direction.y);
        case 3: return vec3(direction.x, -direction.z, -direction.y);
        case 4: return vec3(direction.x, -direction.y, direction.z);
        default: return vec3(-direction.x, -direction.y, -direction.z);
    }
}

float PointShadowClipDepth(float faceDepth, float range)
{
    // После деления на W глубина перспективной проекции лежит в диапазоне Vulkan [0, 1].
    return (faceDepth - pointShadowNear) * range / (range - pointShadowNear);
}
