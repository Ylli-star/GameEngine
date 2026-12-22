#include "Renderer.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
const char* cubeVertexShader = R"GLSL(
#version 330 core
layout (location = 0) in vec3 aPosition;
layout (location = 1) in vec3 aNormal;
uniform mat4 uModel;
uniform mat3 uNormalMatrix;
uniform mat4 uViewProjection;
out vec3 vNormal;
out vec3 vWorldPosition;
void main() {
    vec4 world = uModel * vec4(aPosition, 1.0);
    vWorldPosition = world.xyz;
    vNormal = uNormalMatrix * aNormal;
    gl_Position = uViewProjection * world;
}
)GLSL";

const char* cubeFragmentShader = R"GLSL(
#version 330 core
in vec3 vNormal;
in vec3 vWorldPosition;
uniform vec3 uColor;
uniform vec3 uCameraPosition;
uniform float uSelectionOutline;
uniform float uEmissive;
uniform int uLightCount;
// w = 0 for directional, 1 for point. Point uses xyz as world position.
uniform vec4 uLightPositionType[8];
// xyz = incoming light direction (directional), w = intensity.
uniform vec4 uLightDirectionIntensity[8];
// rgb = radiance color, w = point light range.
uniform vec4 uLightColorRange[8];
out vec4 FragColor;
void main() {
    if (uSelectionOutline > 0.5) { FragColor = vec4(0.30, 0.95, 1.0, 1.0); return; }
    if (uEmissive > 0.5) { FragColor = vec4(uColor, 1.0); return; }
    vec3 n = normalize(vNormal);
    vec3 viewDir = normalize(uCameraPosition - vWorldPosition);
    vec3 lighting = vec3(0.16); // neutral ambient so unlit surfaces remain visible
    for (int i = 0; i < uLightCount; ++i) {
        vec3 lightDir;
        float attenuation = 1.0;
        if (uLightPositionType[i].w > 0.5) {
            vec3 difference = uLightPositionType[i].xyz - vWorldPosition;
            float distanceToLight = length(difference);
            lightDir = distanceToLight > 0.001 ? difference / distanceToLight : vec3(0.0, 1.0, 0.0);
            float range = max(uLightColorRange[i].w, 0.1);
            float fade = clamp(1.0 - distanceToLight / range, 0.0, 1.0);
            attenuation = fade * fade / (1.0 + 0.07 * distanceToLight + 0.017 * distanceToLight * distanceToLight);
        } else {
            lightDir = normalize(uLightDirectionIntensity[i].xyz);
        }
        float diffuse = max(dot(n, lightDir), 0.0);
        vec3 halfway = normalize(lightDir + viewDir);
        float specular = diffuse > 0.0 ? pow(max(dot(n, halfway), 0.0), 48.0) : 0.0;
        lighting += uLightColorRange[i].rgb * uLightDirectionIntensity[i].w * attenuation *
                    (vec3(diffuse) + vec3(0.16 * specular));
    }
    // A studio preview light keeps pre-existing scenes legible until a light is added.
    if (uLightCount == 0) lighting += vec3(0.72 * max(dot(n, normalize(vec3(-0.45, 0.9, 0.65))), 0.0));
    FragColor = vec4(clamp(uColor * lighting, 0.0, 1.0), 1.0);
}
)GLSL";

// The grid is calculated per pixel on y=0 instead of drawing a finite mesh.
// One fullscreen triangle covers the viewport; each fragment finds its world-space
// intersection with the ground and uses screen-space derivatives for crisp lines.
const char* infiniteGridVertexShader = R"GLSL(
#version 330 core
out vec2 vNdc;
void main() {
    // Fullscreen triangle, no vertex buffer needed (OpenGL 3.3 core needs a VAO).
    vec2 positions[3] = vec2[3](
        vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    vNdc = positions[gl_VertexID];
    gl_Position = vec4(vNdc, 0.0, 1.0);
}
)GLSL";

const char* infiniteGridFragmentShader = R"GLSL(
#version 330 core
in vec2 vNdc;
uniform mat4 uInverseViewProjection;
uniform mat4 uViewProjection;
uniform vec3 uCameraPosition;
out vec4 FragColor;

// fwidth makes a line approximately one screen pixel wide at any zoom level.
float gridLine(vec2 coordinates) {
    vec2 derivative = max(fwidth(coordinates), vec2(1e-5));
    vec2 cell = abs(fract(coordinates - 0.5) - 0.5) / derivative;
    return 1.0 - clamp(min(cell.x, cell.y), 0.0, 1.0);
}

