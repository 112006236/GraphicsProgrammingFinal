#define GLM_ENABLE_EXPERIMENTAL

#include "SceneRenderer.h"
#include "MyCameraManager.h"
#include "terrain/MyTerrain.h"
#include "ViewFrustumSceneObject.h"
#include "framework/Framework.h"
#include "MyPoissonSample.h"
#include "imgui.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/quaternion.hpp>

#define TINYOBJLOADER_IMPLEMENTATION
#include <tiny_obj_loader.h>
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <tuple>

using namespace glm;

extern ShaderProgram* defaultShaderProgram;

namespace {

struct Vertex {
    vec3 p;
    vec3 n;
    vec2 uv;
    float type;
};

struct Mesh {
    GLuint first = 0;
    GLuint count = 0;
    vec3 center = vec3(0);
    float radius = 0;
};

struct Instance {
    mat4 model;
    vec4 sphere;
    uvec4 info;
};

struct Command {
    GLuint count;
    GLuint instanceCount;
    GLuint firstIndex;
    GLuint baseVertex;
    GLuint baseInstance;
};

struct Light {
    vec4 positionRadius;
    vec4 colorIntensity;
};

struct Target {
    int w = 0;
    int h = 0;
    GLuint g = 0;
    GLuint tex[5]{};
    GLuint depth = 0;
    GLuint litF = 0;
    GLuint lit = 0;
    GLuint blurF[2]{};
    GLuint blur[2]{};
};

struct Pyramid {
    int w = 0;
    int h = 0;
    int levels = 0;
    GLuint f = 0;
    GLuint depth = 0;
    GLuint tex = 0;
};

std::vector<Vertex> verts;
std::vector<GLuint> indices;
std::vector<Instance> instances;
Mesh meshes[9];
Command commands[5];

GLuint textures[8];
GLuint vao;
GLuint vbo;
GLuint ebo;
GLuint screenVAO;
GLuint instanceBuffer;
GLuint visibleBuffer;
GLuint indirectBuffer;
GLuint lightsBuffer;
GLuint geo;
GLuint lightProg;
GLuint post;
GLuint cull;
GLuint reduce;

GLuint shadowF;
GLuint shadowTex;
mat4 shadowVP[3];

bool normalOn = true;
bool shadows = true;
bool occlusion = true;
bool fireflies = true;
bool bloom = true;
bool cascadeColor = false;
bool depthDebug = false;
int debug = 0;
int mip = 0;
int lightCount = 0;

Target views[2];
Pyramid pyramid;

enum class GpuPass {
    DepthPyramid,
    Shadows,
    Culling,
    Geometry,
    GeometryTerrain,
    GeometryInstances,
    GeometryFireflies,
    Lighting,
    Bloom,
    Count
};

constexpr int gpuPassCount = static_cast<int>(GpuPass::Count);
constexpr int gpuIntervals = gpuPassCount * 2;
constexpr int gpuFrameCount = 8;

struct GpuTimingFrame {
    std::array<GLuint, gpuIntervals * 2> queries{};
    std::array<bool, gpuIntervals> used{};
    unsigned long long serial = 0;
    unsigned generation = 0;
    bool pending = false;
};

std::array<GpuTimingFrame, gpuFrameCount> gpuFrames;
std::array<double, gpuPassCount> gpuTimes{};
GpuTimingFrame* gpuFrame = nullptr;
bool gpuTiming = false;
bool gpuTimingInitialized = false;
bool gpuTimingSupported = true;
unsigned gpuTimingGeneration = 0;
unsigned gpuTimingSamples = 0;
unsigned gpuTimingSkipped = 0;
unsigned long long gpuTimingSerial = 0;
int gpuTimestampBits = 0;

void beginGpuFrame() {
    gpuFrame = nullptr;
    if (!gpuTiming || !gpuTimingSupported) {
        return;
    }

    if (!gpuTimingInitialized) {
        glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &gpuTimestampBits);
        if (gpuTimestampBits <= 0) {
            gpuTimingSupported = false;
            return;
        }
        for (auto& frame : gpuFrames) {
            glGenQueries(static_cast<GLsizei>(frame.queries.size()), frame.queries.data());
            if (std::find(frame.queries.begin(), frame.queries.end(), 0) != frame.queries.end()) {
                for (auto& allocated : gpuFrames) {
                    glDeleteQueries(
                        static_cast<GLsizei>(allocated.queries.size()), allocated.queries.data());
                }
                gpuTimingSupported = false;
                return;
            }
        }
        gpuTimingInitialized = true;
    }

