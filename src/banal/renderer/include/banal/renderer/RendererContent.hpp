#pragma once
// banal/rhi/RendererContent.hpp — renderable content: mesh, material, shader.
// Spec 06. These describe what gets drawn; the backend decides how. A full engine
// builds meshes from glTF and materials from PBR parameters; the scaffold keeps
// them as plain data so the pass list can reference them headlessly.
#include <banal/core/Base.hpp>
#include <string>
#include <vector>

namespace banal::rhi {

// A single vertex: position, normal, UV. The forward+ pass uses these directly.
struct Vertex {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec2 uv{0.0f, 0.0f};

    bool operator==(const Vertex& o) const {
        return position == o.position && normal == o.normal && uv == o.uv;
    }
};

class Mesh {
public:
    std::string name;
    std::vector<Vertex> vertices;
    std::vector<u32> indices;

    u32 VertexCount() const { return static_cast<u32>(vertices.size()); }
    u32 IndexCount() const { return static_cast<u32>(indices.size()); }
    bool Indexed() const { return !indices.empty(); }
};

// glTF metallic-roughness PBR (spec 06 Materials). Values are the inputs a shader
// would consume; the null backend only needs them to idiffers draws deterministically.
class Material {
public:
    std::string name;
    Color albedo{1.0f, 1.0f, 1.0f, 1.0f};
    f32 metallic = 0.0f;
    f32 roughness = 0.5f;
    f32 ambientOcclusion = 1.0f;

    bool operator==(const Material& o) const {
        return albedo == o.albedo && metallic == o.metallic
            && roughness == o.roughness && ambientOcclusion == o.ambientOcclusion;
    }
};

class Shader {
public:
    enum class Stage { Vertex, Fragment, Compute };

    std::string name;
    Stage stage = Stage::Vertex;

    static Shader MakeVertex(const std::string& n) { Shader s; s.name = n; s.stage = Stage::Vertex; return s; }
    static Shader MakeFragment(const std::string& n) { Shader s; s.name = n; s.stage = Stage::Fragment; return s; }
    static Shader MakeCompute(const std::string& n) { Shader s; s.name = n; s.stage = Stage::Compute; return s; }
};

} // namespace banal::rhi
