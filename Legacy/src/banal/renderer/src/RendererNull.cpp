// banal/rhi/RendererNull.cpp — headless CPU renderer (spec 06, M4).
//
// The null backend implements the whole RHI on CPU memory so the entire pipeline
// (clear -> draw -> readback) runs in ordinary CI with no GPU. M4 adds:
//   * NullBuffer  — IBuffer for vertex/index data.
//   * NullPipeline — IPipeline holding the PipelineDesc (shaders + material).
//   * A real barycentric rasterizer in Draw/DrawIndexed that writes the material
//     color (from the PipelineDesc descriptor) into the current render target,
//     using the same shading math as the GLSL fragment shader.
#include <banal/renderer/RendererResource.hpp>
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererCommandBuffer.hpp>
#include <banal/renderer/RendererContent.hpp>
#include <banal/renderer/RendererRenderer.hpp>
#include <banal/core/Asserts.hpp>

#include <cmath>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

namespace banal::rhi {
namespace {

u8 ChannelToByte(f32 c) {
    return static_cast<u8>(std::min(1.0f, std::max(0.0f, c)) * 255.0f + 0.5f);
}

u32 kNextId = 0;

struct NullResource : IResource {
    ResourceDesc desc;
    std::vector<u8> data;
    u32 id;
    NullResource(const ResourceDesc& d)
        : desc(d), data(static_cast<u64>(d.width) * d.height * FormatBytesPerPixel(d.format)),
          id(kNextId++) {}
    ResourceId GetId() const override { return id; }
    const ResourceDesc& GetDesc() const override { return desc; }
    ResourceViewType GetViewType() const override { return ResourceViewType::RenderTarget; }
    void* GetData() override { return data.data(); }
    const void* GetData() const override { return data.data(); }
    u64 GetDataSize() const override { return data.size(); }
};

struct NullResourceView : IResourceView {
    ResourceViewType type;
    ResourceId resourceId;
    IResource* resource;
    NullResourceView(ResourceViewType t, ResourceId id, IResource* r)
        : type(t), resourceId(id), resource(r) {}
    ResourceViewType GetType() const override { return type; }
    ResourceId GetResourceId() const override { return resourceId; }
    IResource* GetResource() const override { return resource; }
};

// A vertex/index buffer: CPU-owned byte copy.
struct NullBuffer : IBuffer {
    std::vector<u8> data;
    u32 id;
    NullBuffer(const void* src, u64 size) : data(size), id(kNextId++) {
        if (src != nullptr && size > 0) std::memcpy(data.data(), src, size);
    }
    u32 GetId() const override { return id; }
    const void* GetData() const override { return data.data(); }
    u64 GetSize() const override { return data.size(); }
};

// A graphics pipeline: just the description (shaders + material descriptor).
struct NullPipeline : IPipeline {
    PipelineDesc desc;
    explicit NullPipeline(const PipelineDesc& d) : desc(d) {}
    const PipelineDesc& GetDesc() const override { return desc; }
};

class NullCommandBuffer : public ICommandBuffer {
public:
    void Begin() override {}
    void End() override {}

    void Transition(IResource*, ResourceState, ResourceState) override {}

    void ClearRenderTarget(IResourceView* rtv, const Color& color) override {
        IResource* resource = rtv->GetResource();
        u8* data = static_cast<u8*>(resource->GetData());
        u64 size = resource->GetDataSize();
        for (u64 i = 0; i + 3 < size; i += 4) {
            data[i + 0] = ChannelToByte(color.r);
            data[i + 1] = ChannelToByte(color.g);
            data[i + 2] = ChannelToByte(color.b);
            data[i + 3] = ChannelToByte(color.a);
        }
        m_renderTarget = resource;
    }

    void ClearDepthStencil(IResourceView*, f32, u32) override {}

    void SetViewport(f32, f32, f32, f32, f32, f32) override {}
    void SetScissor(i32, i32, u32, u32) override {}

