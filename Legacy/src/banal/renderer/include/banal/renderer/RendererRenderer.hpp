#pragma once
// banal/rhi/RendererRenderer.hpp — the renderer: executes a pass list through a
// backend and exposes the resulting framebuffer for readback / golden comparison.
// Spec 06. The renderer is backend-agnostic: it records commands into a command
// buffer from the device and then submits it. With the null backend the framebuffer
// is a CPU buffer that tests can inspect.
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererLighting.hpp>
#include <banal/renderer/RendererPass.hpp>
#include <banal/renderer/RendererContent.hpp>
#include <cstdint>
#include <memory>
#include <vector>

namespace banal::rhi {

struct RendererConfig {
    u32 width = 1920;
    u32 height = 1080;
    Color clearColor{0.1f, 0.1f, 0.15f, 1.0f};
    bool hdr = true;
    Format targetFormat = Format::RGBA8_UNORM;
    // M12: opt-in full lighting stack. When true, RenderScene uses the extended
    // pass list (shadow depth, PBR main, GTAO, HDR composite) and `lights`
    // feed the light buffer. Default false keeps every existing behaviour.
    bool lighting = false;
    std::vector<Light> lights;
};

class Renderer {
public:
    Renderer(std::shared_ptr<IDevice> device, const RendererConfig& config);
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Execute a pass list to completion. Clears each pass's targets, records its
    // draws, submits the command buffer, then readbacks the final render target.
    void Render(const PassList& passList);

    // Convenience: render a scene described as a flat list of draws into the
    // default pass list's main pass.
    void RenderScene(const std::vector<DrawCommand>& draws);

    // Frame statistics (useful for tests and the editor HUD).
    u64 GetDrawCalls() const { return m_drawCalls; }
    u64 GetDispatches() const { return m_dispatches; }
    u64 GetTransitions() const { return m_transitions; }
    const char* GetBackendName() const { return m_backendName; }

    // Readback of the final render target (null backend only).
    const std::vector<u8>& GetFramebuffer() const { return m_framebuffer; }
    u32 GetFrameWidth() const { return m_config.width; }
    u32 GetFrameHeight() const { return m_config.height; }

    IDevice* GetDevice() const { return m_device.get(); }

private:
    // M12 lighting state, created lazily on the first lighting RenderScene.
    void EnsureLighting();

    std::shared_ptr<IDevice> m_device;
    RendererConfig m_config;
    const char* m_backendName = "unknown";
    u64 m_drawCalls = 0;
    u64 m_dispatches = 0;
    u64 m_transitions = 0;
    std::vector<u8> m_framebuffer;

    bool m_lightingReady = false;
    LightingShaders m_lightingShaders;
    std::shared_ptr<IResource> m_lightShadowResource;
    std::shared_ptr<IResourceView> m_lightShadowView;
    // The main pass's D32 depth attachment: written while the HDR colour target
    // is active, then sampled by the GTAO pass.
    std::shared_ptr<IResource> m_lightDepthResource;
    std::shared_ptr<IResourceView> m_lightDepthView;
    std::shared_ptr<IResource> m_lightHdrResource;
    std::shared_ptr<IResourceView> m_lightHdrView;
    std::shared_ptr<IResource> m_lightAoResource;
    std::shared_ptr<IResourceView> m_lightAoView;
    std::shared_ptr<IResource> m_lightFinalResource;
    std::shared_ptr<IResourceView> m_lightFinalView;
    std::shared_ptr<IBuffer> m_lightBuffer;
    std::vector<u8> m_lightBufferBytes;   // scene block bytes currently uploaded
    std::shared_ptr<Mesh> m_fullscreenMesh;
    std::shared_ptr<IPipeline> m_shadowPipeline;
    std::shared_ptr<IPipeline> m_mainPipeline;
    std::shared_ptr<IPipeline> m_gtaoPipeline;
    std::shared_ptr<IPipeline> m_compositePipeline;
    // Camera and sun frames (fixed; see RendererLighting.hpp) plus the camera
    // direction the PBR pass uses for its view vector.
    Mat4 m_lightViewProj;
    Mat4 m_cameraViewProj;
    Vec4 m_cameraParams{0.0f, 0.0f, 0.0f, 0.0f};
    Vec4 m_viewDir{0.0f, 0.0f, 1.0f, 0.0f};
};

} // namespace banal::rhi