void main() {
    vec4 nearH = uInverseViewProjection * vec4(vNdc, -1.0, 1.0);
    vec4 farH  = uInverseViewProjection * vec4(vNdc,  1.0, 1.0);
    vec3 nearWorld = nearH.xyz / nearH.w;
    vec3 farWorld  = farH.xyz  / farH.w;

    // Ignore sky and rays that do not hit y=0 inside the camera frustum.
    float dy = farWorld.y - nearWorld.y;
    if (abs(dy) < 1e-6) discard;
    float t = -nearWorld.y / dy;
    if (t <= 0.0 || t >= 1.0) discard;
    vec3 world = mix(nearWorld, farWorld, t);

    // Fade out subpixel subdivisions before they turn into distant moiré.
    float pixelFootprint = max(fwidth(world.x), fwidth(world.z));
    float fineVisibility = 1.0 - smoothstep(0.25, 1.0, pixelFootprint);
    float majorVisibility = 1.0 - smoothstep(2.5, 10.0, pixelFootprint);
    float fine = gridLine(world.xz) * fineVisibility; // 1-unit subdivisions
    float major = gridLine(world.xz / 10.0) * majorVisibility; // every 10 units
    float fineWeight = fine * 0.29;
    float majorWeight = major * 0.62;
    float opacity = max(fineWeight, majorWeight);
    vec3 color = mix(vec3(0.31, 0.39, 0.51), vec3(0.44, 0.51, 0.63),
                     clamp(major, 0.0, 1.0));

    // World axes. X is red (z=0), Z is blue (x=0).
    float xAxis = 1.0 - smoothstep(0.4, 1.4,
        abs(world.z) / max(fwidth(world.z), 1e-5));
    float zAxis = 1.0 - smoothstep(0.4, 1.4,
        abs(world.x) / max(fwidth(world.x), 1e-5));
    if (xAxis > opacity) { color = vec3(0.94, 0.31, 0.31); opacity = xAxis; }
    if (zAxis > opacity) { color = vec3(0.22, 0.48, 1.0); opacity = zAxis; }

    // Fade into the viewport background before the far clip plane. This gives
    // an effectively endless floor with no fixed square boundary or pop-in.
    float distanceToCamera = length(world.xz - uCameraPosition.xz);
    float fade = 1.0 - smoothstep(25.0, 220.0, distanceToCamera);
    opacity *= fade;
    if (opacity < 0.012) discard;

    // Write the *actual ground-plane depth*, so cubes in front of the grid
    // are drawn normally and objects below y=0 are occluded correctly.
    vec4 clip = uViewProjection * vec4(world, 1.0);
    gl_FragDepth = clamp(clip.z / clip.w * 0.5 + 0.5, 0.0, 1.0);
    FragColor = vec4(color, opacity);
}
)GLSL";

const char* gridVertexShader = R"GLSL(
#version 330 core
layout (location = 0) in vec3 aPosition;
layout (location = 1) in vec3 aColor;
uniform mat4 uViewProjection;
out vec3 vColor;
void main() {
    vColor = aColor;
    gl_Position = uViewProjection * vec4(aPosition, 1.0);
}
)GLSL";

const char* gridFragmentShader = R"GLSL(
#version 330 core
in vec3 vColor;
out vec4 FragColor;
void main() { FragColor = vec4(vColor, 1.0); }
)GLSL";

GLuint compileShader(GLenum type, const char* code) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &code, nullptr);
    glCompileShader(shader);
    GLint success = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        char log[1024] = {};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        glDeleteShader(shader);
        throw std::runtime_error(std::string("GLSL compilation failed: ") + log);
    }
    return shader;
}

GLuint linkProgram(const char* vertex, const char* fragment) {
    const GLuint vs = compileShader(GL_VERTEX_SHADER, vertex);
    GLuint fs = 0;
    try {
        fs = compileShader(GL_FRAGMENT_SHADER, fragment);
    } catch (...) {
        glDeleteShader(vs);
        throw;
    }
    const GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint success = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        char log[1024] = {};
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        glDeleteProgram(program);
        throw std::runtime_error(std::string("Shader link failed: ") + log);
    }
    return program;
}