    while (true) {
        GpuTimingFrame* oldest = nullptr;
        for (auto& frame : gpuFrames) {
            if (frame.pending && (!oldest || frame.serial < oldest->serial)) {
                oldest = &frame;
            }
        }
        if (!oldest) {
            break;
        }

        bool ready = true;
        for (int i = 0; i < gpuIntervals && ready; ++i) {
            if (!oldest->used[i]) {
                continue;
            }
            for (int j = 0; j < 2; ++j) {
                GLuint available = GL_FALSE;
                glGetQueryObjectuiv(oldest->queries[i * 2 + j], GL_QUERY_RESULT_AVAILABLE, &available);
                if (!available) {
                    ready = false;
                    break;
                }
            }
        }
        if (!ready) {
            break;
        }

        if (oldest->generation == gpuTimingGeneration) {
            std::array<double, gpuPassCount> times{};
            for (int i = 0; i < gpuIntervals; ++i) {
                if (!oldest->used[i]) {
                    continue;
                }
                GLuint64 start = 0;
                GLuint64 end = 0;
                glGetQueryObjectui64v(oldest->queries[i * 2], GL_QUERY_RESULT, &start);
                glGetQueryObjectui64v(oldest->queries[i * 2 + 1], GL_QUERY_RESULT, &end);
                GLuint64 elapsed = end - start;
                if (gpuTimestampBits < 64) {
                    elapsed &= (GLuint64(1) << gpuTimestampBits) - 1;
                }
                times[i / 2] += static_cast<double>(elapsed) / 1000000.0;
            }
            for (int i = 0; i < gpuPassCount; ++i) {
                gpuTimes[i] = gpuTimingSamples == 0 ? times[i]
                    : gpuTimes[i] * 0.9 + times[i] * 0.1;
            }
            ++gpuTimingSamples;
        }
        oldest->pending = false;
    }

    for (auto& frame : gpuFrames) {
        if (!frame.pending) {
            frame.used.fill(false);
            frame.serial = ++gpuTimingSerial;
            frame.generation = gpuTimingGeneration;
            gpuFrame = &frame;
            return;
        }
    }
    ++gpuTimingSkipped;
}

void beginGpuPass(GpuPass pass, int viewIndex = 0) {
    if (gpuFrame) {
        const int interval = static_cast<int>(pass) * 2 + viewIndex;
        gpuFrame->used[interval] = true;
        glQueryCounter(gpuFrame->queries[interval * 2], GL_TIMESTAMP);
    }
}

void endGpuPass(GpuPass pass, int viewIndex = 0) {
    if (gpuFrame) {
        const int interval = static_cast<int>(pass) * 2 + viewIndex;
        glQueryCounter(gpuFrame->queries[interval * 2 + 1], GL_TIMESTAMP);
    }
}

void endGpuFrame() {
    if (gpuFrame) {
        gpuFrame->pending = true;
        gpuFrame = nullptr;
    }
}

GLuint compile(GLenum type, const char* file) {
    std::ifstream shaderFile(std::string("shaders/") + file);
    std::stringstream sourceStream;
    sourceStream << shaderFile.rdbuf();
    const std::string source = sourceStream.str();
    const char* sourceText = source.c_str();

    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &sourceText, nullptr);
    glCompileShader(shader);

    GLint succeeded;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &succeeded);
    if (!succeeded) {
        char message[8192];
        glGetShaderInfoLog(shader, sizeof(message), nullptr, message);
        throw std::runtime_error(std::string(file) + ": " + message);
    }

    return shader;
}

GLuint program(const char* vertexOrComputeFile, const char* fragmentFile = nullptr) {
    const GLenum shaderType = fragmentFile ? GL_VERTEX_SHADER : GL_COMPUTE_SHADER;
    GLuint result = glCreateProgram();
    GLuint firstShader = compile(shaderType, vertexOrComputeFile);
    glAttachShader(result, firstShader);
    glDeleteShader(firstShader);

    if (fragmentFile) {
        GLuint fragmentShader = compile(GL_FRAGMENT_SHADER, fragmentFile);
        glAttachShader(result, fragmentShader);
        glDeleteShader(fragmentShader);
    }

    glLinkProgram(result);

    GLint succeeded;
    glGetProgramiv(result, GL_LINK_STATUS, &succeeded);
    if (!succeeded) {
        char message[8192];
        glGetProgramInfoLog(result, sizeof(message), nullptr, message);
        throw std::runtime_error(message);
    }

    return result;
}

std::array<vec4, 6> frustumPlanes(mat4 view, mat4 projection) {
    const mat4 rows = transpose(projection * view);
    std::array<vec4, 6> planes;
    for (int i = 0; i < 6; i++) {
        planes[i] = rows[3] + (i % 2 ? -1.f : 1.f) * rows[i / 2];
        planes[i] /= length(vec3(planes[i]));
    }
    return planes;
}

bool meshInsideFrustum(int index, mat4 model, const std::array<vec4, 6>& planes) {
    const Mesh& bounds = meshes[index];
    const vec3 center = vec3(model * vec4(bounds.center, 1.f));
    const float scale = std::max(
        length(vec3(model[0])), std::max(length(vec3(model[1])), length(vec3(model[2]))));
    const float radius = bounds.radius * scale;
    for (const vec4& plane : planes) {
        if (dot(plane, vec4(center, 1.f)) < -radius) {
            return false;
        }
    }
    return true;
}