    void SetPipeline(IPipeline* p) override { m_pipeline = p; }
    void BindVertexBuffer(u32 slot, IBuffer* buffer, u32 stride, u32 offset) override {
        (void)slot;
        (void)offset;
        m_vertexBuffer = buffer;
        m_vertexStride = stride;
    }
    void BindIndexBuffer(IBuffer* buffer, IndexFormat format, u32 offset) override {
        (void)offset;
        m_indexBuffer = buffer;
        m_indexFormat = format;
    }
    void SetPrimitiveTopology(PrimitiveTopology topology) override { m_topology = topology; }

    void SetMaterialDescriptor(const MaterialDescriptor& material) override {
        m_material = material;
        m_hasMaterial = true;
    }

    void Draw(u32 vertexCount, u32) override { Rasterize(vertexCount / 3u, false); }
    void DrawIndexed(u32 indexCount, u32) override { Rasterize(indexCount / 3u, true); }
    void Dispatch(u32, u32, u32) override {}

private:
    // Barycentric rasterization. For each covered pixel, interpolate the vertex
    // normal, shade it with the material descriptor (same math as the GLSL
    // fragment shader), and write the RGBA8 pixel.
    void Rasterize(u32 primCount, bool indexed) {
        if (m_pipeline == nullptr || m_vertexBuffer == nullptr || m_renderTarget == nullptr) {
            return;
        }
        const PipelineDesc& pd = m_pipeline->GetDesc();
        if (pd.renderTargetFormat != Format::RGBA8_UNORM) return;
        // M12: pipelines carrying GLSL sources are shaded by the real backends;
        // the null backend only runs the shaderless CPU rasterizer (goldens).
        if (pd.vertexShader != nullptr || pd.fragmentShader != nullptr) return;

        const ResourceDesc& rd = m_renderTarget->GetDesc();
        const u32 w = rd.width;
        const u32 h = rd.height;
        u8* fb = static_cast<u8*>(m_renderTarget->GetData());
        if (w == 0 || h == 0 || fb == nullptr) return;

        const Vertex* verts = static_cast<const Vertex*>(m_vertexBuffer->GetData());
        const u32 nv = m_vertexBuffer->GetSize() / (m_vertexStride > 0 ? m_vertexStride : sizeof(Vertex));
        const u32* idx = nullptr;
        const u32 ni = (m_indexFormat == IndexFormat::U32 && m_indexBuffer != nullptr)
                           ? static_cast<u32>(m_indexBuffer->GetSize() / sizeof(u32))
                           : 0;
        if (indexed) idx = static_cast<const u32*>(m_indexBuffer->GetData());

        const Color& albedo = m_hasMaterial ? m_material.albedo : pd.material.albedo;

        // Fixed lighting direction (matches the GLSL fragment shader).
        const f32 len = std::sqrt(0.3f * 0.3f + 0.4f * 0.4f + 0.9f * 0.9f);
        const f32 lx = 0.3f / len, ly = 0.4f / len, lz = 0.9f / len;

        auto fetch = [&](u32 i) -> const Vertex& {
            return idx != nullptr ? verts[idx[i]] : verts[i];
        };

        for (u32 t = 0; t < primCount; ++t) {
            // Truncated index/vertex buffers must skip, not read past the end.
            if (indexed && t * 3u + 2u >= ni) break;
            const u32 i0 = indexed ? idx[t * 3] : t * 3;
            const u32 i1 = indexed ? idx[t * 3 + 1] : t * 3 + 1;
            const u32 i2 = indexed ? idx[t * 3 + 2] : t * 3 + 2;
            if (i0 >= nv || i1 >= nv || i2 >= nv) continue;
            const Vertex& v0 = fetch(i0);
            const Vertex& v1 = fetch(i1);
            const Vertex& v2 = fetch(i2);

            const f32 x0 = v0.position.x, y0 = v0.position.y;
            const f32 x1 = v1.position.x, y1 = v1.position.y;
            const f32 x2 = v2.position.x, y2 = v2.position.y;

            const f32 denom = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
            if (std::abs(denom) < 1e-8f) continue;  // degenerate

            const f32 n0x = v0.normal.x, n0y = v0.normal.y, n0z = v0.normal.z;
            const f32 n1x = v1.normal.x, n1y = v1.normal.y, n1z = v1.normal.z;
            const f32 n2x = v2.normal.x, n2y = v2.normal.y, n2z = v2.normal.z;

            for (u32 row = 0; row < h; ++row) {
                const f32 py = 1.0f - (static_cast<f32>(row) + 0.5f) / static_cast<f32>(h) * 2.0f;
                for (u32 col = 0; col < w; ++col) {
                    const f32 px = (static_cast<f32>(col) + 0.5f) / static_cast<f32>(w) * 2.0f - 1.0f;

                    const f32 a = ((y1 - y2) * (px - x2) + (x2 - x1) * (py - y2)) / denom;
                    const f32 b = ((y2 - y0) * (px - x2) + (x0 - x2) * (py - y2)) / denom;
                    const f32 c = 1.0f - a - b;
                    if (a < -1e-6f || b < -1e-6f || c < -1e-6f) continue;

                    f32 nx = a * n0x + b * n1x + c * n2x;
                    f32 ny = a * n0y + b * n1y + c * n2y;
                    f32 nz = a * n0z + b * n1z + c * n2z;
                    f32 nl = std::sqrt(nx * nx + ny * ny + nz * nz);
                    if (nl < 1e-8f) continue;
                    nx /= nl;
                    ny /= nl;
                    nz /= nl;

                    f32 diff = nx * lx + ny * ly + nz * lz;
                    if (diff < 0.0f) diff = 0.0f;
                    if (diff > 1.0f) diff = 1.0f;
                    f32 light = 0.4f + 0.6f * diff;

                    const u64 off = (static_cast<u64>(row) * w + col) * 4u;
                    fb[off + 0] = ChannelToByte(albedo.r * light);
                    fb[off + 1] = ChannelToByte(albedo.g * light);
                    fb[off + 2] = ChannelToByte(albedo.b * light);
                    fb[off + 3] = ChannelToByte(albedo.a);
                }
            }
        }
    }

