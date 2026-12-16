#version 410 core

in vec2 uv;
out vec4 frag;

uniform sampler2D scene;
uniform sampler2D glow;
uniform sampler2D positions;
uniform sampler2D normals;
uniform bool bloomOn;
uniform bool nprOn;
uniform bool objectOnlyEdges;
uniform bool fxaaOn;
uniform float exposure;
uniform int debugMode;

vec3 tone(vec3 color)
{
    color *= exposure;
    vec3 mapped = (color * (2.51 * color + 0.03))
                / (color * (2.43 * color + 0.59) + 0.14);
    return pow(clamp(mapped, 0.0, 1.0), vec3(1.0 / 2.2));
}

vec3 colorAt(vec2 texCoord)
{
    vec3 color = texture(scene, texCoord).rgb;
    if (bloomOn)
        color += texture(glow, texCoord).rgb * 0.30;
    return tone(color);
}

float luma(vec3 color)
{
    return dot(color, vec3(0.299, 0.587, 0.114));
}

float sobelColorEdge(vec2 texCoord, vec2 texel)
{
    float gradientX = 0.0;
    float gradientY = 0.0;

    for (int x = -1; x <= 1; ++x)
    {
        for (int y = -1; y <= 1; ++y)
        {
            vec2 offset = vec2(float(x), float(y)) * texel;
            float sampleLuma = luma(colorAt(texCoord + offset));
            gradientX += sampleLuma * float(x * (2 - abs(y)));
            gradientY += sampleLuma * float(y * (2 - abs(x)));
        }
    }

    return (abs(gradientX) + abs(gradientY)) * 0.25;
}

float sobelObjectEdge(vec2 texCoord, vec2 texel)
{
    if (texture(positions, texCoord).a < 0.5)
        return 0.0;

    vec3 gradientX = vec3(0.0);
    vec3 gradientY = vec3(0.0);

    for (int x = -1; x <= 1; ++x)
    {
        for (int y = -1; y <= 1; ++y)
        {
            vec2 offset = vec2(float(x), float(y)) * texel;
            vec2 sampleUV = texCoord + offset;
            vec4 samplePosition = texture(positions, sampleUV);
            vec3 sampleNormal = samplePosition.a < 0.5
                ? vec3(0.0)
                : texture(normals, sampleUV).xyz;
            gradientX += sampleNormal * float(x * (2 - abs(y)));
            gradientY += sampleNormal * float(y * (2 - abs(x)));
        }
    }

    return (length(gradientX) + length(gradientY)) * 0.25;
}

void main()
{
    if (debugMode != 0)
    {
        frag = vec4(texture(scene, uv).rgb, 1.0);
        return;
    }

    vec2 texel = 1.0 / vec2(textureSize(scene, 0));
    vec3 color = colorAt(uv);

    if (fxaaOn)
    {
        vec3 northWest = colorAt(uv + texel * vec2(-1.0, 1.0));
        vec3 northEast = colorAt(uv + texel);
        vec3 southWest = colorAt(uv - texel);
        vec3 southEast = colorAt(uv + texel * vec2(1.0, -1.0));
        float lumaNW = luma(northWest);
        float lumaNE = luma(northEast);
        float lumaSW = luma(southWest);
        float lumaSE = luma(southEast);
        float lumaCenter = luma(color);
        float lumaMin = min(
            lumaCenter,
            min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
        float lumaMax = max(
            lumaCenter,
            max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));

        if (lumaMax - lumaMin > max(0.045, lumaMax * 0.13))
        {
            vec2 direction = vec2(
                -((lumaNW + lumaNE) - (lumaSW + lumaSE)),
                 (lumaNW + lumaSW) - (lumaNE + lumaSE));
            float reduce = max(
                (lumaNW + lumaNE + lumaSW + lumaSE) * 0.03125,
                0.0078125);
            direction = clamp(
                direction / (min(abs(direction.x), abs(direction.y)) + reduce),
                vec2(-8.0),
                vec2(8.0)) * texel;

            vec3 sampleA = 0.5 * (
                colorAt(uv + direction * (-1.0 / 6.0))
                + colorAt(uv + direction * (1.0 / 6.0)));
            vec3 sampleB = sampleA * 0.5
                + 0.25 * (
                    colorAt(uv - direction * 0.5)
                    + colorAt(uv + direction * 0.5));
            float lumaB = luma(sampleB);
            color = lumaB < lumaMin || lumaB > lumaMax ? sampleA : sampleB;
        }
    }

    if (nprOn)
    {
        float edge = objectOnlyEdges
            ? sobelObjectEdge(uv, texel)
            : sobelColorEdge(uv, texel);
        float luminance = max(luma(color), 0.001);
        float band = 0.4 + 0.3 * min(floor(luminance * 3.0), 2.0);
        color *= band / luminance;
        float outline = smoothstep(0.30, 0.75, edge) * 0.7;
        color = mix(
            color,
            vec3(0.035, 0.027, 0.025),
            outline);
    }

    frag = vec4(clamp(color, 0.0, 1.0), 1.0);
}
