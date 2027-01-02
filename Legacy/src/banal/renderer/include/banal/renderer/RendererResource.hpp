#pragma once
// banal/rhi/RendererResource.hpp — resource and resource-view interfaces.
// Spec 06. NVRHI exposes IResource / IResourceView; the backend owns the GPU
// memory and the renderer only ever holds handles + views. The null backend
// implements these with CPU buffers so the whole pipeline runs headless.
#include <banal/renderer/RendererBase.hpp>
#include <memory>

namespace banal::rhi {

class IResource {
public:
    virtual ~IResource() = default;
    virtual ResourceId GetId() const = 0;
    virtual const ResourceDesc& GetDesc() const = 0;
    virtual ResourceViewType GetViewType() const { return ResourceViewType::ShaderResource; }

    // CPU access. The null backend maps to its in-memory copy; a real backend
    // would do a staged readback/write. Returns nullptr when not cpuAccessible.
    virtual void* Map() { return nullptr; }
    virtual void Unmap() {}

    // Readback / writeback of the CPU-visible copy (RTV readback, screenshot).
    virtual const void* GetData() const = 0;
    virtual void* GetData() = 0;
    virtual u64 GetDataSize() const = 0;
};

// A vertex/index/constant buffer handle. The backend owns the GPU memory; the
// renderer streams CPU data in at creation and keeps the handle. This is the
// NVRHI-style buffer abstraction used for vertex/index/push data.
class IBuffer {
public:
    virtual ~IBuffer() = default;
    virtual u32 GetId() const = 0;
    virtual const void* GetData() const = 0;
    virtual u64 GetSize() const = 0;
};

class IResourceView {
public:
    virtual ~IResourceView() = default;
    virtual ResourceViewType GetType() const = 0;
    virtual ResourceId GetResourceId() const = 0;
    virtual IResource* GetResource() const = 0;
};

} // namespace banal::rhi