    IPipeline* m_pipeline = nullptr;
    IBuffer* m_vertexBuffer = nullptr;
    u32 m_vertexStride = 0;
    IBuffer* m_indexBuffer = nullptr;
    IndexFormat m_indexFormat = IndexFormat::None;
    PrimitiveTopology m_topology = PrimitiveTopology::TriangleList;
    IResource* m_renderTarget = nullptr;
    MaterialDescriptor m_material;
    bool m_hasMaterial = false;
};

class NullDevice : public IDevice {
public:
    const char* GetName() const override { return "Null (headless)"; }

    std::shared_ptr<IResource> CreateResource(const ResourceDesc& desc) override {
        auto resource = std::make_shared<NullResource>(desc);
        m_resources[resource->GetId()] = resource;
        return resource;
    }
    std::shared_ptr<IResourceView> CreateView(const ResourceViewDesc& desc) override {
        auto it = m_resources.find(desc.resource);
        if (it == m_resources.end()) return nullptr;
        return std::make_shared<NullResourceView>(desc.type, desc.resource, it->second.get());
    }
    std::shared_ptr<ICommandBuffer> CreateCommandBuffer() override {
        return std::make_shared<NullCommandBuffer>();
    }
    std::shared_ptr<IBuffer> CreateBuffer(const void* data, u64 size) override {
        return std::make_shared<NullBuffer>(data, size);
    }
    std::shared_ptr<IPipeline> CreateGraphicsPipeline(const PipelineDesc& desc) override {
        return std::make_shared<NullPipeline>(desc);
    }

private:
    std::unordered_map<ResourceId, std::shared_ptr<IResource>> m_resources;
};

} // namespace

std::shared_ptr<IDevice> CreateNullDevice() { return std::make_shared<NullDevice>(); }

} // namespace banal::rhi