// Exactly 24 unique face vertices (4 per face), indexed by 36 elements.
// Normal is per-face, preserving hard cube edges for Blinn-Phong shading.
constexpr float cubeVertices[] = {
    // +Z
    -0.5f,-0.5f, 0.5f, 0,0,1,  0.5f,-0.5f, 0.5f, 0,0,1,
     0.5f, 0.5f, 0.5f, 0,0,1, -0.5f, 0.5f, 0.5f, 0,0,1,
    // -Z
     0.5f,-0.5f,-0.5f, 0,0,-1, -0.5f,-0.5f,-0.5f, 0,0,-1,
    -0.5f, 0.5f,-0.5f, 0,0,-1,  0.5f, 0.5f,-0.5f, 0,0,-1,
    // +X
     0.5f,-0.5f, 0.5f, 1,0,0,  0.5f,-0.5f,-0.5f, 1,0,0,
     0.5f, 0.5f,-0.5f, 1,0,0,  0.5f, 0.5f, 0.5f, 1,0,0,
    // -X
    -0.5f,-0.5f,-0.5f, -1,0,0, -0.5f,-0.5f, 0.5f, -1,0,0,
    -0.5f, 0.5f, 0.5f, -1,0,0, -0.5f, 0.5f,-0.5f, -1,0,0,
    // +Y
    -0.5f, 0.5f, 0.5f, 0,1,0,  0.5f, 0.5f, 0.5f, 0,1,0,
     0.5f, 0.5f,-0.5f, 0,1,0, -0.5f, 0.5f,-0.5f, 0,1,0,
    // -Y
    -0.5f,-0.5f, 0.5f, 0,-1,0, -0.5f,-0.5f,-0.5f, 0,-1,0,
     0.5f,-0.5f,-0.5f, 0,-1,0,  0.5f,-0.5f, 0.5f, 0,-1,0,
};
constexpr unsigned int cubeIndices[] = {
    0,1,2,0,2,3, 4,5,6,4,6,7, 8,9,10,8,10,11,
    12,13,14,12,14,15, 16,17,18,16,18,19, 20,21,22,20,22,23
};

constexpr float planeVertices[] = {
    -0.5f, 0.0f, -0.5f, 0, 1, 0,
     0.5f, 0.0f, -0.5f, 0, 1, 0,
     0.5f, 0.0f,  0.5f, 0, 1, 0,
    -0.5f, 0.0f,  0.5f, 0, 1, 0
};
constexpr unsigned int planeIndices[] = {0, 2, 1, 0, 3, 2};

// Procedural UV sphere: radius 0.5, face normals from unit position.
void makeSphere(std::vector<float>& vertices, std::vector<unsigned int>& indices) {
    constexpr int latitude = 20;
    constexpr int longitude = 28;
    constexpr float pi = 3.14159265358979323846f;
    for (int row = 0; row <= latitude; ++row) {
        const float theta = pi * static_cast<float>(row) / latitude;
        for (int column = 0; column <= longitude; ++column) {
            const float phi = 2.f * pi * static_cast<float>(column) / longitude;
            const float nx = std::sin(theta) * std::cos(phi);
            const float ny = std::cos(theta);
            const float nz = std::sin(theta) * std::sin(phi);
            const float values[] = {nx * 0.5f, ny * 0.5f, nz * 0.5f, nx, ny, nz};
            vertices.insert(vertices.end(), std::begin(values), std::end(values));
        }
    }
    for (int row = 0; row < latitude; ++row) {
        for (int column = 0; column < longitude; ++column) {
            const unsigned int a = row * (longitude + 1) + column;
            const unsigned int b = a + longitude + 1;
            indices.insert(indices.end(), {a, a + 1, b, b, a + 1, b + 1});
        }
    }
}

bool intersectSphere(glm::vec3 origin, glm::vec3 ray, float& hit) {
    const float a = glm::dot(ray, ray);
    if (a < 1e-14f) return false;
    const float b = 2.0f * glm::dot(origin, ray);
    const float c = glm::dot(origin, origin) - 0.25f;
    const float d = b * b - 4 * a * c;
    if (d < 0) return false;
    const float root = std::sqrt(d);
    const float t1 = (-b - root) / (2 * a);
    const float t2 = (-b + root) / (2 * a);
    if (t2 < 0) return false;
    hit = t1 >= 0 ? t1 : t2;
    return true;
}

bool intersectPlane(glm::vec3 origin, glm::vec3 ray, float& hit) {
    if (std::abs(ray.y) < 1e-7f) return false;
    const float t = -origin.y / ray.y;
    if (t < 0) return false;
    const glm::vec3 point = origin + t * ray;
    if (std::abs(point.x) > 0.5f || std::abs(point.z) > 0.5f) return false;
    hit = t;
    return true;
}

