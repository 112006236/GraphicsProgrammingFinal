#version 460 core

in vec3 world;
in vec3 N;
in vec2 uv;
flat in int type;

layout(location = 0) out vec4 pos;
layout(location = 1) out vec4 norm;
layout(location = 2) out vec4 ambient;
layout(location = 3) out vec4 diffuse;
layout(location = 4) out vec4 spec;

layout(location = 2) uniform int pixelProcessId;
layout(location = 4) uniform sampler2D terrainColor;
layout(binding = 4) uniform sampler2D grassTex;
layout(binding = 5) uniform sampler2D bush1Tex;
layout(binding = 6) uniform sampler2D bush5Tex;
layout(binding = 7) uniform sampler2D building2Tex;
layout(binding = 8) uniform sampler2D building1Tex;
layout(binding = 9) uniform sampler2D planeTex;
layout(binding = 10) uniform sampler2D rockTex;
layout(binding = 11) uniform sampler2D rockNormal;

uniform bool normalOn;
uniform bool shadowPass;
uniform vec3 emission;

void main()
{
    vec4 texel = vec4(1.0);

    switch (type)
    {
        case 0:
            texel = texture(grassTex, uv);
            break;
        case 1:
            texel = texture(bush1Tex, uv);
            break;
        case 2:
            texel = texture(bush5Tex, uv);
            break;
        case 3:
            texel = texture(building2Tex, uv);
            break;
        case 4:
            texel = texture(building1Tex, uv);
            break;
        case 5:
            texel = texture(planeTex, uv);
            break;
        case 6:
            texel = texture(rockTex, uv);
            break;
        case 7:
            texel = pixelProcessId == 7 ? texture(terrainColor, uv) : vec4(0.0);
            break;
    }

    if (type <= 2 && !(shadowPass && type > 0) && texel.a < 0.5)
        discard;

    vec3 normal = normalize(N);
    if (!gl_FrontFacing)
        normal = -normal;

    if (type == 6 && normalOn)
    {
        vec3 dx = dFdx(world);
        vec3 dy = dFdy(world);
        vec2 tx = dFdx(uv);
        vec2 ty = dFdy(uv);
        float det = tx.x * ty.y - tx.y * ty.x;

        if (abs(det) > 1e-8)
        {
            vec3 tangent = (dx * ty.y - dy * tx.y) / det;
            tangent = normalize(tangent - normal * dot(normal, tangent));
            vec3 bitangent = normalize(cross(normal, tangent)) * sign(det);
            vec3 mappedNormal = texture(rockNormal, uv).rgb * 2.0 - 1.0;
            normal = normalize(mat3(tangent, bitangent, normal) * mappedNormal);
        }
    }

    pos = vec4(world, 1.0);
    norm = vec4(normal, 1.0);
    ambient = vec4(texel.rgb, 1.0);
    diffuse = vec4(type == 8 ? emission : texel.rgb, type == 8 ? 2.0 : 1.0);
    spec = vec4(
        vec3(type == 5 || type == 6 ? 1.0 : 0.0),
        type == 5 || type == 6 ? 32.0 : 1.0);
}
