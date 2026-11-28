const float environmentPi = 3.141592654;

vec2 EnvironmentPanoramaUV(vec3 direction)
{
    // Верхняя строка панорамы соответствует +Y. Долгота отсчитывается от +X к +Z.
    float longitude = abs(direction.x) + abs(direction.z) > 1e-6
        ? atan(direction.z, direction.x) : 0.0;
    return vec2(fract(longitude / (2.0 * environmentPi) + 0.5),
                acos(clamp(direction.y, -1.0, 1.0)) / environmentPi);
}

vec3 SampleEnvironmentPanorama(sampler2D panorama, vec3 direction)
{
    vec2 uv = EnvironmentPanoramaUV(direction);
    float halfTexel = 0.5 / float(textureSize(panorama, 0).y);
    // Сэмплер повторяет долготу, а широту ограничиваем центрами крайних строк.
    uv.y = clamp(uv.y, halfTexel, 1.0 - halfTexel);
    return textureLod(panorama, uv, 0.0).rgb;
}