// Double-sided ray/triangle intersection. Used only when user clicks in viewport.
bool intersectMesh(const PrimitiveMesh& mesh, glm::vec3 origin, glm::vec3 ray, float& bestHit) {
    bool found = false;
    bestHit = 1e7f;
    for (std::size_t k = 0; k + 2 < mesh.indices.size(); k += 3) {
        const auto point = [&mesh](std::uint32_t id) -> glm::vec3 {
            const std::size_t base = static_cast<std::size_t>(id) * 6u;
            return {mesh.vertices[base], mesh.vertices[base+1], mesh.vertices[base+2]};
        };
        const glm::vec3 a=point(mesh.indices[k]), b=point(mesh.indices[k+1]), c=point(mesh.indices[k+2]);
        const glm::vec3 edge1=b-a, edge2=c-a;
        const glm::vec3 h=glm::cross(ray,edge2);
        const float determinant=glm::dot(edge1,h);
        if (std::abs(determinant)<1e-8f) continue;
        const float inv=1.f/determinant;
        const glm::vec3 s=origin-a;
        const float u=inv*glm::dot(s,h);
        if (u<0.f || u>1.f) continue;
        const glm::vec3 q=glm::cross(s,edge1);
        const float v=inv*glm::dot(ray,q);
        if (v<0.f || u+v>1.f) continue;
        const float t=inv*glm::dot(edge2,q);
        if (t>=0.f && t<bestHit) {bestHit=t;found=true;}
    }
    return found;
}

glm::mat4 modelMatrix(const SceneObject& object) {
    glm::mat4 model(1.0f);
    model = glm::translate(model, glm::vec3(object.position.x, object.position.y, object.position.z));
    model = glm::rotate(model, glm::radians(object.rotation.x), glm::vec3(1, 0, 0));
    model = glm::rotate(model, glm::radians(object.rotation.y), glm::vec3(0, 1, 0));
    model = glm::rotate(model, glm::radians(object.rotation.z), glm::vec3(0, 0, 1));
    model = glm::scale(model, glm::vec3(object.scale.x, object.scale.y, object.scale.z));
    return model;
}

glm::vec3 cameraEye(float radius, float pitch, float yaw) {
    return glm::vec3(radius * std::cos(pitch) * std::sin(yaw),
                     radius * std::sin(pitch),
                     radius * std::cos(pitch) * std::cos(yaw));
}

bool intersectCube(const glm::vec3& origin, const glm::vec3& direction, float& distance) {
    float minT = 0.0f, maxT = 1e7f;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-8f) {
            if (origin[axis] < -0.5f || origin[axis] > 0.5f) return false;
        } else {
            float a = (-0.5f - origin[axis]) / direction[axis];
            float b = ( 0.5f - origin[axis]) / direction[axis];
            if (a > b) std::swap(a, b);
            minT = std::max(minT, a);
            maxT = std::min(maxT, b);
            if (maxT < minT) return false;
        }
    }
    distance = minT;
    return true;
}

} // namespace

Renderer::~Renderer() { destroy(); }

void Renderer::destroy() {
    for (auto& item : additionalPrimitives_) {
        auto& mesh = item.second;
        if (mesh.ebo) glDeleteBuffers(1, &mesh.ebo);
        if (mesh.vbo) glDeleteBuffers(1, &mesh.vbo);
        if (mesh.vao) glDeleteVertexArrays(1, &mesh.vao);
    }
    additionalPrimitives_.clear();
    if (cubeIndexBuffer_) glDeleteBuffers(1, &cubeIndexBuffer_);
    if (sphereIndexBuffer_) glDeleteBuffers(1, &sphereIndexBuffer_);
    if (sphereVertexBuffer_) glDeleteBuffers(1, &sphereVertexBuffer_);
    if (sphereVertexArray_) glDeleteVertexArrays(1, &sphereVertexArray_);
    if (planeIndexBuffer_) glDeleteBuffers(1, &planeIndexBuffer_);
    if (planeVertexBuffer_) glDeleteBuffers(1, &planeVertexBuffer_);
    if (planeVertexArray_) glDeleteVertexArrays(1, &planeVertexArray_);
    if (cubeVertexBuffer_) glDeleteBuffers(1, &cubeVertexBuffer_);
    if (gridVertexBuffer_) glDeleteBuffers(1, &gridVertexBuffer_);
    if (cubeVertexArray_) glDeleteVertexArrays(1, &cubeVertexArray_);
    if (gridVertexArray_) glDeleteVertexArrays(1, &gridVertexArray_);
    if (cubeProgram_) glDeleteProgram(cubeProgram_);
    if (gridProgram_) glDeleteProgram(gridProgram_);
    if (infiniteGridProgram_) glDeleteProgram(infiniteGridProgram_);
    if (fullscreenVertexArray_) glDeleteVertexArrays(1, &fullscreenVertexArray_);
    if (depthBuffer_) glDeleteRenderbuffers(1, &depthBuffer_);
    if (colorTexture_) glDeleteTextures(1, &colorTexture_);
    if (frameBuffer_) glDeleteFramebuffers(1, &frameBuffer_);
}

