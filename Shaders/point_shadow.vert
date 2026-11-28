#version 450
#extension GL_GOOGLE_include_directive : require
#include "point_shadow.glsl"

layout(location = 0) in vec3 position;

layout(std140, set = 0, binding = 0) uniform SceneObject
{
    mat4 model;
    layout(offset = 288) vec4 pointLightPositionRange;
} object;

void main()
{
    vec3 worldPosition = (object.model * vec4(position, 1.0)).xyz;
    // Номер экземпляра выбирает грань, в которую сейчас рисуем.
    vec3 facePosition = PointShadowFaceSpace(worldPosition - object.pointLightPositionRange.xyz,
                                             gl_InstanceIndex);
    gl_Position = vec4(facePosition.xy * pointShadowProjectionScale,
                       PointShadowClipDepth(facePosition.z, object.pointLightPositionRange.w),
                       facePosition.z);
}
