#version 450

layout(location = 0) in vec3 vertexColor;
layout(location = 1) in vec2 textureCoordinate;
layout(set = 0, binding = 0) uniform sampler2D colorTexture;
layout(location = 0) out vec4 outColor;

void main()
{
    outColor = texture(colorTexture, textureCoordinate) * vec4(vertexColor, 1.0);
}
