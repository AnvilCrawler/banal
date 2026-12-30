// banal/rhi/RendererNull.cpp — headless NVRHI backend.
// Spec 06. No Vulkan, no GPU: resources are CPU buffers, clears fill the buffer,
// draws are counted. This lets the renderer execute a full pass list headlessly so
// tests can read back the framebuffer and golden-compare it. A real backend would
// implement IDevice / ICommandBuffer / IResource / IResourceView over Vulkan.
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererCommandBuffer.hpp>
#include <banal/core/Asserts.hpp>

#include <algorithm>
#include <cstring>

namespace banal::rhi {
namespace {

// Encode a linear float colour channel to an 8-bit UNORM byte.
inline u8 ChannelToByte(f32 c) {
    const f32 clamped = std::min<f32>(1.0f, std::max<f32>(0.0f, c));
    return static_cast<u8>(clamped * 255.0f + 0.5f);
}

class NullResource : public IResource {
public:
    friend class NullDevice;   // device assigns the stable id at creation

    explicit NullResource(ResourceDesc desc) : m_desc(std::move(desc)) {
        const u64 bytes = BufferByteSize(m_desc);
        m_data.assign(static_cast<std::size_t>(bytes), 0u);
    }

    ResourceId GetId() const override { return m_desc.cpuAccessible ? m_id : kInvalidResourceId; }
    const ResourceDesc& GetDesc() const override { return m_desc; }

    const void* GetData() const override { return m_data.data(); }
    void* GetData() override { return m_data.data(); }
    u64 GetDataSize() const override { return m_data.size(); }

    void* Map() override { return m_data.data(); }
    void Unmap() override {}

private:
    static u64 BufferByteSize(const ResourceDesc& d) {
        if (d.type == ResourceType::Buffer) {
            return d.bufferSize ? d.bufferSize : 0;
        }
        const u32 pp = FormatBytesPerPixel(d.format);
        return static_cast<u64>(d.width) * d.height * pp;
    }

    ResourceDesc m_desc;
    ResourceId m_id = 0;                 // assigned by the device
    std::vector<u8> m_data;
};

class NullResourceView : public IResourceView {
public:
    NullResourceView(ResourceViewDesc desc, IResource* resource)
        : m_desc(std::move(desc)), m_resource(resource) {}

    ResourceViewType GetType() const override { return m_desc.type; }
    ResourceId GetResourceId() const override { return m_desc.resource; }
    IResource* GetResource() const override { return m_resource; }

private:
    ResourceViewDesc m_desc;
    IResource* m_resource = nullptr;
};

class NullCommandBuffer : public ICommandBuffer {
public:
    void Begin() override { m_active = true; }
    void End() override { m_active = false; }

    void Transition(IResource* resource, ResourceState from, ResourceState to) override {
        ++m_transitions;
        (void)resource; (void)from; (void)to;
    }

    void ClearRenderTarget(IResourceView* view, const Color& color) override {
        BS_ASSERT_MSG(view != nullptr, "ClearRenderTarget with null view");
        IResource* res = view->GetResource();
        BS_ASSERT_MSG(res != nullptr, "ClearRenderTarget view with null resource");
        const ResourceDesc& d = res->GetDesc();
        const u32 pp = FormatBytesPerPixel(d.format);
        std::vector<u8> pixel(4);
        pixel[0] = ChannelToByte(color.r);
        pixel[1] = ChannelToByte(color.g);
        pixel[2] = ChannelToByte(color.b);
        pixel[3] = ChannelToByte(color.a);
        FillBuffer(res, pixel, pp);
        ++m_clears;
    }

    void ClearDepthStencil(IResourceView* view, f32 depth, u32 stencil) override {
        BS_ASSERT_MSG(view != nullptr, "ClearDepthStencil with null view");
        IResource* res = view->GetResource();
        BS_ASSERT_MSG(res != nullptr, "ClearDepthStencil view with null resource");
        const ResourceDesc& d = res->GetDesc();
        u8* dst = static_cast<u8*>(res->GetData());
        const u64 size = res->GetDataSize();
        if (dst == nullptr || size == 0) {
            return;
        }
        if (d.format == Format::R32_FLOAT) {
            const u32 bits = static_cast<u32>(depth);
            std::fill(dst, dst + size, 0u);
            std::memcpy(dst, &bits, sizeof(bits));
        } else {
            std::fill(dst, dst + size, static_cast<u8>(stencil));
        }
        ++m_clears;
    }

