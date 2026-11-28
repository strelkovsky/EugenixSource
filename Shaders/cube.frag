#version 450

layout(location = 0) flat in vec3 worldNormal;
layout(location = 1) in vec2 textureCoordinate;
layout(set = 0, binding = 0) uniform sampler2D colorTexture;
layout(location = 0) out vec4 outColor;

void main()
{
    const vec3 directionToLight = normalize(vec3(-0.60, 0.85, 0.55));
    const float ambient = 0.20;
    float diffuse = max(dot(normalize(worldNormal), directionToLight), 0.0);
    float lighting = ambient + (1.0 - ambient) * diffuse;

    vec4 albedo = texture(colorTexture, textureCoordinate);
    outColor = vec4(albedo.rgb * lighting, albedo.a);
}
