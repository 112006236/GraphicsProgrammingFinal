#version 410 core

in vec2 uv;
out vec4 frag;

uniform sampler2D positions;
uniform sampler2D normals;
uniform sampler2D albedo;
uniform sampler2D materials;
uniform sampler2D sunDepth;
uniform sampler2D ambientMap;
uniform samplerCube pointDepth;
uniform sampler2DArray areaDepth;

uniform mat4 areaVP[6];
uniform mat4 view;
uniform mat4 projection;
uniform mat4 lightVP;
uniform mat4 areaRotation;

uniform vec3 eye;
uniform vec3 sunDir;
uniform vec3 lightPos;
uniform vec3 areaCenter;
uniform vec3 volumePos;

uniform float pointPower;
uniform float areaPower;
uniform float sunPower;
uniform float fog;

uniform bool shadeOn;
uniform bool dirOn;
uniform bool dirShadowOn;
uniform bool aoOn;
uniform bool pointOn;
uniform bool shadowOn;
uniform bool areaOn;
uniform bool volumeOn;

uniform int debugMode;

float sunVolumeVisibility(vec3 position)
{
    vec4 clip = lightVP * vec4(position, 1.0);
    vec3 shadowCoord = clip.xyz / clip.w * 0.5 + 0.5;

    if (any(lessThan(shadowCoord, vec3(0.0)))
        || any(greaterThan(shadowCoord, vec3(1.0))))
        return 1.0;

    return shadowCoord.z - 0.001 <= texture(sunDepth, shadowCoord.xy).r
        ? 1.0
        : 0.0;
}

float sunVisibility(vec3 position, vec3 normal)
{
    vec4 clip = lightVP * vec4(position, 1.0);
    vec3 shadowCoord = clip.xyz / clip.w * 0.5 + 0.5;

    if (any(lessThan(shadowCoord, vec3(0.0)))
        || any(greaterThan(shadowCoord, vec3(1.0))))
        return 1.0;

    float visibility = 0.0;
    vec2 texel = 1.0 / vec2(textureSize(sunDepth, 0));
    float bias = max(0.0025, 0.006 * (1.0 - dot(normal, sunDir)));

    for (int x = -1; x <= 1; ++x)
    {
        for (int y = -1; y <= 1; ++y)
        {
            vec2 offset = vec2(float(x), float(y)) * texel;
            visibility += shadowCoord.z - bias
                       <= texture(sunDepth, shadowCoord.xy + offset).r
                ? 1.0
                : 0.0;
        }
    }

    return visibility / 9.0;
}

float pointVisibility(vec3 position, float bias)
{
    vec3 delta = position - lightPos;
    float distanceToLight = length(delta);

    if (distanceToLight < 0.035)
        return 1.0;

    return distanceToLight - bias <= texture(pointDepth, delta).r * 10.0
        ? 1.0
        : 0.0;
}

float softPoint(vec3 position, vec3 normal)
{
    vec3 delta = position - lightPos;
    float distanceToLight = length(delta);
    vec3 directionToSurface = normalize(delta);
    vec3 tangent = normalize(cross(
        directionToSurface,
        abs(directionToSurface.y) > 0.95
            ? vec3(1.0, 0.0, 0.0)
            : vec3(0.0, 1.0, 0.0)));
    vec3 bitangent = cross(directionToSurface, tangent);
    float visibility = 0.0;
    float bias = 0.012 + 0.040 * (1.0 - max(dot(normal, -directionToSurface), 0.0));
    vec3 offsetPosition = position + normal * 0.012;
    float receiverDepth = length(offsetPosition - lightPos);

    for (int i = 0; i < 7; ++i)
    {
        float angle = float(i) * 2.399963;
        vec3 offset = i == 0
            ? vec3(0.0)
            : 0.008 * distanceToLight
                * (cos(angle) * tangent + sin(angle) * bitangent);
        float storedDepth = texture(pointDepth, offsetPosition - lightPos + offset).r
                          * 10.0;
        visibility += receiverDepth - bias <= storedDepth ? 1.0 : 0.0;
    }

    return visibility / 7.0;
}

