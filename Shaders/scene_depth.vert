#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene_position.glsl"

invariant gl_Position;
layout(location = 0) in vec3 position;

layout(std140, set = 0, binding = 0) uniform SceneObject
{
    mat4 model;
    mat4 view;
    mat4 projection;
} object;

void main()
{
    vec4 worldPoint = object.model * vec4(position, 1.0);
    vec4 point;
    gl_Position = SceneClipPosition(object.projection, object.view, worldPoint, point);
}
