#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
layout(location = 0) flat out vec3 viewNormal;
layout(location = 1) out vec2 textureCoordinate;
layout(location = 2) out vec3 viewPosition;
layout(location = 3) flat out vec3 viewLightDirection;

layout(std140, set = 1, binding = 0) uniform Matrices
{
    mat4 model;
    mat4 view;
    mat4 projection;
} transforms;

void main()
{
    vec4 point = transforms.view * transforms.model * vec4(position, 1.0);
    gl_Position = transforms.projection * point;

    // The model and view transforms have no scale, so normals use their rotation.
    mat3 viewRotation = mat3(transforms.view);
    viewNormal = viewRotation * mat3(transforms.model) * normal;
    viewPosition = point.xyz;
    // Rotate the fixed world-space light into the same space as the normal.
    viewLightDirection = viewRotation * normalize(vec3(-0.60, 0.85, 0.55));
    textureCoordinate = uv;
}
