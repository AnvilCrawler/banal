#pragma once
// banal/rhi/RendererContent.hpp — scene content: vertices, meshes, materials,
// shaders, and the graphics-pipeline description. Spec 06 (M4).
//
// M4 adds a real graphics pipeline: vertex/fragment GLSL is compiled to SPIR-V,
// a pipeline is created from a PipelineDesc, and a Mesh carries the GPU buffers
// + pipeline it draws with. The material descriptor is the push-constant /
// descriptor-set payload the fragment shader reads.
#include <banal/core/Base.hpp>
#include <banal/renderer/RendererResource.hpp>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace banal::rhi {

// Primitive topologies the input-assembly stage can emit.
enum class PrimitiveTopology {
    Unknown = 0,
    TriangleList,
    TriangleStrip,
    PointList,
    LineList,
    LineStrip,
};

// Index buffer formats.
enum class IndexFormat {
    None = 0,
    U16,
    U32,
};

// A shader: GLSL source (the asset) plus its compiled SPIR-V words.
class Shader {
public:
    enum class Stage { Vertex, Fragment, Compute };

    std::string name;
    Stage stage = Stage::Vertex;
    std::string source;        // GLSL source text (the asset; never a blob).
    std::vector<u32> spirv;    // Compiled SPIR-V words; empty until Compile().

    static Shader MakeVertex(const std::string& n) {
        Shader s;
        s.name = n;
        s.stage = Stage::Vertex;
        return s;
    }
    static Shader MakeFragment(const std::string& n) {
        Shader s;
        s.name = n;
        s.stage = Stage::Fragment;
        return s;
    }
    static Shader MakeCompute(const std::string& n) {
        Shader s;
        s.name = n;
        s.stage = Stage::Compute;
        return s;
    }

    // Compile the GLSL source to SPIR-V via glslangValidator / glslc (discovered
    // from $VULKAN_SDK / $PATH). Returns true on success; on failure fills
    // outError and leaves spirv empty.
    bool Compile(std::string* outError = nullptr);
};

// Per-vertex data. Layout matches the vertex shader input locations:
//   0: position (vec3), 1: normal (vec3), 2: uv (vec2).
struct Vertex {
    Vec3 position;
    Vec3 normal;
    Vec2 uv;
};

// Material descriptor: the payload the fragment shader reads (push constant or
// descriptor set). Packed into a 32-byte, 16-byte-aligned block.
struct MaterialDescriptor {
    Color albedo{1.0f, 1.0f, 1.0f, 1.0f};
    f32 metallic = 0.0f;
    f32 roughness = 0.5f;
    f32 ambientOcclusion = 1.0f;

    std::vector<u8> packed;  // Serialized push-constant form (filled on demand).
};

class Material;
MaterialDescriptor MakeMaterialDescriptor(const Material& m);

// A material: albedo + PBR params. The descriptor is derived on demand.
class Material {
public:
    std::string name;
    Color albedo{1.0f, 1.0f, 1.0f, 1.0f};
    f32 metallic = 0.0f;
    f32 roughness = 0.5f;
    f32 ambientOcclusion = 1.0f;

    MaterialDescriptor descriptor() const { return MakeMaterialDescriptor(*this); }

    bool operator==(const Material& o) const {
        return albedo == o.albedo && metallic == o.metallic &&
               roughness == o.roughness && ambientOcclusion == o.ambientOcclusion;
    }
};

inline MaterialDescriptor MakeMaterialDescriptor(const Material& m) {
    MaterialDescriptor d;
    d.albedo = m.albedo;
    d.metallic = m.metallic;
    d.roughness = m.roughness;
    d.ambientOcclusion = m.ambientOcclusion;
    return d;
}

inline std::vector<u8> PackMaterialDescriptor(const MaterialDescriptor& d) {
    f32 f[8] = {d.albedo.r, d.albedo.g, d.albedo.b, d.albedo.a,
                d.metallic, d.roughness, d.ambientOcclusion, 0.0f};
    std::vector<u8> bytes(sizeof(f));
    std::memcpy(bytes.data(), f, sizeof(f));
    return bytes;
}

// Description of a graphics pipeline: the two shader stages, input assembly,
// render target + depth formats, and the material descriptor baked into the
// pipeline (push constant / descriptor).
struct PipelineDesc {
    const Shader* vertexShader = nullptr;
    const Shader* fragmentShader = nullptr;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    Format renderTargetFormat = Format::RGBA8_UNORM;
    Format depthFormat = Format::Unknown;
    MaterialDescriptor material;
    bool depthWrite = true;
    bool cullTriangle = false;
    // M12 lighting pipeline: 96-byte push-constant range (material @0, extras
    // @32) plus descriptor set 0 (shadow map, light buffer, scene colour, AO).
    bool lighting = false;
};

// A created graphics pipeline (backend-specific). The command buffer binds it
// before drawing.
class IPipeline {
public:
    virtual ~IPipeline() = default;
    virtual const PipelineDesc& GetDesc() const = 0;
};

// A mesh: vertex/index data plus the GPU buffers and pipeline it draws with.
class Mesh {
public:
    std::string name;
    std::vector<Vertex> vertices;
    std::vector<u32> indices;

    // GPU uploads (filled by the test/engine before drawing).
    std::shared_ptr<IBuffer> vertexBuffer;
    std::shared_ptr<IBuffer> indexBuffer;
    std::shared_ptr<IPipeline> pipeline;
    u32 vertexStride = sizeof(Vertex);
    IndexFormat indexFormat = IndexFormat::None;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;

    u32 VertexCount() const { return static_cast<u32>(vertices.size()); }
    u32 IndexCount() const { return static_cast<u32>(indices.size()); }
    bool Indexed() const { return !indices.empty(); }
};


} // namespace banal::rhi
