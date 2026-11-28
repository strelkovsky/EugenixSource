#version 450

layout(location = 0) flat in vec3 viewNormal;
layout(location = 1) in vec2 textureCoordinate;
layout(location = 2) in vec3 viewPosition;
layout(location = 3) flat in vec3 viewLightDirection;
layout(set = 0, binding = 0) uniform sampler2D colorTexture;
layout(location = 0) out vec4 outColor;

void main()
{
    const float ambient = 0.20;
    const float shininess = 40.0;
    const float specularStrength = 0.65;

    vec3 normal = normalize(viewNormal);
    vec3 toLight = normalize(viewLightDirection);
    vec3 toCamera = normalize(-viewPosition);
    float diffuse = max(dot(normal, toLight), 0.0);
    float lighting = ambient + (1.0 - ambient) * diffuse;

    float specular = 0.0;
    if (diffuse > 0.0 && dot(normal, toCamera) > 0.0)
    {
        vec3 halfway = normalize(toLight + toCamera);
        specular = specularStrength * pow(max(dot(normal, halfway), 0.0), shininess);
    }

    vec4 albedo = texture(colorTexture, textureCoordinate);
    outColor = vec4(albedo.rgb * lighting + vec3(specular), albedo.a);
}
