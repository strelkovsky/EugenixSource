#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 color;
layout(location = 2) in vec2 uv;
layout(location = 0) out vec3 vertexColor;
layout(location = 1) out vec2 textureCoordinate;

layout(std140, set = 1, binding = 0) uniform Matrices
{
    mat4 model;
    mat4 view;
    mat4 projection;
} transforms;

void main()
{
    gl_Position = transforms.projection * transforms.view * transforms.model * vec4(position, 1.0);
    vertexColor = color;
    textureCoordinate = uv;
}
