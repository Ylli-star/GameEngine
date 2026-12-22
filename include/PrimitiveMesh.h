#pragma once

#include <cstdint>
#include <string>
#include <vector>

// CPU-only primitive meshes. Vertex layout: position.xyz, normal.xyz.
// Kept independent of OpenGL so geometry can be unit-tested headlessly.
struct PrimitiveMesh {
    std::vector<float> vertices;
    std::vector<std::uint32_t> indices;
};

bool isPrimitiveType(const std::string& type);
PrimitiveMesh buildPrimitiveMesh(const std::string& type);