float areaVisibility(vec3 position, vec3 normal, int lightIndex)
{
    vec4 clip = areaVP[lightIndex] * vec4(position + normal * 0.012, 1.0);
    if (clip.w <= 0.0)
        return 1.0;

    vec3 shadowCoord = clip.xyz / clip.w * 0.5 + 0.5;
    if (any(lessThan(shadowCoord, vec3(0.0)))
        || any(greaterThan(shadowCoord, vec3(1.0))))
        return 1.0;

    float visibility = 0.0;
    for (int x = -1; x <= 1; ++x)
    {
        for (int y = -1; y <= 1; ++y)
        {
            vec2 offset = vec2(float(x), float(y)) / 512.0;
            float storedDepth = texture(
                areaDepth,
                vec3(shadowCoord.xy + offset, float(lightIndex))).r;
            visibility += shadowCoord.z - 0.0016 <= storedDepth ? 1.0 : 0.0;
        }
    }

    return visibility / 9.0;
}

vec2 projectUV(vec3 position)
{
    vec4 clip = projection * view * vec4(position, 1.0);
    return clip.xy / clip.w * 0.5 + 0.5;
}

float ambientOcclusion(vec3 position, vec3 normal)
{
    vec3 tangent = normalize(cross(
        normal,
        abs(normal.y) > 0.95 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0)));
    vec3 bitangent = cross(normal, tangent);
    float noise = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233)))
                      * 43758.5453);
    float occlusion = 0.0;

    for (int i = 0; i < 64; ++i)
    {
        float fraction = (float(i) + 0.5) / 64.0;
        float z = 0.18 + 0.8 * fraction;
        float angle = float(i) * 2.399963 + noise * 6.283185;
        vec3 direction = tangent * cos(angle) * sqrt(1.0 - z * z)
                       + bitangent * sin(angle) * sqrt(1.0 - z * z)
                       + normal * z;
        vec3 samplePosition = position + direction * (0.5 * fraction);
        vec2 sampleUV = projectUV(samplePosition);

        if (any(lessThan(sampleUV, vec2(0.0)))
            || any(greaterThan(sampleUV, vec2(1.0))))
            continue;

        vec4 actualPosition = texture(positions, sampleUV);
        if (actualPosition.a < 0.5)
            continue;

        float sampleZ = (view * vec4(samplePosition, 1.0)).z;
        float actualZ = (view * vec4(actualPosition.xyz, 1.0)).z;
        float range = 1.0 - smoothstep(
            0.14, 0.55, length(actualPosition.xyz - position));
        occlusion += (actualZ > sampleZ + 0.025 ? 1.0 : 0.0) * range;
    }

    return clamp(1.0 - occlusion / 64.0 * 1.65, 0.28, 1.0);
}

vec3 blinn(
    vec3 normal,
    vec3 viewDirection,
    vec3 lightDirection,
    vec3 base,
    vec3 specular,
    float shininess,
    float diffuseScale,
    float specularScale)
{
    float diffuse = max(dot(normal, lightDirection), 0.0);
    vec3 halfDirection = normalize(lightDirection + viewDirection);
    float specularFactor = pow(
        max(dot(normal, halfDirection), 0.0),
        max(shininess, 1.0)) * step(0.001, diffuse);

    return diffuseScale * base * diffuse
         + specularScale * specular * specularFactor;
}

float mask(vec2 texCoord, vec2 source)
{
    if (any(lessThan(texCoord, vec2(0.0)))
        || any(greaterThan(texCoord, vec2(1.0))))
        return 0.0;

    vec4 hit = texture(positions, texCoord);
    float open = (hit.a < 0.5 || hit.a > 1.5) ? 1.0 : 0.0;
    float spot = exp(-dot(texCoord - source, texCoord - source) * 1800.0);
    return open * (0.19 + spot);
}

