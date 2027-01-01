// banal/rhi/RendererRenderer.cpp — executes a pass list through the device backend.
// Spec 06. Backend-agnostic: the renderer records commands into a command buffer
// from the device and submits it. With the null backend the clears already filled
// the CPU framebuffer, so submit is a no-op and the final render target is read back
// for golden comparison.
#include <banal/renderer/RendererRenderer.hpp>
#include <banal/core/Asserts.hpp>
#include <cstring>
#include <tuple>

namespace banal::rhi {
namespace {

// Append a 64-byte mat4 for the extra push-constant region (offset 32..96;
// the material descriptor keeps offset 0..32).
void PushMat4At(std::vector<u8>& out, u32 /*byteOffset*/, const Mat4& m) {
    out.assign(64u, 0u);
    std::memcpy(out.data(), m.m, sizeof(m.m));
}

// Composite pass extra push constants (offset 32): (roughness, bloomStrength,
// exposure, pad).
void PushCompositeParams(std::vector<u8>& out) {
    out.assign(64u, 0u);
    const f32 params[4] = {0.5f, 0.05f, 1.0f, 0.0f};
    std::memcpy(out.data(), params, sizeof(params));
}

} // namespace

Renderer::Renderer(std::shared_ptr<IDevice> device, const RendererConfig& config)
    : m_device(std::move(device)), m_config(config) {
    BS_ASSERT_MSG(m_device != nullptr, "Renderer needs a device");
    BS_ASSERT_MSG(m_config.width > 0 && m_config.height > 0, "Renderer needs a non-zero viewport");
    m_backendName = m_device->GetName();
}

Renderer::~Renderer() = default;

void Renderer::EnsureLighting() {
    if (m_lightingReady) {
        return;
    }
    const u32 w = m_config.width;
    const u32 h = m_config.height;

    auto makeTarget = [this, w, h](Format format, bool cpuAccessible) {
        ResourceDesc desc;
        desc.type = ResourceType::Texture;
        desc.format = format;
        desc.width = w;
        desc.height = h;
        desc.cpuAccessible = cpuAccessible;
        std::shared_ptr<IResource> resource = m_device->CreateResource(desc);
        BS_ASSERT_MSG(resource != nullptr, "Lighting target creation failed");
        ResourceViewDesc viewDesc;
        viewDesc.type = ResourceViewType::RenderTarget;
        viewDesc.format = format;
        viewDesc.resource = resource->GetId();
        std::shared_ptr<IResourceView> view = m_device->CreateView(viewDesc);
        BS_ASSERT_MSG(view != nullptr, "Lighting target view creation failed");
        return std::pair<std::shared_ptr<IResource>, std::shared_ptr<IResourceView>>{
            std::move(resource), std::move(view)};
    };

    std::tie(m_lightShadowResource, m_lightShadowView) = makeTarget(Format::R32_FLOAT, false);
    std::tie(m_lightHdrResource, m_lightHdrView) = makeTarget(Format::RGBA16F, false);
    std::tie(m_lightAoResource, m_lightAoView) = makeTarget(Format::R8_UNORM, false);
    std::tie(m_lightFinalResource, m_lightFinalView) =
        makeTarget(Format::RGBA8_UNORM, true);

    // Fullscreen triangle for the GTAO / composite passes (same coverage as
    // the golden triangle: NDC +-2 covers the whole target).
    m_fullscreenMesh = std::make_shared<Mesh>();
    m_fullscreenMesh->name = "fullscreen";
    m_fullscreenMesh->vertices = {
        {Vec3{-2.0f, -2.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec2{0.0f, 0.0f}},
        {Vec3{2.0f, -2.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec2{1.0f, 0.0f}},
        {Vec3{0.0f, 2.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec2{0.5f, 1.0f}},
    };
    const u8* fullscreenBegin = reinterpret_cast<const u8*>(m_fullscreenMesh->vertices.data());
    const std::vector<u8> fullscreenBytes(
        fullscreenBegin,
        fullscreenBegin + m_fullscreenMesh->vertices.size() * sizeof(Vertex));
    m_fullscreenMesh->vertexBuffer =
        m_device->CreateBuffer(fullscreenBytes.data(), static_cast<u32>(fullscreenBytes.size()));
    BS_ASSERT_MSG(m_fullscreenMesh->vertexBuffer != nullptr, "Fullscreen buffer failed");

    m_lightingShaders = MakeLightingShaders();
    auto makePipeline = [this](const Shader* vs, const Shader* fs, Format target) {
        PipelineDesc desc;
        desc.vertexShader = vs;
        desc.fragmentShader = fs;
        desc.renderTargetFormat = target;
        desc.depthWrite = false;
        desc.cullTriangle = false;
        desc.lighting = true;
        std::shared_ptr<IPipeline> pipeline = m_device->CreateGraphicsPipeline(desc);
        BS_ASSERT_MSG(pipeline != nullptr, "Lighting pipeline creation failed");
        return pipeline;
    };
    m_shadowPipeline = makePipeline(&m_lightingShaders.shadowVertex,
                                    &m_lightingShaders.shadowFragment, Format::R32_FLOAT);
    m_mainPipeline = makePipeline(&m_lightingShaders.mainVertex,
                                  &m_lightingShaders.mainFragment, Format::RGBA16F);
    m_gtaoPipeline = makePipeline(&m_lightingShaders.gtaoVertex,
                                  &m_lightingShaders.gtaoFragment, Format::R8_UNORM);
    m_compositePipeline = makePipeline(&m_lightingShaders.compositeVertex,
                                       &m_lightingShaders.compositeFragment,
                                       Format::RGBA8_UNORM);

    // Deterministic sun: shines along (0.3, 0.4, -0.9) from above-front-right.
    m_lightViewProj = MakeLightViewProj(Vec3{0.3f, 0.4f, -0.9f}, 4.0f, 0.1f, 12.0f);
    m_lightingReady = true;
}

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

        // M12 lighting wiring: bind the pass's storage buffers / shader
        // resources (indexed by descriptor slot) and push its extra
        // push-constant bytes before the draws.
        for (std::size_t j = 0; j < pass.storageBuffers.size(); ++j) {
            if (pass.storageBuffers[j] != nullptr) {
                cmd->BindStorageBuffer(static_cast<u32>(j), pass.storageBuffers[j]);
            }
        }
        for (std::size_t j = 0; j < pass.shaderResources.size(); ++j) {
            if (pass.shaderResources[j] != nullptr) {
                cmd->BindShaderResource(static_cast<u32>(j), pass.shaderResources[j]);
            }
        }
        if (!pass.pushConstants.empty()) {
            cmd->SetPushConstantData(pass.pushConstants.data(),
                                     static_cast<u32>(pass.pushConstants.size()));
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
            const u8* data = static_cast<const u8*>(res->GetData());
            if (data != nullptr) {
                const u64 size = res->GetDataSize();
                m_framebuffer.assign(data, data + size);
            }
        }
    }
}

void Renderer::RenderScene(const std::vector<DrawCommand>& sceneDraws) {
    if (!m_config.lighting) {
        // Copy the fixed pass list so the shared static is never mutated, then
        // dump every draw into the main forward+ pass (index 1).
        PassList list = GetDefaultPassList();
        BS_ASSERT_MSG(list.Size() >= 2, "Default pass list must have a forward+ pass");
        Pass& forward = list[1];
        for (DrawCommand d : sceneDraws) {
            d.passIndex = 1;
            forward.AddDraw(d);
        }
        Render(list);
        return;
    }

    // M12 lighting path: the extended pass list with concrete targets bound to
    // the shadow / HDR / AO / composite passes and the scene draws re-piped
    // through the shadow-depth and PBR main pipelines.
    EnsureLighting();

    std::vector<u8> lightBytes = PackLightBuffer(m_config.lights);
    if (m_lightBuffer == nullptr || lightBytes != m_lightBufferBytes) {
        m_lightBufferBytes = std::move(lightBytes);
        // Pad the GPU-side buffer well past the packed bytes; the PBR shader's
        // dynamic loop may read ahead, and the CPU driver faults on over-reads.
        // The CPU-side packed bytes stay exact for the layout test.
        std::vector<u8> gpuBytes(512u, 0u);
        std::memcpy(gpuBytes.data(), m_lightBufferBytes.data(), m_lightBufferBytes.size());
        m_lightBuffer = m_device->CreateBuffer(gpuBytes.data(), static_cast<u32>(gpuBytes.size()));
        BS_ASSERT_MSG(m_lightBuffer != nullptr, "Light buffer creation failed");
    }

    PassList list = GetLightingPassList();
    BS_ASSERT_MSG(list.Size() == 7, "Lighting pass list must have seven passes");

    // ShadowDepth: scene depth from the sun, written to an R32_FLOAT map.
    list[3].renderTargets.push_back(m_lightShadowView.get());
    PushMat4At(list[3].pushConstants, 32, m_lightViewProj);

    // LightingMain: multi-light PBR into the RGBA16F HDR target.
    list[4].renderTargets.push_back(m_lightHdrView.get());
    list[4].storageBuffers.assign(2, nullptr);
    list[4].storageBuffers[1] = m_lightBuffer.get(); // slot 1: light SSBO
    list[4].shaderResources.push_back(m_lightShadowView.get()); // slot 0: shadow map
    PushMat4At(list[4].pushConstants, 32, m_lightViewProj);

    // GTAO: ambient occlusion from the HDR buffer.
    list[5].renderTargets.push_back(m_lightAoView.get());
    list[5].shaderResources.assign(3, nullptr);
    list[5].shaderResources[2] = m_lightHdrView.get(); // slot 2: scene colour

    // CompositeHDR: sky IBL + AO + bloom + ACES into the readback target.
    list[6].renderTargets.push_back(m_lightFinalView.get());
    list[6].shaderResources.assign(4, nullptr);
    list[6].shaderResources[2] = m_lightHdrView.get(); // slot 2: scene colour
    list[6].shaderResources[3] = m_lightAoView.get();  // slot 3: AO
    PushCompositeParams(list[6].pushConstants);

    // Mesh copies carrying the lighting pipelines (DrawCommand holds a Mesh*).
    std::vector<Mesh> meshCopies;
    meshCopies.reserve(sceneDraws.size() * 2 + 2);
    for (const DrawCommand& d : sceneDraws) {
        BS_ASSERT_MSG(d.mesh != nullptr, "Lighting draws need a mesh");
        meshCopies.push_back(*d.mesh);
        meshCopies.back().pipeline = m_shadowPipeline;
        meshCopies.push_back(*d.mesh);
        meshCopies.back().pipeline = m_mainPipeline;

        DrawCommand shadowDraw = d;
        shadowDraw.mesh = &meshCopies[meshCopies.size() - 2];
        shadowDraw.passIndex = 3;
        list[3].AddDraw(shadowDraw);

        DrawCommand mainDraw = d;
        mainDraw.mesh = &meshCopies.back();
        mainDraw.passIndex = 4;
        list[4].AddDraw(mainDraw);
    }

    // Fullscreen draws for GTAO and composite, each bound to its own pipeline.
    Mesh gtaoMesh = *m_fullscreenMesh;
    gtaoMesh.pipeline = m_gtaoPipeline;
    Mesh compositeMesh = *m_fullscreenMesh;
    compositeMesh.pipeline = m_compositePipeline;
    meshCopies.push_back(std::move(gtaoMesh));
    meshCopies.push_back(std::move(compositeMesh));

    DrawCommand gtaoDraw;
    gtaoDraw.mesh = &meshCopies[meshCopies.size() - 2];
    gtaoDraw.vertexCount = 3;
    gtaoDraw.passIndex = 5;
    list[5].AddDraw(gtaoDraw);

    DrawCommand compositeDraw;
    compositeDraw.mesh = &meshCopies.back();
    compositeDraw.vertexCount = 3;
    compositeDraw.passIndex = 6;
    list[6].AddDraw(compositeDraw);

    Render(list);
}

} // namespace banal::rhi
