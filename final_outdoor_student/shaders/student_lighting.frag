#version 460 core

in vec2 uv;
out vec4 color;

layout(binding = 0) uniform sampler2D positionMap;
layout(binding = 1) uniform sampler2D normalMap;
layout(binding = 2) uniform sampler2D ambientMap;
layout(binding = 3) uniform sampler2D diffuseMap;
layout(binding = 4) uniform sampler2D specularMap;
layout(binding = 5) uniform sampler2DArray shadowMap;

struct Light
{
    vec4 positionRadius;
    vec4 colorIntensity;
};

layout(std430, binding = 3) readonly buffer Lights
{
    Light lights[];
};

uniform int lightCount;
uniform int debugMode;
uniform bool shadows;
uniform bool cascadeColor;
uniform bool clipShadowsToPlayerView;
uniform mat4 playerViewProjection;
uniform mat4 shadowVP[3];
uniform vec3 eye;

int cascadeForPosition(vec3 position)
{
    for (int layer = 0; layer < 3; ++layer)
    {
        vec4 clip = shadowVP[layer] * vec4(position, 1.0);
        if (clip.w > 0.0 && all(lessThanEqual(abs(clip.xyz), vec3(clip.w))))
            return layer;
    }
    return -1;
}

float visibility(vec3 position, vec3 normal, int layer)
{
    vec4 clip = shadowVP[layer] * vec4(position + normal * 0.05, 1.0);
    vec3 shadowCoord = clip.xyz / clip.w * 0.5 + 0.5;

    if (any(lessThan(shadowCoord, vec3(0.0)))
        || any(greaterThan(shadowCoord, vec3(1.0))))
        return 1.0;

    float visible = 0.0;
    vec2 texel = 1.0 / vec2(textureSize(shadowMap, 0).xy);

    for (int x = -1; x <= 1; ++x)
    {
        for (int y = -1; y <= 1; ++y)
        {
            vec2 offset = vec2(float(x), float(y)) * texel;
            float storedDepth = texture(
                shadowMap,
                vec3(shadowCoord.xy + offset, float(layer))).r;
            visible += shadowCoord.z - 0.0008 <= storedDepth ? 1.0 : 0.0;
        }
    }

    return visible / 9.0;
}

void main()
{
    vec4 positionSample = texture(positionMap, uv);
    vec3 normal = texture(normalMap, uv).rgb;
    vec3 ambient = texture(ambientMap, uv).rgb;
    vec4 diffuse = texture(diffuseMap, uv);
    vec4 specular = texture(specularMap, uv);

    if (positionSample.a == 0.0)
    {
        color = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    if (debugMode > 0)
    {
        vec3 debugColor = debugMode == 1
            ? normalize(positionSample.xyz) * 0.5 + 0.5
            : debugMode == 2
                ? normalize(normal) * 0.5 + 0.5
                : debugMode == 3
                    ? ambient
                    : debugMode == 4 ? diffuse.rgb : specular.rgb;
        color = vec4(debugColor, 1.0);
        return;
    }

    if (diffuse.a > 1.5)
    {
        color = vec4(diffuse.rgb, 1.0);
        return;
    }

    normal = normalize(normal);
    vec3 lightDirection = normalize(vec3(0.4, 0.5, 0.8));
    vec3 viewDirection = normalize(eye - positionSample.xyz);
    int layer = (shadows || cascadeColor) ? cascadeForPosition(positionSample.xyz) : -1;
    vec4 playerClip = playerViewProjection * vec4(positionSample.xyz, 1.0);
    bool insidePlayerView = playerClip.w > 0.0
        && all(lessThanEqual(abs(playerClip.xyz), vec3(playerClip.w)));
    float shadowVisibility = shadows && layer >= 0
        && (!clipShadowsToPlayerView || insidePlayerView)
        ? visibility(positionSample.xyz, normal, layer)
        : 1.0;
    float normalLight = max(dot(normal, lightDirection), 0.0);
    vec3 result = 0.2 * ambient
        + shadowVisibility * (
            0.64 * diffuse.rgb * normalLight
            + 0.16 * specular.rgb
                * pow(
                    max(dot(normal, normalize(lightDirection + viewDirection)), 0.0),
                    specular.a)
                * step(0.001, normalLight));

    for (int i = 0; i < lightCount; ++i)
    {
        vec3 lightDelta = lights[i].positionRadius.xyz - positionSample.xyz;
        float distanceToLight = length(lightDelta);
        float radius = lights[i].positionRadius.w;
        if (distanceToLight >= radius)
            continue;

        vec3 localLightDirection = lightDelta / max(distanceToLight, 0.001);
        float attenuation = pow(
            max(1.0 - distanceToLight / radius, 0.0),
            2.0) * lights[i].colorIntensity.w
            / (1.0 + distanceToLight * distanceToLight);
        float diffuseTerm = max(dot(normal, localLightDirection), 0.0);
        float specularTerm = pow(
            max(dot(normal, normalize(localLightDirection + viewDirection)), 0.0),
            specular.a);
        result += attenuation * lights[i].colorIntensity.rgb
            * (diffuse.rgb * diffuseTerm + specular.rgb * specularTerm);
    }

    if (cascadeColor && layer >= 0)
    {
        vec3 layerColor = layer == 0
            ? vec3(1.0, 0.0, 0.0)
            : layer == 1 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);
        result = mix(result, layerColor, 0.25);
    }

    float fog = clamp((400.0 - length(eye - positionSample.xyz)) / 50.0, 0.0, 1.0);
    color = vec4(result * fog * fog, 1.0);
}
