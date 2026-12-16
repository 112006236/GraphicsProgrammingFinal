#version 410 core

in vec3 p;
in vec3 n;
in vec2 t;

layout(location = 0) out vec4 pos;
layout(location = 1) out vec4 norm;
layout(location = 2) out vec4 alb;
layout(location = 3) out vec4 mat;
layout(location = 4) out vec4 ambient;

uniform sampler2D diffuseMap;
uniform sampler2D normalMap;
uniform bool hasTex;
uniform bool hasBump;
uniform vec3 baseColor;
uniform vec3 ambientColor;
uniform vec3 specularColor;
uniform float shine;
uniform float reflectivity;
uniform float emissive;
uniform int kind;

void main()
{
    vec4 tex = hasTex ? texture(diffuseMap, t) : vec4(1.0);
    if (kind == 1 && tex.a < 0.5)
        discard;

    vec3 normal = normalize(n);
    if (!gl_FrontFacing)
        normal = -normal;

    if (hasBump)
    {
        vec3 dpdx = dFdx(p);
        vec3 dpdy = dFdy(p);
        vec2 dtdx = dFdx(t);
        vec2 dtdy = dFdy(t);
        float det = dtdx.x * dtdy.y - dtdx.y * dtdy.x;

        if (abs(det) > 1e-9)
        {
            vec3 tangent = (dpdx * dtdy.y - dpdy * dtdx.y) / det;
            tangent -= normal * dot(normal, tangent);

            if (length(tangent) > 1e-6)
            {
                tangent = normalize(tangent);
                vec3 bitangent = normalize(cross(normal, tangent))
                               * sign(det)
                               * (gl_FrontFacing ? 1.0 : -1.0);
                vec3 mappedNormal = texture(normalMap, t).xyz * 2.0 - 1.0;
                normal = normalize(mat3(tangent, bitangent, normal) * mappedNormal);
            }
        }
    }

    pos = vec4(p, kind == 2 ? 2.0 : 1.0);
    norm = vec4(normal, emissive);
    alb = vec4(hasTex ? tex.rgb : baseColor, 1.0);
    mat = vec4(specularColor, shine);
    ambient = vec4(ambientColor, reflectivity);
}