GLint loc(GLuint programHandle, const char* name) {
    return glGetUniformLocation(programHandle, name);
}

void u(GLuint programHandle, const char* name, int value) {
    glUniform1i(loc(programHandle, name), value);
}

void u(GLuint programHandle, const char* name, vec2 value) {
    glUniform2fv(loc(programHandle, name), 1, value_ptr(value));
}

void u(GLuint programHandle, const char* name, vec3 value) {
    glUniform3fv(loc(programHandle, name), 1, value_ptr(value));
}

void u(GLuint programHandle, const char* name, mat4 value) {
    glUniformMatrix4fv(loc(programHandle, name), 1, GL_FALSE, value_ptr(value));
}

void check() {
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        throw std::runtime_error("Incomplete outdoor framebuffer");
    }
}

GLuint tex2(int width, int height, GLenum format, int levels = 1, bool linear = false) {
    GLuint textureHandle;
    glGenTextures(1, &textureHandle);
    glBindTexture(GL_TEXTURE_2D, textureHandle);
    glTexStorage2D(GL_TEXTURE_2D, levels, format, width, height);
    glTexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
        levels > 1 ? GL_NEAREST_MIPMAP_NEAREST : linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return textureHandle;
}

GLuint texture(const char* name) {
    int width;
    int height;
    int channels;
    stbi_set_flip_vertically_on_load(1);

    const std::string path = std::string("assets/outdoor/") + name;
    auto* bytes = stbi_load(path.c_str(), &width, &height, &channels, 4);
    if (!bytes) {
        throw std::runtime_error(path);
    }

    GLuint textureHandle;
    glGenTextures(1, &textureHandle);
    glBindTexture(GL_TEXTURE_2D, textureHandle);
    glTexImage2D(
        GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, bytes);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    stbi_image_free(bytes);
    return textureHandle;
}

void load(int type, const char* name) {
    tinyobj::ObjReader reader;
    tinyobj::ObjReaderConfig config;
    config.triangulate = true;

    if (!reader.ParseFromFile(std::string("assets/outdoor/") + name, config)) {
        throw std::runtime_error(reader.Error());
    }

    const auto& attributes = reader.GetAttrib();
    Mesh& mesh = meshes[type];
    mesh.first = static_cast<GLuint>(indices.size());
    const size_t firstVertex = verts.size();
    std::map<std::tuple<int, int, int>, GLuint> cache;

    auto position = [&attributes](int index) {
        return vec3(
            attributes.vertices[3 * index],
            attributes.vertices[3 * index + 1],
            attributes.vertices[3 * index + 2]);
    };

    for (auto& shape : reader.GetShapes()) {
        for (size_t i = 0; i + 2 < shape.mesh.indices.size(); i += 3) {
            auto& shapeIndices = shape.mesh.indices;
            vec3 normal = cross(
                position(shapeIndices[i + 1].vertex_index) -
                    position(shapeIndices[i].vertex_index),
                position(shapeIndices[i + 2].vertex_index) -
                    position(shapeIndices[i].vertex_index));
            normal = length(normal) > 1e-8 ? normalize(normal) : vec3(0, 1, 0);

            for (int j = 0; j < 3; j++) {
                const auto index = shapeIndices[i + j];
                const auto key =
                    std::make_tuple(index.vertex_index, index.normal_index, index.texcoord_index);
                const auto cached = cache.find(key);
                if (index.normal_index >= 0 && cached != cache.end()) {
                    indices.push_back(cached->second);
                    continue;
                }

                Vertex vertex{position(index.vertex_index), normal, vec2(0), float(type)};
                if (index.normal_index >= 0) {
                    vertex.n = vec3(
                        attributes.normals[3 * index.normal_index],
                        attributes.normals[3 * index.normal_index + 1],
                        attributes.normals[3 * index.normal_index + 2]);
                }
                if (index.texcoord_index >= 0) {
                    vertex.uv = vec2(
                        attributes.texcoords[2 * index.texcoord_index],
                        attributes.texcoords[2 * index.texcoord_index + 1]);
                }

                const GLuint vertexIndex = static_cast<GLuint>(verts.size());
                indices.push_back(vertexIndex);
                verts.push_back(vertex);
                cache[key] = vertexIndex;
            }
        }
    }

    mesh.count = static_cast<GLuint>(indices.size()) - mesh.first;
    if (verts.size() > firstVertex) {
        vec3 boundsMin = verts[firstVertex].p;
        vec3 boundsMax = boundsMin;
        for (size_t i = firstVertex + 1; i < verts.size(); ++i) {
            boundsMin = min(boundsMin, verts[i].p);
            boundsMax = max(boundsMax, verts[i].p);
        }
        mesh.center = (boundsMin + boundsMax) * 0.5f;
        for (size_t i = firstVertex; i < verts.size(); ++i) {
            mesh.radius = std::max(mesh.radius, length(verts[i].p - mesh.center));
        }
    }
}

