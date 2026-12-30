#pragma once
// banal/rhi/RendererRenderer.hpp — the renderer: executes a pass list through a
// backend and exposes the resulting framebuffer for readback / golden comparison.
// Spec 06. The renderer is backend-agnostic: it records commands into a command
// buffer from the device and then submits it. With the null backend the framebuffer
// is a CPU buffer that tests can inspect.
#include <banal/renderer/RendererDevice.hpp>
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
    std::shared_ptr<IDevice> m_device;
    RendererConfig m_config;
    const char* m_backendName = "unknown";
    u64 m_drawCalls = 0;
    u64 m_dispatches = 0;
    u64 m_transitions = 0;
    std::vector<u8> m_framebuffer;
};

} // namespace banal::rhi
