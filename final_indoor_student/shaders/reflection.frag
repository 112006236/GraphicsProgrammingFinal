#version 410 core

in vec2 uv;
out vec4 frag;

uniform sampler2D scene;
uniform sampler2D positions;
uniform sampler2D normals;
uniform sampler2D materials;
uniform mat4 view;
uniform mat4 projection;
uniform vec3 eye;
uniform bool enabled;

void main()
{
    vec3 color = texture(scene, uv).rgb;
    vec4 positionSample = texture(positions, uv);
    float strength = texture(materials, uv).a;

    if (enabled && positionSample.a > 0.5 && strength > 0.02)
    {
        vec3 position = positionSample.xyz;
        vec3 normal = normalize(texture(normals, uv).xyz);
        vec3 reflectionDirection = normalize(reflect(normalize(position - eye), normal));
        vec3 start = position + normal * 0.035;
        float previousDifference = 0.0;

        for (int i = 0; i < 52; ++i)
        {
            float distanceAlongRay = 0.055 + float(i) * 0.065;
            vec3 samplePosition = start + reflectionDirection * distanceAlongRay;
            vec4 clip = projection * view * vec4(samplePosition, 1.0);
            if (clip.w <= 0.0)
                break;

            vec2 sampleUV = clip.xy / clip.w * 0.5 + 0.5;
            if (any(lessThan(sampleUV, vec2(0.002)))
                || any(greaterThan(sampleUV, vec2(0.998))))
                break;

            vec4 hit = texture(positions, sampleUV);
            if (hit.a < 0.5)
                continue;

            float difference = (view * vec4(hit.xyz, 1.0)).z
                             - (view * vec4(samplePosition, 1.0)).z;
            if (difference > 0.0
                && difference < 0.16
                && previousDifference <= 0.0
                && length(hit.xyz - position) > 0.10)
            {
                float edge = smoothstep(
                    0.0,
                    0.12,
                    min(min(sampleUV.x, sampleUV.y),
                        min(1.0 - sampleUV.x, 1.0 - sampleUV.y)));
                float fresnel = 0.35 + 0.65 * pow(
                    1.0 - max(dot(normal, normalize(eye - position)), 0.0),
                    3.0);
                float blend = clamp(
                    strength * fresnel * edge * (1.0 - distanceAlongRay / 4.0),
                    0.0,
                    0.85);
                color = mix(color, texture(scene, sampleUV).rgb, blend);
                break;
            }

            previousDifference = difference;
        }
    }

    frag = vec4(color, 1.0);
}