void populate(int type, const char* file) {
    // Object-space spheres in mesh order: grassB, bush01, bush05, building V2, building V1.
    static const std::array<vec4, 5> bounds{{
        {0.f, .66f, 0.f, 1.4f},
        {0.f, 2.55f, 0.f, 3.4f},
        {0.f, 1.76f, 0.f, 2.6f},
        {0.f, 4.57f, 0.f, 8.5f},
        {0.f, 4.57f, 0.f, 10.2f},
    }};

    const vec4 sphere = bounds[type];
    const std::string path = std::string("assets/outdoor/") + file;
    auto* samples = MyPoissonSample::fromFile(path);
    const auto base = static_cast<GLuint>(instances.size());

    for (int i = 0; i < samples->m_numSample; ++i) {
        const vec3 position = make_vec3(samples->m_positions + 3 * i);
        const vec3 radians = make_vec3(samples->m_radians + 3 * i);
        const mat4 model = translate(mat4(1), position) * mat4_cast(quat(radians));
        const vec3 worldCenter = vec3(model * vec4(vec3(sphere), 1.f));
        instances.push_back({model, vec4(worldCenter, sphere.w), uvec4(type, 0, 0, 0)});
    }

    commands[type] = {meshes[type].count, 0, meshes[type].first, 0, base};
    delete[] samples->m_radians;
    delete samples;
}

void buffer(
    GLuint& id, GLenum target, GLsizeiptr size, const void* data, GLenum usage) {
    glGenBuffers(1, &id);
    glBindBuffer(target, id);
    glBufferData(target, size, data, usage);
}

void target(GLuint& framebuffer, GLuint& textureHandle, int width, int height) {
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    textureHandle = tex2(width, height, GL_RGBA16F, 1, true);
    glFramebufferTexture2D(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textureHandle, 0);
    check();
}

void freeTarget(Target& renderTarget) {
    glDeleteFramebuffers(1, &renderTarget.g);
    glDeleteFramebuffers(1, &renderTarget.litF);
    glDeleteFramebuffers(2, renderTarget.blurF);
    glDeleteTextures(5, renderTarget.tex);
    glDeleteTextures(1, &renderTarget.depth);
    glDeleteTextures(1, &renderTarget.lit);
    glDeleteTextures(2, renderTarget.blur);
    renderTarget = Target{};
}

void resize(Target& renderTarget, int width, int height) {
    if (renderTarget.w == width && renderTarget.h == height) {
        return;
    }

    freeTarget(renderTarget);
    renderTarget.w = width;
    renderTarget.h = height;

    glGenFramebuffers(1, &renderTarget.g);
    glBindFramebuffer(GL_FRAMEBUFFER, renderTarget.g);
    GLenum attachments[5];
    for (int i = 0; i < 5; i++) {
        renderTarget.tex[i] = tex2(width, height, i == 0 ? GL_RGBA32F : GL_RGBA16F);
        attachments[i] = GL_COLOR_ATTACHMENT0 + i;
        glFramebufferTexture2D(
            GL_FRAMEBUFFER, attachments[i], GL_TEXTURE_2D, renderTarget.tex[i], 0);
    }
    glDrawBuffers(5, attachments);

    renderTarget.depth = tex2(width, height, GL_DEPTH_COMPONENT32F);
    glFramebufferTexture2D(
        GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, renderTarget.depth, 0);
    check();

    target(renderTarget.litF, renderTarget.lit, width, height);
    for (int i = 0; i < 2; i++) {
        target(
            renderTarget.blurF[i], renderTarget.blur[i],
            std::max(1, width / 2), std::max(1, height / 2));
    }
}

void resizePyramid(int width, int height) {
    if (pyramid.w == width && pyramid.h == height) {
        return;
    }

    glDeleteFramebuffers(1, &pyramid.f);
    glDeleteTextures(1, &pyramid.depth);
    glDeleteTextures(1, &pyramid.tex);

    pyramid.w = width;
    pyramid.h = height;
    pyramid.levels = int(std::floor(std::log2(std::max(width, height)))) + 1;
    pyramid.depth = tex2(width, height, GL_DEPTH_COMPONENT32F);
    pyramid.tex = tex2(width, height, GL_R32F, pyramid.levels);

    glGenFramebuffers(1, &pyramid.f);
    glBindFramebuffer(GL_FRAMEBUFFER, pyramid.f);
    glFramebufferTexture2D(
        GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, pyramid.depth, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    check();
}

void dispatch(mat4 view, mat4 projection, bool useOcclusion, bool shadowPass, bool depthPass) {
    glUseProgram(cull);

    const auto planes = frustumPlanes(view, projection);

    glUniform4fv(loc(cull, "planes[0]"), 6, value_ptr(planes[0]));
    u(cull, "view", view);
    u(cull, "projection", projection);
    u(cull, "total", static_cast<int>(instances.size()));
    u(cull, "occlusion", useOcclusion);
    u(cull, "shadowPass", shadowPass);
    u(cull, "depthPass", depthPass);

    glBindTextureUnit(0, pyramid.tex);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, indirectBuffer);
    glBufferSubData(GL_DRAW_INDIRECT_BUFFER, 0, sizeof(commands), commands);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, instanceBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, visibleBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, indirectBuffer);
    glDispatchCompute(static_cast<GLuint>((instances.size() + 127) / 128), 1, 1);
    glMemoryBarrier(
        GL_COMMAND_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT);
}

