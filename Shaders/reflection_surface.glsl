vec2 ReflectionNormalSign(vec2 value)
{
    return mix(vec2(-1.0), vec2(1.0), greaterThanEqual(value, vec2(0.0)));
}

// Октаэдрическая упаковка позволяет хранить две нормали в одной текстуре.
vec2 EncodeReflectionNormal(vec3 normal)
{
    normal /= dot(abs(normal), vec3(1.0));
    return normal.z >= 0.0 ? normal.xy
                           : (1.0 - abs(normal.yx)) * ReflectionNormalSign(normal.xy);
}

vec3 DecodeReflectionNormal(vec2 encoded)
{
    vec3 normal = vec3(encoded, 1.0 - abs(encoded.x) - abs(encoded.y));
    normal.xy -= max(-normal.z, 0.0) * ReflectionNormalSign(normal.xy);
    return normalize(normal);
}