void Renderer::initialize() {
    cubeProgram_ = linkProgram(cubeVertexShader, cubeFragmentShader);
    gridProgram_ = linkProgram(gridVertexShader, gridFragmentShader);
    infiniteGridProgram_ = linkProgram(infiniteGridVertexShader, infiniteGridFragmentShader);
    meshUniforms_.model = glGetUniformLocation(cubeProgram_, "uModel");
    meshUniforms_.normalMatrix = glGetUniformLocation(cubeProgram_, "uNormalMatrix");
    meshUniforms_.viewProjection = glGetUniformLocation(cubeProgram_, "uViewProjection");
    meshUniforms_.camera = glGetUniformLocation(cubeProgram_, "uCameraPosition");
    meshUniforms_.color = glGetUniformLocation(cubeProgram_, "uColor");
    meshUniforms_.selection = glGetUniformLocation(cubeProgram_, "uSelectionOutline");
    meshUniforms_.emissive = glGetUniformLocation(cubeProgram_, "uEmissive");
    meshUniforms_.count = glGetUniformLocation(cubeProgram_, "uLightCount");
    meshUniforms_.positionType = glGetUniformLocation(cubeProgram_, "uLightPositionType[0]");
    meshUniforms_.directionIntensity = glGetUniformLocation(cubeProgram_, "uLightDirectionIntensity[0]");
    meshUniforms_.colorRange = glGetUniformLocation(cubeProgram_, "uLightColorRange[0]");
    floorUniforms_.inverseViewProjection = glGetUniformLocation(infiniteGridProgram_, "uInverseViewProjection");
    floorUniforms_.viewProjection = glGetUniformLocation(infiniteGridProgram_, "uViewProjection");
    floorUniforms_.camera = glGetUniformLocation(infiniteGridProgram_, "uCameraPosition");
    gridViewProjection_ = glGetUniformLocation(gridProgram_, "uViewProjection");
    glGenVertexArrays(1, &fullscreenVertexArray_);

    // New procedural primitives share the position/normal vertex format.
    for (const std::string type : {"cylinder", "cone", "capsule", "torus", "pyramid", "quad"}) {
        GpuPrimitive gpu;
        gpu.cpu = buildPrimitiveMesh(type);
        gpu.indices = static_cast<GLsizei>(gpu.cpu.indices.size());
        glGenVertexArrays(1, &gpu.vao);
        glGenBuffers(1, &gpu.vbo);
        glGenBuffers(1, &gpu.ebo);
        glBindVertexArray(gpu.vao);
        glBindBuffer(GL_ARRAY_BUFFER, gpu.vbo);
        glBufferData(GL_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(gpu.cpu.vertices.size() * sizeof(float)),
                     gpu.cpu.vertices.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gpu.ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(gpu.cpu.indices.size() * sizeof(std::uint32_t)),
                     gpu.cpu.indices.data(), GL_STATIC_DRAW);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                              reinterpret_cast<const void*>(3 * sizeof(float)));
        glEnableVertexAttribArray(1);
        glBindVertexArray(0);
        additionalPrimitives_.emplace(type, std::move(gpu));
    }

    glGenVertexArrays(1, &cubeVertexArray_);
    glGenBuffers(1, &cubeVertexBuffer_);
    glGenBuffers(1, &cubeIndexBuffer_);
    glBindVertexArray(cubeVertexArray_);
    glBindBuffer(GL_ARRAY_BUFFER, cubeVertexBuffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(cubeVertices), cubeVertices, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, cubeIndexBuffer_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(cubeIndices), cubeIndices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<const void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);

    // All primitive meshes use the same position + normal vertex layout.
    std::vector<float> sphereVertices;
    std::vector<unsigned int> sphereIndices;
    makeSphere(sphereVertices, sphereIndices);
    sphereIndexCount_ = static_cast<GLsizei>(sphereIndices.size());
    glGenVertexArrays(1, &sphereVertexArray_);
    glGenBuffers(1, &sphereVertexBuffer_);
    glGenBuffers(1, &sphereIndexBuffer_);
    glBindVertexArray(sphereVertexArray_);
    glBindBuffer(GL_ARRAY_BUFFER, sphereVertexBuffer_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sphereVertices.size() * sizeof(float)), sphereVertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sphereIndexBuffer_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(sphereIndices.size() * sizeof(unsigned int)), sphereIndices.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<const void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);

    glGenVertexArrays(1, &planeVertexArray_);
    glGenBuffers(1, &planeVertexBuffer_);
    glGenBuffers(1, &planeIndexBuffer_);
    glBindVertexArray(planeVertexArray_);
    glBindBuffer(GL_ARRAY_BUFFER, planeVertexBuffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(planeVertices), planeVertices, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, planeIndexBuffer_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(planeIndices), planeIndices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<const void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);

    // Only the vertical +Y reference line needs geometry. The XZ grid and
    // X/Z axes are generated procedurally in the fragment shader.
    const float grid[] = {
        0.0f, 0.0f, 0.0f, 0.20f, 0.96f, 0.43f,
        0.0f, 2.0f, 0.0f, 0.20f, 0.96f, 0.43f
    };
    gridVertexCount_ = 2;
    glGenVertexArrays(1, &gridVertexArray_);
    glGenBuffers(1, &gridVertexBuffer_);
    glBindVertexArray(gridVertexArray_);
    glBindBuffer(GL_ARRAY_BUFFER, gridVertexBuffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(grid), grid, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<const void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);

    glGenFramebuffers(1, &frameBuffer_);
    glGenTextures(1, &colorTexture_);
    glGenRenderbuffers(1, &depthBuffer_);
}