void mesh(int index, mat4 model) {
    glUniform1i(1, 0);
    glUniformMatrix4fv(0, 1, GL_FALSE, value_ptr(model));
    glBindVertexArray(vao);
    glDrawElements(
        GL_TRIANGLES, meshes[index].count, GL_UNSIGNED_INT,
        (void*)(uintptr_t(meshes[index].first) * 4));
}

void geometry(
    MyTerrain* terrain,
    mat4 view,
    mat4 projection,
    mat4 plane,
    bool shadowPass,
    bool depthPass,
    const std::vector<int>& ids,
    mat4 cullingView,
    mat4 cullingProjection,
    bool renderTerrain = true,
    int timingView = -1) {
    glUseProgram(geo);
    glUniformMatrix4fv(7, 1, GL_FALSE, value_ptr(view));
    glUniformMatrix4fv(8, 1, GL_FALSE, value_ptr(projection));
    glUniform1i(4, 0);
    glUniform1i(5, 3);
    glUniform1i(6, 2);
    u(geo, "normalOn", normalOn);
    u(geo, "shadowPass", shadowPass);

    for (int i = 0; i < 8; i++) {
        glBindTextureUnit(4 + i, textures[i]);
    }

    if (renderTerrain) {
        if (timingView >= 0) {
            beginGpuPass(GpuPass::GeometryTerrain, timingView);
        }
        glUniform1i(1, 3);
        terrain->sceneObject()->update();
        if (timingView >= 0) {
            endGpuPass(GpuPass::GeometryTerrain, timingView);
        }
    }

    if (timingView >= 0) {
        beginGpuPass(GpuPass::GeometryInstances, timingView);
    }
    const auto planes = frustumPlanes(cullingView, cullingProjection);
    if (meshInsideFrustum(5, plane, planes)) {
        mesh(5, plane);
    }
    const mat4 rock = translate(mat4(1), vec3(25.92f, 18.27f, 11.75f));
    if (meshInsideFrustum(6, rock, planes)) {
        mesh(6, rock);
    }

    glUniform1i(1, 2);
    glBindVertexArray(vao);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, indirectBuffer);
    glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, nullptr, 5, 0);
    if (timingView >= 0) {
        endGpuPass(GpuPass::GeometryInstances, timingView);
    }

    if (!shadowPass && !depthPass) {
        if (timingView >= 0) {
            beginGpuPass(GpuPass::GeometryFireflies, timingView);
        }
        for (int id : ids) {
            auto& firefly = Framework::frame.lights[id];
            u(geo, "emission", vec3(firefly.colorIntensity) * firefly.colorIntensity.w);
            mesh(8, firefly.model);
        }
        if (timingView >= 0) {
            endGpuPass(GpuPass::GeometryFireflies, timingView);
        }
    }
}

