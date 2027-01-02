// banal/rhi/RendererRenderer.cpp — executes a pass list through the device backend.
// Spec 06. Backend-agnostic: the renderer records commands into a command buffer
// from the device and submits it. With the null backend the clears already filled
// the CPU framebuffer, so submit is a no-op and the final render target is read back
// for golden comparison.
#include <banal/renderer/RendererRenderer.hpp>
#include <banal/core/Asserts.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <tuple>

namespace banal::rhi {
namespace {

// Extra push-constant bytes (offset 32; the material descriptor keeps 0..32).
// GTAO: (radius in texels, strength, pad, pad).
void PushGtaoParams(std::vector<u8>& out) {
    out.assign(16u, 0u);
    const f32 params[4] = {3.0f, 1.0f, 0.0f, 0.0f};
    std::memcpy(out.data(), params, sizeof(params));
}

// Composite: (pad, bloom strength, exposure, pad).
void PushCompositeParams(std::vector<u8>& out) {
    out.assign(16u, 0u);
    const f32 params[4] = {0.0f, 1.5f, 1.0f, 0.0f};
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

    auto makeTarget = [this, w, h](Format format, bool cpuAccessible, u32 size) {
        ResourceDesc desc;
        desc.type = ResourceType::Texture;
        desc.format = format;
        desc.width = size > 0 ? size : w;
        desc.height = size > 0 ? size : h;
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

    // Pass targets. The shadow map and the scene depth are real D32 depth
    // attachments (not colour tricks), so the shadow pass writes depth and the
    // GTAO pass can sample geometry depth later in the frame.
    constexpr u32 kShadowMapSize = 128u;
    // BS_RENDERER_DEBUG_DUMP additionally makes the intermediate attachments
    // host-readable so RenderScene can write them out (see below). Off by
    // default: a readback copy per attachment is not something the shipping
    // frame should pay for.
    const bool debugReadback = std::getenv("BS_RENDERER_DEBUG_DUMP") != nullptr;
    std::tie(m_lightShadowResource, m_lightShadowView) =
        makeTarget(Format::D32_FLOAT, debugReadback, kShadowMapSize);
    std::tie(m_lightDepthResource, m_lightDepthView) =
        makeTarget(Format::D32_FLOAT, debugReadback, 0u);
    std::tie(m_lightHdrResource, m_lightHdrView) =
        makeTarget(Format::RGBA16F, debugReadback, 0u);
    std::tie(m_lightAoResource, m_lightAoView) =
        makeTarget(Format::R8_UNORM, debugReadback, 0u);
    std::tie(m_lightFinalResource, m_lightFinalView) =
        makeTarget(Format::RGBA8_UNORM, true, 0u);

    // Fullscreen triangle for the GTAO / composite passes (same coverage as
    // the golden triangle: NDC +-2 covers the whole target).
    m_fullscreenMesh = std::make_shared<Mesh>();
    m_fullscreenMesh->name = "fullscreen";
    // Classic fullscreen triangle: the -2..2 "covers the frame" triangle only
    // maps UV [0.25,0.75] over the viewport, which would sample the centre
    // quarter of the HDR target magnified. The overshooting triangle keeps
    // vUv == ndc * 0.5 + 0.5 exactly across the visible pixels.
    m_fullscreenMesh->vertices = {
        {Vec3{-1.0f, -1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec2{0.0f, 0.0f}},
        {Vec3{3.0f, -1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec2{2.0f, 0.0f}},
        {Vec3{-1.0f, 3.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec2{0.0f, 2.0f}},
    };
    const u8* fullscreenBegin = reinterpret_cast<const u8*>(m_fullscreenMesh->vertices.data());
    const std::vector<u8> fullscreenBytes(
        fullscreenBegin,
        fullscreenBegin + m_fullscreenMesh->vertices.size() * sizeof(Vertex));
    m_fullscreenMesh->vertexBuffer =
        m_device->CreateBuffer(fullscreenBytes.data(), static_cast<u32>(fullscreenBytes.size()));
    BS_ASSERT_MSG(m_fullscreenMesh->vertexBuffer != nullptr, "Fullscreen buffer failed");

    m_lightingShaders = MakeLightingShaders();
    auto makePipeline = [this](const Shader* vs, const Shader* fs, Format target,
                               Format depth, bool depthWrite) {
        PipelineDesc desc;
        desc.vertexShader = vs;
        desc.fragmentShader = fs;
        desc.renderTargetFormat = target;
        desc.depthFormat = depth;
        desc.depthWrite = depthWrite;
        desc.cullTriangle = false;   // two-sided: thin ground + boxes both ways
        desc.lighting = true;
        std::shared_ptr<IPipeline> pipeline = m_device->CreateGraphicsPipeline(desc);
        BS_ASSERT_MSG(pipeline != nullptr, "Lighting pipeline creation failed");
        return pipeline;
    };
    // Shadow: depth-only subpass (no colour attachment).
    m_shadowPipeline = makePipeline(&m_lightingShaders.shadowVertex,
                                    &m_lightingShaders.shadowFragment, Format::Unknown,
                                    Format::D32_FLOAT, true);
    // Main: HDR colour + D32 depth, depth test and write on.
    m_mainPipeline = makePipeline(&m_lightingShaders.mainVertex,
                                  &m_lightingShaders.mainFragment, Format::RGBA16F,
                                  Format::D32_FLOAT, true);
    // Screen-space passes: colour only, no depth access.
    m_gtaoPipeline = makePipeline(&m_lightingShaders.gtaoVertex,
                                  &m_lightingShaders.gtaoFragment, Format::R8_UNORM,
                                  Format::Unknown, false);
    m_compositePipeline = makePipeline(&m_lightingShaders.compositeVertex,
                                       &m_lightingShaders.compositeFragment,
                                       Format::RGBA8_UNORM, Format::Unknown, false);

    // Fixed camera and sun frames (shared with the golden tests), and the
    // camera parameters the depth-based passes un-project with.
    m_cameraViewProj = MakeCameraViewProj();
    m_lightViewProj = MakeLightViewProj(kLightingSunDirection, kLightingSunOrthoSize,
                                        kLightingSunNear, kLightingSunFar);
    const Vec3 forward = kLightingCameraCenter - kLightingCameraEye;
    const f32 forwardLen = std::sqrt(forward.x * forward.x + forward.y * forward.y +
                                     forward.z * forward.z);
    m_viewDir = Vec4{-forward.x / forwardLen, -forward.y / forwardLen,
                     -forward.z / forwardLen, 0.0f};
    m_cameraParams = Vec4{kLightingCameraOrthoSize, kLightingCameraNear, kLightingCameraFar,
                          1.0f / static_cast<f32>(w)};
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

            // Engine-level buffer bounds guard: a draw must never read past
            // the mesh's buffers. A Vulkan draw of an out-of-range index
            // makes the driver read unmapped vertex memory, so truncate to
            // whole triangles whose indices are all in range. (The null
            // backend has its own equivalent guard; this protects every
            // backend that consumes raw draw counts.)
            if (d.indexed) {
                u32 safe = d.indexCount;
                if (d.mesh != nullptr) {
                    safe = std::min<u32>(safe, static_cast<u32>(d.mesh->indices.size()));
                    const u32 nv = static_cast<u32>(d.mesh->vertices.size());
                    u32 good = 0;
                    while (good + 3 <= safe) {
                        const u32 i0 = d.mesh->indices[good];
                        const u32 i1 = d.mesh->indices[good + 1];
                        const u32 i2 = d.mesh->indices[good + 2];
                        if (i0 >= nv || i1 >= nv || i2 >= nv) break;
                        good += 3;
                    }
                    safe = good;
                }
                cmd->DrawIndexed(safe, d.instanceCount);
            } else {
                u32 safe = d.vertexCount;
                if (d.mesh != nullptr) {
                    safe = std::min<u32>(safe, static_cast<u32>(d.mesh->vertices.size()));
                    safe -= safe % 3u;
                }
                cmd->Draw(safe, d.instanceCount);
            }
        }

        // Each pass ends before the next one starts: on a real backend this
        // closes the render pass so the next pass can sample what this one
        // wrote.
        cmd->EndPass();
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

    // Per-frame uniform block (lights + camera/sun projections + camera frame
    // parameters), bound to every lighting pass at descriptor slot 1. The GPU
    // copy is padded past the packed bytes: the PBR shader's dynamic loop may
    // read ahead, and the CPU driver faults on over-reads.
    std::vector<u8> sceneBytes = PackSceneBuffer(m_config.lights, m_cameraViewProj,
                                                 m_lightViewProj, m_cameraParams, m_viewDir);
    if (m_lightBuffer == nullptr || sceneBytes != m_lightBufferBytes) {
        m_lightBufferBytes = std::move(sceneBytes);
        m_lightBuffer = m_device->CreateBuffer(m_lightBufferBytes.data(),
                                               static_cast<u32>(m_lightBufferBytes.size()));
        BS_ASSERT_MSG(m_lightBuffer != nullptr, "Scene buffer creation failed");
    }

    PassList list = GetLightingPassList();
    BS_ASSERT_MSG(list.Size() == 7, "Lighting pass list must have seven passes");

    // Pass 3 ShadowDepth: depth-only, rasterises the scene into the sun's D32 map.
    list[3].depthStencil = m_lightShadowView.get();
    list[3].storageBuffers.assign(2, nullptr);
    list[3].storageBuffers[1] = m_lightBuffer.get();

    // Pass 4 LightingMain: multi-light PBR into HDR, with the scene depth
    // attachment written alongside (depth test + write on) for GTAO to read.
    list[4].renderTargets.push_back(m_lightHdrView.get());
    list[4].depthStencil = m_lightDepthView.get();
    list[4].storageBuffers.assign(2, nullptr);
    list[4].storageBuffers[1] = m_lightBuffer.get();
    list[4].shaderResources.assign(2, nullptr);
    list[4].shaderResources[0] = m_lightShadowView.get();   // slot 0: sun depth map

    // Pass 5 GTAO: screen-space occlusion from the scene DEPTH attachment.
    list[5].renderTargets.push_back(m_lightAoView.get());
    list[5].storageBuffers.assign(2, nullptr);
    list[5].storageBuffers[1] = m_lightBuffer.get();
    list[5].shaderResources.assign(3, nullptr);
    list[5].shaderResources[2] = m_lightDepthView.get();    // slot 2: scene depth
    PushGtaoParams(list[5].pushConstants);

    // Pass 6 CompositeHDR: HDR + AO -> bloom + ACES -> the RGBA8 readback target.
    list[6].renderTargets.push_back(m_lightFinalView.get());
    list[6].storageBuffers.assign(2, nullptr);
    list[6].storageBuffers[1] = m_lightBuffer.get();
    list[6].shaderResources.assign(4, nullptr);
    list[6].shaderResources[2] = m_lightHdrView.get();      // slot 2: HDR colour
    list[6].shaderResources[3] = m_lightAoView.get();       // slot 3: AO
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

    // Debug aid, off unless BS_RENDERER_DEBUG_DUMP names a directory: writes the
    // intermediate lighting targets so a broken stage can be identified offline.
    if (const char* dumpDir = std::getenv("BS_RENDERER_DEBUG_DUMP"); dumpDir != nullptr) {
        auto writeRaw = [dumpDir](const char* name, const std::shared_ptr<IResource>& res) {
            if (res == nullptr || res->GetData() == nullptr || res->GetDataSize() == 0u) return;
            const std::string path = std::string(dumpDir) + "/dbg_" + name + ".bin";
            if (std::FILE* f = std::fopen(path.c_str(), "wb")) {
                std::fwrite(res->GetData(), 1, res->GetDataSize(), f);
                std::fclose(f);
            }
        };
        writeRaw("shadow", m_lightShadowResource);
        writeRaw("hdr", m_lightHdrResource);
        writeRaw("ao", m_lightAoResource);
        writeRaw("depth", m_lightDepthResource);
    }
}

} // namespace banal::rhi