void Renderer::resize(int width, int height) {
    if (width_ == width && height_ == height) return;
    width_ = width;
    height_ = height;
    glBindTexture(GL_TEXTURE_2D, colorTexture_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width_, height_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glBindRenderbuffer(GL_RENDERBUFFER, depthBuffer_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width_, height_);

    glBindFramebuffer(GL_FRAMEBUFFER, frameBuffer_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTexture_, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depthBuffer_);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        throw std::runtime_error("OpenGL viewport framebuffer is incomplete");
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::render(const Scene& scene, int width, int height) {
    width = std::clamp(width, 1, 4096);
    height = std::clamp(height, 1, 4096);
    resize(width, height);
    glBindFramebuffer(GL_FRAMEBUFFER, frameBuffer_);
    glViewport(0, 0, width_, height_);
    glEnable(GL_DEPTH_TEST);
    glClearColor(0.075f, 0.091f, 0.122f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const glm::vec3 target(cameraTarget_.x, cameraTarget_.y, cameraTarget_.z);
    const glm::vec3 eye = cameraEye(radius_, pitch_, yaw_) + target;
    const glm::mat4 view = glm::lookAt(eye, target, glm::vec3(0, 1, 0));
    const glm::mat4 projection = glm::perspective(glm::radians(45.0f),
        static_cast<float>(width_) / static_cast<float>(height_), 0.1f, 1000.0f);
    const glm::mat4 viewProjection = projection * view;

    glUseProgram(cubeProgram_);
    glUniformMatrix4fv(meshUniforms_.viewProjection, 1, GL_FALSE, glm::value_ptr(viewProjection));
    glUniform3f(meshUniforms_.camera, eye.x, eye.y, eye.z);
    // Limit lights to 8 per viewport. Upload once per frame, not once per mesh.
    std::array<glm::vec4, 8> positionType{}, directionIntensity{}, colorRange{};
    int lightCount = 0;
    for (const auto& light : scene.objects()) {
        if (!light.visible || light.type != "light" || lightCount == 8) continue;
        const auto idx = static_cast<std::size_t>(lightCount++);
        const glm::mat4 orientation = glm::rotate(glm::rotate(glm::rotate(
            glm::mat4(1.0f), glm::radians(light.rotation.x), glm::vec3(1, 0, 0)),
            glm::radians(light.rotation.y), glm::vec3(0, 1, 0)),
            glm::radians(light.rotation.z), glm::vec3(0, 0, 1));
        const glm::vec3 direction = glm::normalize(glm::vec3(orientation * glm::vec4(0, 1, 0, 0)));
        positionType[idx] = glm::vec4(light.position.x, light.position.y, light.position.z,
                                       light.lightKind == "point" ? 1.0f : 0.0f);
        directionIntensity[idx] = glm::vec4(direction, light.intensity);
        colorRange[idx] = glm::vec4(light.color.x, light.color.y, light.color.z, light.range);
    }
    glUniform1i(meshUniforms_.count, lightCount);
    if (lightCount) {
        glUniform4fv(meshUniforms_.positionType, lightCount, glm::value_ptr(positionType[0]));
        glUniform4fv(meshUniforms_.directionIntensity, lightCount, glm::value_ptr(directionIntensity[0]));
        glUniform4fv(meshUniforms_.colorRange, lightCount, glm::value_ptr(colorRange[0]));
    }
    for (const SceneObject& object : scene.objects()) {
        if (!object.visible) continue;
        GLuint vao = 0;
        GLsizei elements = 0;
        if (object.type == "cube") { vao = cubeVertexArray_; elements = 36; }
        else if (object.type == "sphere") { vao = sphereVertexArray_; elements = sphereIndexCount_; }
        else if (object.type == "plane") { vao = planeVertexArray_; elements = 6; }
        else if (object.type == "light") { vao = sphereVertexArray_; elements = sphereIndexCount_; }
        else if (const auto it = additionalPrimitives_.find(object.type); it != additionalPrimitives_.end()) {
            vao = it->second.vao;
            elements = it->second.indices;
        } else continue;
        glBindVertexArray(vao);
        // Light gizmos are small emissive spheres; their scene scale is independent.
        const glm::mat4 model = object.type == "light"
            ? modelMatrix(object) * glm::scale(glm::mat4(1.0f), glm::vec3(0.26f))
            : modelMatrix(object);
        glUniformMatrix4fv(meshUniforms_.model, 1, GL_FALSE, glm::value_ptr(model));
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(model)));
        glUniformMatrix3fv(meshUniforms_.normalMatrix, 1, GL_FALSE, glm::value_ptr(normalMatrix));
        glUniform3f(meshUniforms_.color, object.color.x, object.color.y, object.color.z);
        glUniform1f(meshUniforms_.selection, 0.0f);
        glUniform1f(meshUniforms_.emissive, object.type == "light" ? 1.0f : 0.0f);
        glDrawElements(GL_TRIANGLES, elements, GL_UNSIGNED_INT, nullptr);

        if (scene.selected() && scene.selected()->id == object.id) {
            // Draw a cyan wire overlay slightly outside the surface; restore GL state.
            const glm::mat4 expanded = model * glm::scale(glm::mat4(1.0f), glm::vec3(1.035f));
            glUniformMatrix4fv(meshUniforms_.model, 1, GL_FALSE, glm::value_ptr(expanded));
            const glm::mat3 outlineNormal = glm::transpose(glm::inverse(glm::mat3(expanded)));
            glUniformMatrix3fv(meshUniforms_.normalMatrix, 1, GL_FALSE, glm::value_ptr(outlineNormal));
            glUniform1f(meshUniforms_.selection, 1.0f);
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
            glDrawElements(GL_TRIANGLES, elements, GL_UNSIGNED_INT, nullptr);
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        }
    }
    // Draw the infinite ground overlay after opaque geometry.
    // Render the floor after opaque meshes, without writing into the depth buffer.
    // This prevents grid lines from pre-empting or cutting into thin geometry.
    const glm::mat4 inverseViewProjection = glm::inverse(viewProjection);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(infiniteGridProgram_);
    glUniformMatrix4fv(floorUniforms_.inverseViewProjection,
                       1, GL_FALSE, glm::value_ptr(inverseViewProjection));
    glUniformMatrix4fv(floorUniforms_.viewProjection,
                       1, GL_FALSE, glm::value_ptr(viewProjection));
    glUniform3f(floorUniforms_.camera, eye.x, eye.y, eye.z);
    glBindVertexArray(fullscreenVertexArray_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisable(GL_BLEND);

    glUseProgram(gridProgram_);
    glUniformMatrix4fv(gridViewProjection_, 1, GL_FALSE, glm::value_ptr(viewProjection));
    glBindVertexArray(gridVertexArray_);
    glDrawArrays(GL_LINES, 0, gridVertexCount_);
    glDepthMask(GL_TRUE);

    glBindVertexArray(0);
    glUseProgram(0);
    glDisable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::orbit(float dx, float dy) {
    yaw_ += dx * 0.008f;
    pitch_ = std::clamp(pitch_ - dy * 0.008f, -1.45f, 1.45f);
}

void Renderer::pan(float deltaX, float deltaY, float viewportHeight) {
    const glm::vec3 forward = glm::normalize(-cameraEye(1.f, pitch_, yaw_));
    const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0,1,0)));
    const glm::vec3 up = glm::normalize(glm::cross(right, forward));
    const float unitsPerPixel = 2.f * radius_ * std::tan(glm::radians(22.5f)) /
                                std::max(1.f, viewportHeight);
    const glm::vec3 delta = (-right * deltaX + up * deltaY) * unitsPerPixel;
    cameraTarget_.x += delta.x;
    cameraTarget_.y += delta.y;
    cameraTarget_.z += delta.z;
}