    void SetViewport(f32, f32, f32, f32, f32, f32) override { ++m_viewports; }
    void SetScissor(i32, i32, u32, u32) override { ++m_scissors; }

    void Draw(u32 vertexCount, u32 instanceCount) override {
        BS_ASSERT_MSG(m_active, "Draw outside Begin/End");
        m_draws += instanceCount;
        m_lastVertices = vertexCount;
        ++m_drawCount;
    }

    void DrawIndexed(u32 indexCount, u32 instanceCount) override {
        BS_ASSERT_MSG(m_active, "DrawIndexed outside Begin/End");
        m_draws += instanceCount;
        m_lastIndices = indexCount;
        ++m_drawCount;
    }

    void Dispatch(u32 groupX, u32 groupY, u32 groupZ) override {
        BS_ASSERT_MSG(m_active, "Dispatch outside Begin/End");
        m_dispatchCount += static_cast<u64>(groupX) * groupY * groupZ;
        ++m_dispatchCount;
    }

    // Test / diagnostics accessors.
    u64 GetDrawCount() const { return m_drawCount; }
    u64 GetDispatchCount() const { return m_dispatchCount; }
    u64 GetTransitionCount() const { return m_transitions; }
    u64 GetClearCount() const { return m_clears; }
    u32 GetLastVertexCount() const { return m_lastVertices; }
    u32 GetLastIndexCount() const { return m_lastIndices; }

private:
    static void FillBuffer(IResource* res, const std::vector<u8>& pixel, u32 pp) {
        u8* dst = static_cast<u8*>(res->GetData());
        const u64 size = res->GetDataSize();
        if (dst == nullptr || size == 0) {
            return;
        }
        // Fill whole buffer in pixel units; pad the final pixel if the buffer is
        // not an exact multiple of the pixel stride.
        u64 offset = 0;
        while (offset + pp <= size) {
            std::memcpy(dst + offset, pixel.data(), pp);
            offset += pp;
        }
        if (offset < size) {
            std::memcpy(dst + offset, pixel.data(), size - offset);
        }
    }

    bool m_active = false;
    u64 m_draws = 0;
    u64 m_drawCount = 0;
    u64 m_dispatchCount = 0;
    u64 m_transitions = 0;
    u64 m_clears = 0;
    u64 m_viewports = 0;
    u64 m_scissors = 0;
    u32 m_lastVertices = 0;
    u32 m_lastIndices = 0;
};

class NullDevice : public IDevice {
public:
    const char* GetName() const override { return "Null (headless)"; }

    std::shared_ptr<IResource> CreateResource(const ResourceDesc& desc) override {
        auto res = std::make_shared<NullResource>(desc);
        // Assign a stable id among cpu-accessible resources so views can reference
        // them, and keep the resource alive for the device's lifetime.
        if (desc.cpuAccessible) {
            res->m_id = NextId();
        }
        m_resources.push_back(res);
        return res;
    }

    std::shared_ptr<IResourceView> CreateView(const ResourceViewDesc& desc) override {
        BS_ASSERT_MSG(desc.resource != kInvalidResourceId, "CreateView with invalid resource id");
        IResource* raw = FindResource(desc.resource);
        BS_ASSERT_MSG(raw != nullptr, "CreateView references unknown resource");
        return std::make_shared<NullResourceView>(desc, raw);
    }

    std::shared_ptr<ICommandBuffer> CreateCommandBuffer() override {
        return std::make_shared<NullCommandBuffer>();
    }

    // Test access to the resource table.
    std::size_t ResourceCount() const { return m_resources.size(); }

private:
    static ResourceId NextId() { return ++kNextId; }
    IResource* FindResource(ResourceId id) {
        for (auto& r : m_resources) {
            if (r->GetId() == id) {
                return r.get();
            }
        }
        return nullptr;
    }

    std::vector<std::shared_ptr<NullResource>> m_resources;
    static ResourceId kNextId;
};

ResourceId NullDevice::kNextId = 0;

} // namespace

std::shared_ptr<IDevice> CreateNullDevice() {
    return std::make_shared<NullDevice>();
}

} // namespace banal::rhi