void full() {
    glBindVertexArray(screenVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

void buildPyramid(MyTerrain* terrain, mat4 view, mat4 projection, mat4 plane) {
    dispatch(view, projection, false, false, true);

    glBindFramebuffer(GL_FRAMEBUFFER, pyramid.f);
    glViewport(0, 0, pyramid.w, pyramid.h);
    glEnable(GL_DEPTH_TEST);
    glClear(GL_DEPTH_BUFFER_BIT);
    geometry(terrain, view, projection, plane, false, true, {}, view, projection);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glUseProgram(reduce);
    for (int i = 0; i < pyramid.levels; i++) {
        const int width = std::max(1, pyramid.w >> i);
        const int height = std::max(1, pyramid.h >> i);
        glBindTextureUnit(0, i == 0 ? pyramid.depth : pyramid.tex);
        glBindImageTexture(0, pyramid.tex, i, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
        u(reduce, "level", i - 1);
        glDispatchCompute((width + 7) / 8, (height + 7) / 8, 1);
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
    }
}

void cascades(MyTerrain* terrain, mat4 view, mat4 projection, mat4 plane, bool renderShadows) {
    const float ends[] = {1, 50, 200, 500};
    const mat4 inverseProjection = inverse(projection);

    for (int cascade = 0; cascade < 3; cascade++) {
        vec3 corners[8];
        vec3 center(0);
        int cornerIndex = 0;

        for (int z = 0; z < 2; z++) {
            for (int y = -1; y <= 1; y += 2) {
                for (int x = -1; x <= 1; x += 2) {
                    const vec4 rayClip = inverseProjection * vec4(x, y, 1, 1);
                    const vec3 ray = vec3(rayClip) / rayClip.w;
                    const vec3 cornerView = ray * (ends[cascade + z] / -ray.z);
                    corners[cornerIndex] = vec3(inverse(view) * vec4(cornerView, 1));
                    center += corners[cornerIndex++];
                }
            }
        }

        center /= 8.f;
        float radius = 0;
        for (const auto& corner : corners) {
            radius = std::max(radius, length(corner - center));
        }
        radius = std::ceil(radius);

        const mat4 lightView = lookAt(
            center + normalize(vec3(.4, .5, .8)) * (radius + 400),
            center,
            vec3(0, 1, 0));
        const mat4 lightProjection = ortho(
            -radius, radius, -radius, radius, 1.f, 2 * radius + 800);
        shadowVP[cascade] = lightProjection * lightView;
        if (!renderShadows) {
            continue;
        }
        dispatch(lightView, lightProjection, false, true, false);

        glBindFramebuffer(GL_FRAMEBUFFER, shadowF);
        glFramebufferTextureLayer(
            GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadowTex, 0, cascade);
        glViewport(0, 0, 2048, 2048);
        glEnable(GL_DEPTH_TEST);
        glClear(GL_DEPTH_BUFFER_BIT);
        geometry(
            terrain, lightView, lightProjection, plane, true, false, {},
            lightView, lightProjection, false);
    }
}

}  // namespace

bool outdoorInitialize(GLuint) {
    try {
        geo = program("student_geometry.vert", "student_geometry.frag");
        lightProg = program("student_screen.vert", "student_lighting.frag");
        post = program("student_screen.vert", "student_post.frag");
        cull = program("student_cull.comp");
        reduce = program("student_reduce.comp");

        const char* obj[] = {
            "grassB.obj",
            "bush01_lod2.obj",
            "bush05_lod2.obj",
            "Medieval_Building_LowPoly/medieval_building_lowpoly_2.obj",
            "Medieval_Building_LowPoly/medieval_building_lowpoly_1.obj",
            "airplane.obj",
            "MagicRock/magicRock.obj",
        };
        for (int i = 0; i < 7; i++) {
            load(i, obj[i]);
        }
        load(8, "cube.obj");

        const char* maps[] = {
            "grassB_albedo.png",
            "bush01.png",
            "bush05.png",
            "Medieval_Building_LowPoly/Medieval_Building_LowPoly_V2_Albedo_small.png",
            "Medieval_Building_LowPoly/Medieval_Building_LowPoly_V1_Albedo_small.png",
            "Airplane_smooth_DefaultMaterial_BaseMap.jpg",
            "MagicRock/StylMagicRocks_AlbedoTransparency.png",
            "MagicRock/StylMagicRocks_NormalOpenGL.png",
        };
        for (int i = 0; i < 8; i++) {
            textures[i] = texture(maps[i]);
        }

        const char* samples[] = {
            "poissonPoints_621043_after.ppd2",
            "poissonPoints_1010.ppd2",
            "poissonPoints_2797.ppd2",
            "cityLots_sub_0.ppd2",
            "cityLots_sub_1.ppd2",
        };
        for (int i = 0; i < 5; i++) {
            populate(i, samples[i]);
        }

        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        buffer(vbo, GL_ARRAY_BUFFER, verts.size() * sizeof(Vertex), verts.data(), GL_STATIC_DRAW);
        buffer(ebo, GL_ELEMENT_ARRAY_BUFFER, indices.size() * 4, indices.data(), GL_STATIC_DRAW);
        for (int i = 0; i < 4; i++) {
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(
                i, i < 2 ? 3 : i == 2 ? 2 : 1, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                (void*)(i == 0 ? offsetof(Vertex, p)
                               : i == 1 ? offsetof(Vertex, n)
                                        : i == 2 ? offsetof(Vertex, uv) : offsetof(Vertex, type)));
        }

        buffer(
            instanceBuffer, GL_SHADER_STORAGE_BUFFER, instances.size() * sizeof(Instance),
            instances.data(), GL_STATIC_DRAW);
        buffer(
            visibleBuffer, GL_SHADER_STORAGE_BUFFER, instances.size() * 4, nullptr, GL_DYNAMIC_DRAW);
        buffer(
            indirectBuffer, GL_DRAW_INDIRECT_BUFFER, sizeof(commands), commands, GL_DYNAMIC_DRAW);
        buffer(
            lightsBuffer, GL_SHADER_STORAGE_BUFFER, 1000 * sizeof(Light), nullptr, GL_DYNAMIC_DRAW);

        glGenVertexArrays(1, &screenVAO);
        glGenTextures(1, &shadowTex);
        glBindTexture(GL_TEXTURE_2D_ARRAY, shadowTex);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_DEPTH_COMPONENT32F, 2048, 2048, 3);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        glGenFramebuffers(1, &shadowF);
        glBindFramebuffer(GL_FRAMEBUFFER, shadowF);
        glFramebufferTextureLayer(
            GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadowTex, 0, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        check();
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return true;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return false;
    }
}

void outdoorGui(INANOA::MyCameraManager* cameras) {
    for (int i = 0; i < 3; i++) {
        if (i) {
            ImGui::SameLine();
        }
        if (ImGui::Button(i == 0 ? "Teleport 0" : i == 1 ? "Teleport 1" : "Teleport 2")) {
            cameras->teleport(i);
        }
    }

    ImGui::Checkbox("Normal mapping", &normalOn);
    ImGui::Checkbox("Cascade shadows", &shadows);
    ImGui::Checkbox("Cascade visualization", &cascadeColor);
    ImGui::Checkbox("Occlusion culling", &occlusion);
    ImGui::Checkbox("Fireflies", &fireflies);
    ImGui::Checkbox("Bloom", &bloom);
    ImGui::SliderInt("Firefly count", &Framework::frame.lightCount, 4, 1000);
    ImGui::Checkbox("Depth mipmap (god view)", &depthDebug);
    ImGui::SliderInt("Mip level", &mip, 0, std::max(0, pyramid.levels - 1));

    const char* names[] = {
        "Final", "World position", "World normal", "Ambient", "Diffuse", "Specular"};
    ImGui::Combo("G-buffer", &debug, names, 6);
    ImGui::Text("Visible fireflies: %d", lightCount);
    if (ImGui::Checkbox("GPU timings", &gpuTiming)) {
        ++gpuTimingGeneration;
        gpuTimingSamples = 0;
        gpuTimingSkipped = 0;
        gpuTimes.fill(0);
    }
    if (gpuTiming) {
        if (!gpuTimingSupported) {
            ImGui::TextUnformatted("GPU timestamp queries unavailable");
        } else if (gpuTimingSamples == 0) {
            ImGui::TextUnformatted("Waiting for GPU timings...");
        } else {
            static const char* labels[] = {
                "Depth prepass + Hi-Z", "Shadows", "Instance culling",
                "Geometry", "  Terrain", "  Scene meshes", "  Fireflies",
                "Lighting", "Bloom"};
            ImGui::TextUnformatted("GPU ms/frame (smoothed; active views)");
            for (int i = 0; i < gpuPassCount; ++i) {
                ImGui::Text("%s: %.3f ms", labels[i], gpuTimes[i]);
            }
        }
        if (gpuTimingSkipped > 0) {
            ImGui::Text("Skipped timing frames: %u", gpuTimingSkipped);
        }
    }
}

void outdoorRender(
    MyTerrain* terrain, ViewFrustumSceneObject* frustum, INANOA::MyCameraManager* cameras) {
    const auto playerViewport = cameras->playerViewport();
    if (playerViewport.z < 1 || playerViewport.w < 1) {
        return;
    }
    beginGpuFrame();

    const mat4 playerView = cameras->playerViewMatrix();
    const mat4 playerProjection = cameras->playerProjectionMatrix();
    const mat4 plane = cameras->airplaneModelMatrix();

    const auto visibleLights = fireflies
        ? Framework::visibleFireflies(playerProjection * playerView)
        : std::vector<int>{};
    lightCount = static_cast<int>(visibleLights.size());

    std::vector<Light> lights;
    for (int id : visibleLights) {
        auto& light = Framework::frame.lights[id];
        lights.push_back({light.positionRadius, light.colorIntensity});
    }
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, lightsBuffer);
    if (!lights.empty()) {
        glBufferSubData(
            GL_SHADER_STORAGE_BUFFER, 0, lights.size() * sizeof(Light), lights.data());
    }
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, lightsBuffer);

    beginGpuPass(GpuPass::DepthPyramid);
    resizePyramid(playerViewport.z, playerViewport.w);
    buildPyramid(terrain, playerView, playerProjection, plane);
    endGpuPass(GpuPass::DepthPyramid);
    if (shadows || cascadeColor) {
        beginGpuPass(GpuPass::Shadows);
        cascades(terrain, playerView, playerProjection, plane, shadows);
        endGpuPass(GpuPass::Shadows);
    }

    // Both scene views use the same player-visible instances.
    beginGpuPass(GpuPass::Culling);
    dispatch(playerView, playerProjection, occlusion, false, false);
    endGpuPass(GpuPass::Culling);

    Framework::rawDebug = debug != 0 || depthDebug;
    for (int viewIndex = cameras->playerOnly() ? 1 : 0; viewIndex < 2; viewIndex++) {
        const auto viewport = viewIndex ? playerViewport : cameras->godViewport();
        if (viewport.z < 1 || viewport.w < 1) {
            continue;
        }

        const mat4 view = viewIndex ? playerView : cameras->godViewMatrix();
        const mat4 projection = viewIndex ? playerProjection : cameras->godProjectionMatrix();

        beginGpuPass(GpuPass::Geometry, viewIndex);
        auto& targetView = views[viewIndex];
        resize(targetView, viewport.z, viewport.w);
        glBindFramebuffer(GL_FRAMEBUFFER, targetView.g);
        glViewport(0, 0, viewport.z, viewport.w);
        glEnable(GL_DEPTH_TEST);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        geometry(
            terrain, view, projection, plane, false, false, visibleLights,
            playerView, playerProjection, true, viewIndex);
        endGpuPass(GpuPass::Geometry, viewIndex);

        beginGpuPass(GpuPass::Lighting, viewIndex);
        glDisable(GL_DEPTH_TEST);
        glBindFramebuffer(GL_FRAMEBUFFER, targetView.litF);
        glUseProgram(lightProg);
        for (int i = 0; i < 5; i++) {
            glBindTextureUnit(i, targetView.tex[i]);
        }
        glBindTextureUnit(5, shadowTex);
        u(lightProg, "eye", vec3(inverse(view)[3]));
        u(lightProg, "playerViewProjection", playerProjection * playerView);
        u(lightProg, "clipShadowsToPlayerView", viewIndex == 0);
        glUniformMatrix4fv(
            loc(lightProg, "shadowVP[0]"), 3, GL_FALSE, value_ptr(shadowVP[0]));
        u(lightProg, "lightCount", lightCount);
        u(lightProg, "shadows", shadows);
        u(lightProg, "cascadeColor", cascadeColor);
        u(lightProg, "debugMode", debug);
        full();
        endGpuPass(GpuPass::Lighting, viewIndex);

        glUseProgram(post);
        if (bloom && debug == 0) {
            beginGpuPass(GpuPass::Bloom, viewIndex);
            glViewport(
                0, 0, std::max(1, viewport.z / 2), std::max(1, viewport.w / 2));
            for (int i = 0; i < 6; i++) {
                glBindFramebuffer(GL_FRAMEBUFFER, targetView.blurF[i % 2]);
                glBindTextureUnit(0, i == 0 ? targetView.lit : targetView.blur[1 - i % 2]);
                u(post, "mode", i == 0 ? 1 : 2);
                u(post, "axis", i % 2 ? vec2(0, 1) : vec2(1, 0));
                full();
            }
            endGpuPass(GpuPass::Bloom, viewIndex);
        }

        glBindFramebuffer(GL_FRAMEBUFFER, Framework::outputFbo);
        glViewport(viewport.x, viewport.y, viewport.z, viewport.w);
        if (viewIndex == 0 && depthDebug) {
            glBindTextureUnit(0, pyramid.tex);
            u(post, "mode", 3);
            u(post, "invProjection", inverse(playerProjection));
            u(post, "mip", std::min(mip, pyramid.levels - 1));
        } else {
            glBindTextureUnit(0, targetView.lit);
            glBindTextureUnit(1, targetView.blur[1]);
            u(post, "mode", 0);
            u(post, "bloom", bloom && debug == 0);
            u(post, "rawOutput", depthDebug && debug == 0);
        }
        full();

        if (viewIndex == 0 && !depthDebug) {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, targetView.g);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, Framework::outputFbo);
            glBlitFramebuffer(
                0, 0, viewport.z, viewport.w,
                viewport.x, viewport.y, viewport.x + viewport.z, viewport.y + viewport.w,
                GL_DEPTH_BUFFER_BIT, GL_NEAREST);
            glBindFramebuffer(GL_FRAMEBUFFER, Framework::outputFbo);
            glEnable(GL_DEPTH_TEST);
            defaultShaderProgram->useProgram();
            glUniformMatrix4fv(7, 1, GL_FALSE, value_ptr(view));
            glUniformMatrix4fv(8, 1, GL_FALSE, value_ptr(projection));
            glUniform1i(1, 0);
            frustum->sceneObject()->update();
        }
    }

    glEnable(GL_DEPTH_TEST);
    endGpuFrame();
}