void Renderer::fly(Vec3 direction, float distance) {
    const glm::vec3 forward = glm::normalize(-cameraEye(1.f, pitch_, yaw_));
    const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0,1,0)));
    const glm::vec3 up = glm::vec3(0,1,0);
    const glm::vec3 travel = right*direction.x + up*direction.y + forward*direction.z;
    if (glm::length(travel) < 1e-6f) return;
    const glm::vec3 newTarget = glm::vec3(cameraTarget_.x,cameraTarget_.y,cameraTarget_.z) +
                                 glm::normalize(travel) * distance;
    // Prevent invalid matrices and extreme camera coordinates after long sessions.
    if (glm::all(glm::lessThan(glm::abs(newTarget), glm::vec3(100000.f))))
        cameraTarget_ = {newTarget.x,newTarget.y,newTarget.z};
}

void Renderer::zoom(float wheelDelta) {
    radius_ = std::clamp(radius_ * std::pow(0.9f, wheelDelta), 2.0f, 35.0f);
}

void Renderer::resetCamera() {
    yaw_ = 0.65f;
    pitch_ = 0.45f;
    radius_ = 8.5f;
    cameraTarget_ = {};
}

void Renderer::focusOn(Vec3 position) {
    cameraTarget_ = position;
    radius_ = 5.0f;
}

