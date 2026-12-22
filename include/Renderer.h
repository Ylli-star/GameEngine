#pragma once

#include "Scene.h"
#include "PrimitiveMesh.h"

#include <glad/gl.h>
#include <cstdint>
#include <array>
#include <map>
#include <string>

class Renderer {
public:
    Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    ~Renderer(); // Must be destroyed before the GLFW context.

    void initialize();
    void render(const Scene& scene, int width, int height);
    GLuint texture() const { return colorTexture_; }
    std::uint64_t pick(const Scene& scene, float pixelX, float pixelY, int width, int height) const;
    void orbit(float deltaX, float deltaY);
    void pan(float deltaX, float deltaY, float viewportHeight);
    void fly(Vec3 cameraSpaceDirection, float distance);
    void zoom(float wheelDelta);
    void resetCamera();
    void focusOn(Vec3 position);
    // Directions projected into the viewport; z is relative depth for axis ordering.
    std::array<Vec3, 3> orientationAxes() const;

private:
    struct MeshUniforms {
        GLint model = -1, normalMatrix = -1, viewProjection = -1;
        GLint camera = -1, color = -1, selection = -1, emissive = -1;
        GLint count = -1, positionType = -1, directionIntensity = -1, colorRange = -1;
    } meshUniforms_;
    struct FloorUniforms {
        GLint inverseViewProjection = -1, viewProjection = -1, camera = -1;
    } floorUniforms_;
    GLint gridViewProjection_ = -1;
    struct GpuPrimitive {
        GLuint vao = 0, vbo = 0, ebo = 0;
        GLsizei indices = 0;
        PrimitiveMesh cpu;
    };
    std::map<std::string, GpuPrimitive> additionalPrimitives_;
    void resize(int width, int height);
    void destroy();

    GLuint frameBuffer_ = 0;
    GLuint colorTexture_ = 0;
    GLuint depthBuffer_ = 0;
    GLuint cubeProgram_ = 0;
    GLuint gridProgram_ = 0;
    GLuint infiniteGridProgram_ = 0;
    GLuint fullscreenVertexArray_ = 0;
    GLuint cubeVertexArray_ = 0;
    GLuint cubeVertexBuffer_ = 0;
    GLuint cubeIndexBuffer_ = 0;
    GLuint sphereVertexArray_ = 0, sphereVertexBuffer_ = 0, sphereIndexBuffer_ = 0;
    GLuint planeVertexArray_ = 0, planeVertexBuffer_ = 0, planeIndexBuffer_ = 0;
    GLsizei sphereIndexCount_ = 0;
    GLuint gridVertexArray_ = 0;
    GLuint gridVertexBuffer_ = 0;
    GLsizei gridVertexCount_ = 0;
    int width_ = 0;
    int height_ = 0;
    float yaw_ = 0.65f;
    float pitch_ = 0.45f;
    float radius_ = 8.5f;
    Vec3 cameraTarget_{};
};
