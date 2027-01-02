#pragma once
// banal/rhi/RendererCommandBuffer.hpp — command recording interface.
// Spec 06 (M4). ICommandBuffer is what the renderer records into; the backend
// executes it. Extends the clear/transition/draw API with pipeline state setters
// (SetPipeline, BindVertexBuffer, BindIndexBuffer, SetPrimitiveTopology) so a real
// draw of a mesh/material can be recorded, plus the material descriptor that
// backends pack into push constants (Vulkan) or shade with directly (null).
#include <banal/renderer/RendererResource.hpp>
#include <banal/renderer/RendererContent.hpp>

namespace banal::rhi {

class IPipeline;
class IBuffer;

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

    // Pipeline state (M4).
    virtual void SetPipeline(IPipeline* pipeline) = 0;
    virtual void BindVertexBuffer(u32 slot, IBuffer* buffer, u32 stride, u32 offset = 0) = 0;
    virtual void BindIndexBuffer(IBuffer* buffer, IndexFormat format, u32 offset = 0) = 0;
    virtual void SetPrimitiveTopology(PrimitiveTopology topology) = 0;

    // Material descriptor for subsequent draws (M4). Vulkan packs it into push
    // constants per draw; the null backend shades CPU-side with it directly.
    virtual void SetMaterialDescriptor(const MaterialDescriptor& material) = 0;

    // Pass boundary: the renderer calls this after the last draw of a pass so a
    // backend with real render passes can close it (vkCmdEndRenderPass) before
    // the next pass's attachments are bound. No-op for pass-less backends.
    virtual void EndPass() {}

    virtual void Draw(u32 vertexCount, u32 instanceCount = 1) = 0;
    virtual void DrawIndexed(u32 indexCount, u32 instanceCount = 1) = 0;
    virtual void Dispatch(u32 groupX, u32 groupY = 1, u32 groupZ = 1) = 0;

    // M12 lighting resources. slot is the descriptor-set binding; the null
    // backend ignores them (its CPU shading path only runs shaderless
    // pipelines), Vulkan binds them into descriptor set 0. SetPushConstantData
    // supplies the bytes pushed at offset 32 for subsequent draws.
    virtual void BindStorageBuffer(u32 slot, IBuffer* buffer) {
        (void)slot; (void)buffer;
    }
    virtual void BindShaderResource(u32 slot, IResourceView* view) {
        (void)slot; (void)view;
    }
    virtual void SetPushConstantData(const void* data, u32 size) {
        (void)data; (void)size;
    }
};

} // namespace banal::rhi
