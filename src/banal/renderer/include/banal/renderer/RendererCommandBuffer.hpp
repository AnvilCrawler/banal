#pragma once
// banal/rhi/RendererCommandBuffer.hpp — command recording interface.
// Spec 06. ICommandBuffer is what the renderer records into; the backend executes
// it. The null backend records the commands it understands (clears, transitions,
// draws) so the renderer can be exercised end-to-end without a GPU.
#include <banal/renderer/RendererResource.hpp>

namespace banal::rhi {

class ICommandBuffer {
public:
    virtual ~ICommandBuffer() = default;

    virtual void Begin() = 0;
    virtual void End() = 0;

    // Barrier: move a resource from one pipeline state to another.
    virtual void Transition(IResource* resource, ResourceState from, ResourceState to) = 0;

    virtual void ClearRenderTarget(IResourceView* view, const Color& color) = 0;
    virtual void ClearDepthStencil(IResourceView* view, f32 depth, u32 stencil) = 0;

    virtual void SetViewport(f32 x, f32 y, f32 width, f32 height, f32 minDepth, f32 maxDepth) = 0;
    virtual void SetScissor(i32 x, i32 y, u32 width, u32 height) = 0;

    virtual void Draw(u32 vertexCount, u32 instanceCount = 1) = 0;
    virtual void DrawIndexed(u32 indexCount, u32 instanceCount = 1) = 0;
    virtual void Dispatch(u32 groupX, u32 groupY = 1, u32 groupZ = 1) = 0;
};

} // namespace banal::rhi