void outdoorDestroy() {
    if (gpuTimingInitialized) {
        for (auto& frame : gpuFrames) {
            glDeleteQueries(static_cast<GLsizei>(frame.queries.size()), frame.queries.data());
        }
    }
    for (auto& targetView : views) {
        freeTarget(targetView);
    }
    glDeleteFramebuffers(1, &pyramid.f);
    glDeleteTextures(1, &pyramid.depth);
    glDeleteTextures(1, &pyramid.tex);
    glDeleteFramebuffers(1, &shadowF);
    glDeleteTextures(1, &shadowTex);
    glDeleteTextures(8, textures);

    for (auto programHandle : {geo, lightProg, post, cull, reduce}) {
        glDeleteProgram(programHandle);
    }

    GLuint buffers[] = {vbo, ebo, instanceBuffer, visibleBuffer, indirectBuffer, lightsBuffer};
    glDeleteBuffers(6, buffers);
    glDeleteVertexArrays(1, &vao);
    glDeleteVertexArrays(1, &screenVAO);
}

void outdoorSmokeConfigure(int frame, INANOA::MyCameraManager*) {
    if (frame == 0) {
        gpuTiming = true;
    }
}

bool outdoorSmokeCheck(int) {
    return glGetError() == GL_NO_ERROR;
}

void outdoorReset() {}