void main()
{
    vec4 positionSample = texture(positions, uv);
    if (positionSample.a < 0.5)
    {
        frag = vec4(0.19, 0.19, 0.19, 1.0);
        return;
    }

    vec3 position = positionSample.xyz;
    vec3 normal = normalize(texture(normals, uv).xyz);
    vec3 base = texture(albedo, uv).rgb;
    vec4 material = texture(materials, uv);
    vec4 ambientSample = texture(ambientMap, uv);
    vec3 viewDirection = normalize(eye - position);

    float ao = aoOn && shadeOn ? ambientOcclusion(position, normal) : 1.0;
    float sunVisibilityFactor = dirOn && dirShadowOn
        ? sunVisibility(position, normal)
        : 1.0;
    float pointVisibilityFactor = pointOn && shadowOn
        ? softPoint(position, normal)
        : 1.0;

    if (debugMode == 1)
    {
        frag = vec4(normalize(position) * 0.5 + 0.5, 1.0);
        return;
    }
    if (debugMode == 2)
    {
        frag = vec4(normal * 0.5 + 0.5, 1.0);
        return;
    }
    if (debugMode == 3)
    {
        frag = vec4(ambientSample.rgb, 1.0);
        return;
    }
    if (debugMode == 4)
    {
        frag = vec4(base, 1.0);
        return;
    }
    if (debugMode == 5)
    {
        frag = vec4(material.rgb, 1.0);
        return;
    }
    if (debugMode == 6)
    {
        frag = vec4(vec3(ao), 1.0);
        return;
    }
    if (debugMode == 7)
    {
        frag = vec4(vec3(sunVisibilityFactor), 1.0);
        return;
    }
    if (debugMode == 8)
    {
        frag = vec4(vec3(pointVisibilityFactor), 1.0);
        return;
    }
    if (!shadeOn)
    {
        frag = vec4(base, 1.0);
        return;
    }

    float emission = texture(normals, uv).a;
    vec3 color = 0.1 * ambientSample.rgb * base * ao + base * emission;

    if (dirOn)
    {
        color += blinn(
            normal, viewDirection, sunDir, base, material.rgb, material.a,
            0.7, 0.2) * sunPower * sunVisibilityFactor;
    }

    if (pointOn)
    {
        vec3 lightDelta = lightPos - position;
        float distanceToLight = length(lightDelta);
        vec3 lightDirection = lightDelta / max(distanceToLight, 0.001);
        float attenuation = pointPower
            / (1.0 + 0.7 * distanceToLight
                   + 0.14 * distanceToLight * distanceToLight);
        color += blinn(
            normal, viewDirection, lightDirection, base, material.rgb, material.a,
            0.7, 0.2) * attenuation * pointVisibilityFactor;
    }

    if (areaOn)
    {
        vec3 axis = mat3(areaRotation) * vec3(1.0, 0.0, 0.0);

        for (int i = 0; i < 6; ++i)
        {
            vec3 localOffset = vec3(
                0.0,
                (float(i / 2) - 1.0) * 0.47,
                (float(i % 2) - 0.5) * 0.48);
            vec3 lightPosition = areaCenter + mat3(areaRotation) * localOffset;
            vec3 lightDelta = lightPosition - position;
            float distanceToLight = length(lightDelta);
            vec3 lightDirection = lightDelta / max(distanceToLight, 0.001);
            float emitter = max(dot(-lightDirection, axis), 0.0);
            float attenuation = areaPower * emitter
                / (6.0 * (0.7 + 2.1 * distanceToLight * distanceToLight));
            float visibility = areaVisibility(position, normal, i);
            color += blinn(
                normal, viewDirection, lightDirection, base, material.rgb,
                material.a, 1.0, 0.2)
                * vec3(0.8, 0.6, 0.0) * attenuation * visibility;
        }
    }

    if (volumeOn)
    {
        vec4 clip = projection * view * vec4(volumePos, 1.0);
        if (clip.w > 0.0)
        {
            vec2 source = clip.xy / clip.w * 0.5 + 0.5;
            vec2 delta = (uv - source) * fog / 100.0;
            vec2 sampleUV = uv;
            float decay = 1.0;
            float scatter = 0.0;

            for (int i = 0; i < 100; ++i)
            {
                sampleUV -= delta;
                scatter += mask(sampleUV, source) * decay * 0.58767 * 0.4;
                decay *= 0.96815;
            }

            color += vec3(scatter * 0.2);
        }
    }

    frag = vec4(max(color, vec3(0.0)), 1.0);
}
