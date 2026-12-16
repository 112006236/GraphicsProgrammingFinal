#version 410 core

in vec2 uv;
out vec4 frag;

uniform sampler2D source;
uniform vec2 direction;
uniform bool extractBright;

vec3 sampleColor(vec2 texCoord)
{
    vec3 color = texture(source, texCoord).rgb;

    if (extractBright)
    {
        float maxChannel = max(color.r, max(color.g, color.b));
        color *= max(maxChannel - 0.65, 0.0) / max(maxChannel, 0.001);
    }

    return color;
}

void main()
{
    vec2 texelStep = direction / vec2(textureSize(source, 0));
    vec3 color = sampleColor(uv) * 0.227027;
    color += (sampleColor(uv + texelStep * 1.384615)
            + sampleColor(uv - texelStep * 1.384615)) * 0.316216;
    color += (sampleColor(uv + texelStep * 3.230769)
            + sampleColor(uv - texelStep * 3.230769)) * 0.070270;

    frag = vec4(color, 1.0);
}
