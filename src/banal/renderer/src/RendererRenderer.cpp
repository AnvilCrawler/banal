// banal/rhi/RendererRenderer.cpp — executes a pass list through the device backend.
// Spec 06. Backend-agnostic: the renderer records commands into a command buffer
// from the device and submits it. With the null backend the clears already filled
// the CPU framebuffer, so submit is a no-op and the final render target is read back
// for golden comparison.
#include <banal/renderer/RendererRenderer.hpp>
#include <banal/core/Asserts.hpp>

namespace banal::rhi {

Renderer::Renderer(std::shared_ptr<IDevice> device, const RendererConfig& config)
    : m_device(std::move(device)), m_config(config) {
    BS_ASSERT_MSG(m_device != nullptr, "Renderer needs a device");
    BS_ASSERT_MSG(m_config.width > 0 && m_config.height > 0, "Renderer needs a non-zero viewport");
    m_backendName = m_device->GetName();
}

Renderer::~Renderer() = default;

void Renderer::Render(const PassList& passList) {
    BS_ASSERT_MSG(!passList.passes.empty(), "Render with an empty pass list");

    m_drawCalls = 0;
    m_dispatches = 0;
    m_transitions = 0;
    m_framebuffer.clear();

    auto cmd = m_device->CreateCommandBuffer();
    cmd->Begin();

    for (std::size_t i = 0; i < passList.passes.size(); ++i) {
        const Pass& pass = passList.passes[i];

        // Clear render targets, then depth/stencil.
        for (IResourceView* rtv : pass.renderTargets) {
            BS_ASSERT_MSG(rtv != nullptr, "Pass render target is null");
            cmd->Transition(rtv->GetResource(), ResourceState::General, ResourceState::RenderTarget);
            ++m_transitions;
            cmd->ClearRenderTarget(rtv, pass.clearColor);
        }
        if (pass.depthStencil != nullptr) {
            cmd->Transition(pass.depthStencil->GetResource(),
                            ResourceState::General, ResourceState::DepthWrite);
            ++m_transitions;
            cmd->ClearDepthStencil(pass.depthStencil, pass.clearDepth, pass.clearStencil);
        }

        // Record the pass's draws.
        for (const DrawCommand& d : pass.draws) {
            m_drawCalls += d.instanceCount;

            // Bind the mesh's pipeline + buffers + topology before drawing.
            if (d.mesh != nullptr) {
                if (d.mesh->pipeline != nullptr) cmd->SetPipeline(d.mesh->pipeline.get());
                if (d.mesh->vertexBuffer != nullptr) {
                    cmd->BindVertexBuffer(0, d.mesh->vertexBuffer.get(), d.mesh->vertexStride, 0);
                }
                if (d.indexed && d.mesh->indexBuffer != nullptr) {
                    cmd->BindIndexBuffer(d.mesh->indexBuffer.get(), d.mesh->indexFormat, 0);
                }
                if (d.mesh->topology != PrimitiveTopology::Unknown) {
                    cmd->SetPrimitiveTopology(d.mesh->topology);
                }
            }

            // Material descriptor: the draw's material when present, otherwise the
            // mesh pipeline's baked descriptor. Backends pack/shade it per draw.
            if (d.material != nullptr) {
                cmd->SetMaterialDescriptor(d.material->descriptor());
            } else if (d.mesh != nullptr && d.mesh->pipeline != nullptr) {
                cmd->SetMaterialDescriptor(d.mesh->pipeline->GetDesc().material);
            }

            if (d.indexed) {
                cmd->DrawIndexed(d.indexCount, d.instanceCount);
            } else {
                cmd->Draw(d.vertexCount, d.instanceCount);
            }
        }
    }

    cmd->End();
    // Submit: the null backend has already applied the clears to its CPU buffers.
    // A real backend would flush here.

    // Read back the last pass's last render target as the framebuffer.
    if (!passList.passes.empty()) {
        const Pass& last = passList.passes.back();
        if (!last.renderTargets.empty()) {
            IResource* res = last.renderTargets.back()->GetResource();
            BS_ASSERT_MSG(res != nullptr, "Final render target has no resource");
            const u64 size = res->GetDataSize();
            m_framebuffer.assign(static_cast<u8*>(res->GetData()),
                                 static_cast<u8*>(res->GetData()) + size);
        }
    }
}

void Renderer::RenderScene(const std::vector<DrawCommand>& sceneDraws) {
    // Copy the fixed pass list so the shared static is never mutated, then dump
    // every draw into the main forward+ pass (index 1).
    PassList list = GetDefaultPassList();
    BS_ASSERT_MSG(list.Size() >= 2, "Default pass list must have a forward+ pass");
    Pass& forward = list[1];
    for (DrawCommand d : sceneDraws) {
        d.passIndex = 1;
        forward.AddDraw(d);
    }
    Render(list);
}

} // namespace banal::rhi