std::array<Vec3, 3> Renderer::orientationAxes() const {
    const glm::vec3 eyeOffset = cameraEye(radius_, pitch_, yaw_);
    const glm::mat3 orientation(glm::lookAt(eyeOffset, glm::vec3(0), glm::vec3(0, 1, 0)));
    const auto project = [&orientation](glm::vec3 axis) {
        glm::vec3 local = orientation * axis;
        return Vec3{local.x, -local.y, local.z};
    };
    return {project({1, 0, 0}), project({0, 1, 0}), project({0, 0, 1})};
}

std::uint64_t Renderer::pick(const Scene& scene, float pixelX, float pixelY, int width, int height) const {
    if (width <= 0 || height <= 0) return 0;
    // UI image may be larger than the 4096-pixel framebuffer cap. Normalize
    // mouse coordinates with the displayed image, but use real FBO aspect.
    const float ndcX = 2.0f * pixelX / static_cast<float>(width) - 1.0f;
    const float ndcY = 1.0f - 2.0f * pixelY / static_cast<float>(height);
    width = std::clamp(width, 1, 4096);
    height = std::clamp(height, 1, 4096);
    const glm::vec3 target(cameraTarget_.x, cameraTarget_.y, cameraTarget_.z);
    const glm::vec3 eye = cameraEye(radius_, pitch_, yaw_) + target;
    const glm::mat4 view = glm::lookAt(eye, target, glm::vec3(0, 1, 0));
    const glm::mat4 projection = glm::perspective(glm::radians(45.0f),
        static_cast<float>(width) / static_cast<float>(height), 0.1f, 1000.0f);
    const glm::mat4 inverseVP = glm::inverse(projection * view);
    glm::vec4 nearP = inverseVP * glm::vec4(ndcX, ndcY, -1.0f, 1.0f);
    glm::vec4 farP = inverseVP * glm::vec4(ndcX, ndcY, 1.0f, 1.0f);
    nearP /= nearP.w;
    farP /= farP.w;
    const glm::vec3 direction = glm::normalize(glm::vec3(farP - nearP));
    float closest = 1e7f;
    std::uint64_t pickedId = 0;
    for (const SceneObject& object : scene.objects()) {
        if (!object.visible) continue;
        const glm::mat4 pickModel = object.type == "light"
            ? modelMatrix(object) * glm::scale(glm::mat4(1.0f), glm::vec3(0.26f))
            : modelMatrix(object);
        const glm::mat4 inverseModel = glm::inverse(pickModel);
        const glm::vec3 localOrigin = glm::vec3(inverseModel * glm::vec4(eye, 1.0f));
        const glm::vec3 localDirection = glm::vec3(inverseModel * glm::vec4(direction, 0.0f));
        float hitT;
        bool hit = false;
        if (object.type == "cube") hit = intersectCube(localOrigin, localDirection, hitT);
        else if (object.type == "sphere" || object.type == "light") hit = intersectSphere(localOrigin, localDirection, hitT);
        else if (object.type == "plane") hit = intersectPlane(localOrigin, localDirection, hitT);
        else if (const auto it = additionalPrimitives_.find(object.type); it != additionalPrimitives_.end()) {
            float boundsDistance = 0;
            if (intersectCube(localOrigin, localDirection, boundsDistance))
                hit = intersectMesh(it->second.cpu, localOrigin, localDirection, hitT);
        }
        if (hit && hitT < closest) {
            closest = hitT;
            pickedId = object.id;
        }
    }
    return pickedId;
}
