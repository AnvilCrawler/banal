#pragma once
// banal/rhi/RendererPass.hpp — render passes and the fixed pass list.
// Spec 06: "a fixed pass list (no frame graph; NVRHI tracks barriers)". The engine
// uses a fixed sequence — depth/normal prepass, main forward+ pass, post/HDR —
// rather than a dynamic frame graph. Each pass clears its targets, records its
// draws, and the renderer walks the list in order.
#include <banal/renderer/RendererResource.hpp>
#include <banal/renderer/RendererContent.hpp>
#include <string>
#include <vector>

namespace banal::rhi {

struct DrawCommand {
    const Mesh* mesh = nullptr;
    const Material* material = nullptr;
    u32 vertexCount = 0;
    u32 indexCount = 0;
    u32 instanceCount = 1;
    bool indexed = false;
    i32 passIndex = -1;   // which pass in the list this draw belongs to
};

struct Pass {
    std::string name;
    std::vector<IResourceView*> renderTargets;
    IResourceView* depthStencil = nullptr;
    Color clearColor{0.0f, 0.0f, 0.0f, 1.0f};
    f32 clearDepth = 1.0f;
    u32 clearStencil = 0;
    std::vector<DrawCommand> draws;

    // M12 lighting wiring (opt-in passes). storageBuffers/shaderResources are
    // indexed by descriptor slot (null entries are skipped); pushConstants are
    // extra push-constant bytes pushed at offset 32 for every draw of the pass
    // (the material descriptor keeps offset 0).
    std::vector<IBuffer*> storageBuffers;
    std::vector<IResourceView*> shaderResources;
    std::vector<u8> pushConstants;

    void AddDraw(const DrawCommand& d) { draws.push_back(d); }
};

struct PassList {
    std::vector<Pass> passes;

    void Add(Pass&& p) { passes.push_back(std::move(p)); }
    void Add(const Pass& p) { passes.push_back(p); }
    std::size_t Size() const { return passes.size(); }
    Pass& operator[](std::size_t i) { return passes[i]; }
    const Pass& operator[](std::size_t i) const { return passes[i]; }
};

// The fixed pass list the engine always uses. Kept as a static so every frame
// shares one description; draws are appended per-frame by the renderer.
const PassList& GetDefaultPassList();

} // namespace banal::rhi
