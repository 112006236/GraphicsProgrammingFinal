#version 460 core

in vec2 uv;
out vec4 color;

layout(binding = 0) uniform sampler2D scene;
layout(binding = 1) uniform sampler2D glow;

uniform int mode;
uniform vec2 axis;
uniform bool bloom;
uniform bool rawOutput;
uniform mat4 invProjection;
uniform int mip;

void main()
{
    if (mode == 3)
    {
        float depth = textureLod(scene, uv, float(mip)).r;
        vec4 viewPosition = invProjection * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
        float visualizedDepth = clamp(-viewPosition.z / viewPosition.w / 512.0, 0.0, 1.0);
        color = vec4(vec3(visualizedDepth), 1.0);
        return;
    }

    vec3 result = texture(scene, uv).rgb;

    if (mode == 1 || mode == 2)
    {
        vec2 texel = axis / vec2(textureSize(scene, 0));
        result = vec3(0.0);

        for (int i = -4; i <= 4; ++i)
        {
            vec3 sampleColor = texture(scene, uv + float(i) * texel).rgb;
            if (mode == 1)
                sampleColor = max(sampleColor - vec3(1.0), vec3(0.0));

            float weight = exp(-float(i * i) / 8.0) / 4.898;
            result += sampleColor * weight;
        }
    }
    else
    {
        if (bloom)
            result += texture(glow, uv).rgb * 0.65;

        if (rawOutput)
            result = pow(
                max(result, vec3(0.0)) / (1.0 + max(result, vec3(0.0))),
                vec3(1.0 / 2.2));
    }

    color = vec4(result, 1.0);
}
