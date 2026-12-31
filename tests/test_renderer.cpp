// Renderer tests (spec 06, M4): the NVRHI-style abstraction and its headless null
// backend. Everything runs on CPU — clears fill a CPU buffer, draws are counted — so
// the framebuffer can be read back and golden-compared. No Vulkan, no GPU.
#include <banal/renderer/RendererRenderer.hpp>
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererPass.hpp>
#include <banal/renderer/RendererContent.hpp>
#include "test_harness.hpp"

#include <utility>

using namespace banal;
using namespace banal::rhi;

namespace {

// Build a cpu-accessible render target + its RTV. Returns both so the test keeps the
// resource alive (the view holds a raw pointer into it).
std::pair<std::shared_ptr<IResource>, std::shared_ptr<IResourceView>>
MakeRenderTarget(std::shared_ptr<IDevice> dev, u32 w, u32 h, Format fmt, Color clear) {
    ResourceDesc desc;
    desc.type = ResourceType::Texture;
    desc.format = fmt;
    desc.width = w;
    desc.height = h;
    desc.cpuAccessible = true;
    auto res = dev->CreateResource(desc);

    ResourceViewDesc view;
    view.type = ResourceViewType::RenderTarget;
    view.format = fmt;
    view.resource = res->GetId();
    auto rtv = dev->CreateView(view);

    Pass pass;
    pass.name = "test";
    pass.clearColor = clear;
    pass.renderTargets.push_back(rtv.get());
    return {res, rtv};
}

inline u8 ToByte(f32 c) {
    const f32 cl = std::min<f32>(1.0f, std::max<f32>(0.0f, c));
    return static_cast<u8>(cl * 255.0f + 0.5f);
}

} // namespace

BS_TEST_CASE(NullDeviceReportsBackend) {
    auto dev = CreateNullDevice();
    BS_CHECK(dev != nullptr);
    BS_CHECK(std::string(dev->GetName()) == std::string("Null (headless)"));
}

BS_TEST_CASE(FormatByteWidth) {
    BS_CHECK_EQ(FormatBytesPerPixel(Format::RGBA8_UNORM), 4);
    BS_CHECK_EQ(FormatBytesPerPixel(Format::RG8_UNORM), 2);
    BS_CHECK_EQ(FormatBytesPerPixel(Format::R8_UNORM), 1);
    BS_CHECK_EQ(FormatBytesPerPixel(Format::R32_FLOAT), 4);
    BS_CHECK_EQ(FormatBytesPerPixel(Format::Unknown), 0);
}

BS_TEST_CASE(ClearRenderTargetFillsFramebuffer) {
    auto dev = CreateNullDevice();
    const u32 w = 4, h = 4;
    auto [res, rtv] = MakeRenderTarget(dev, w, h, Format::RGBA8_UNORM, {0.5f, 0.25f, 0.1f, 1.0f});

    RendererConfig cfg;
    cfg.width = w;
    cfg.height = h;
    Renderer renderer(dev, cfg);

    Pass pass;
    pass.name = "clear";
    pass.clearColor = {0.5f, 0.25f, 0.1f, 1.0f};
    pass.renderTargets.push_back(rtv.get());

    PassList list;
    list.Add(pass);
    renderer.Render(list);

    const auto& fb = renderer.GetFramebuffer();
    BS_CHECK_EQ(fb.size(), static_cast<u64>(w) * h * 4);
    BS_CHECK(std::string(renderer.GetBackendName()) == std::string("Null (headless)"));

    const u8 r = ToByte(0.5f), g = ToByte(0.25f), b = ToByte(0.1f), a = ToByte(1.0f);
    for (u64 i = 0; i < fb.size(); i += 4) {
        BS_CHECK_EQ(fb[i], r);
        BS_CHECK_EQ(fb[i + 1], g);
        BS_CHECK_EQ(fb[i + 2], b);
        BS_CHECK_EQ(fb[i + 3], a);
    }
}

BS_TEST_CASE(PassOrderingLastClearWins) {
    auto dev = CreateNullDevice();
    const u32 w = 2, h = 2;

    // First pass clears to colour A; second pass clears the same target to colour B.
    auto [resA, rtvA] = MakeRenderTarget(dev, w, h, Format::RGBA8_UNORM, {0.1f, 0.1f, 0.1f, 1.0f});
    auto [resB, rtvB] = MakeRenderTarget(dev, w, h, Format::RGBA8_UNORM, {0.9f, 0.05f, 0.02f, 1.0f});

    PassList list;
    Pass p0;
    p0.name = "first";
    p0.clearColor = {0.1f, 0.1f, 0.1f, 1.0f};
    p0.renderTargets.push_back(rtvA.get());
    Pass p1;
    p1.name = "second";
    p1.clearColor = {0.9f, 0.05f, 0.02f, 1.0f};
    p1.renderTargets.push_back(rtvB.get());
    list.Add(std::move(p0));
    list.Add(std::move(p1));

    RendererConfig cfg;
    cfg.width = w;
    cfg.height = h;
    Renderer renderer(dev, cfg);
    renderer.Render(list);

    const auto& fb = renderer.GetFramebuffer();
    BS_CHECK_EQ(fb.size(), static_cast<u64>(w) * h * 4);
    // The final framebuffer is the last pass's clear (colour B).
    BS_CHECK_EQ(fb[0], ToByte(0.9f));
    BS_CHECK_EQ(fb[1], ToByte(0.05f));
    BS_CHECK_EQ(fb[2], ToByte(0.02f));
    BS_CHECK_EQ(fb[3], ToByte(1.0f));
}

BS_TEST_CASE(DrawCallsAreRecorded) {
    auto dev = CreateNullDevice();
    auto [res, rtv] = MakeRenderTarget(dev, 2, 2, Format::RGBA8_UNORM, {0.0f, 0.0f, 0.0f, 1.0f});

    Pass pass;
    pass.name = "draws";
    pass.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
    pass.renderTargets.push_back(rtv.get());

    Mesh mesh;
    mesh.vertices = {{{0, 0, 0}, {0, 0, 1}, {0, 0}},
                     {{1, 0, 0}, {0, 0, 1}, {1, 0}},
                     {{0, 1, 0}, {0, 0, 1}, {0, 1}}};
    Material mat;
    mat.albedo = {1.0f, 0.0f, 0.0f, 1.0f};

    DrawCommand d;
    d.mesh = &mesh;
    d.material = &mat;
    d.vertexCount = mesh.VertexCount();
    d.indexed = false;
    d.instanceCount = 3;
    pass.AddDraw(d);

    Renderer renderer(dev, RendererConfig{});
    PassList list;
    list.Add(pass);
    renderer.Render(list);

    BS_CHECK_EQ(renderer.GetDrawCalls(), 3);  // 3 instances
}

BS_TEST_CASE(RenderSceneDumpsDrawsIntoForwardPass) {
    auto dev = CreateNullDevice();
    auto [res, rtv] = MakeRenderTarget(dev, 2, 2, Format::RGBA8_UNORM, {0.2f, 0.3f, 0.4f, 1.0f});

    PassList list = GetDefaultPassList();
    BS_CHECK_EQ(list.Size(), 3u);  // prepass, forward+, post

    DrawCommand d;
    d.vertexCount = 3;
    d.indexed = false;
    std::vector<DrawCommand> scene{d, d, d};

    Renderer renderer(dev, RendererConfig{});
    renderer.RenderScene(scene);

    BS_CHECK_EQ(renderer.GetDrawCalls(), 3);
    BS_CHECK(std::string(list[1].name) == std::string("ForwardPlus"));
}

#ifdef BS_RENDERER_HAS_VULKAN
BS_TEST_CASE(VulkanBackendClearsAndReadsBackColorTarget) {
    auto dev = CreateVulkanDevice();
    if (dev == nullptr) {
        BS_WARN("Vulkan backend unavailable on this host");
        return;
    }
    BS_CHECK(std::string(dev->GetName()) == std::string("Vulkan (offscreen)"));

    ResourceDesc desc;
    desc.type = ResourceType::Texture;
    desc.format = Format::RGBA8_UNORM;
    desc.width = 4;
    desc.height = 4;
    desc.cpuAccessible = true;
    auto res = dev->CreateResource(desc);
    BS_CHECK(res != nullptr);
    BS_CHECK_EQ(res->GetDataSize(), static_cast<u64>(4 * 4 * 4));

    ResourceViewDesc view;
    view.type = ResourceViewType::RenderTarget;
    view.format = Format::RGBA8_UNORM;
    view.resource = res->GetId();
    auto rtv = dev->CreateView(view);
    BS_CHECK(rtv != nullptr);

    Pass pass;
    pass.name = "clear";
    pass.clearColor = {0.25f, 0.5f, 0.75f, 1.0f};
    pass.renderTargets.push_back(rtv.get());

    PassList list;
    list.Add(pass);

    RendererConfig cfg;
    cfg.width = 4;
    cfg.height = 4;
    Renderer renderer(dev, cfg);
    renderer.Render(list);

    const auto& fb = renderer.GetFramebuffer();
    BS_CHECK_EQ(fb.size(), static_cast<u64>(4 * 4 * 4));
    for (u64 i = 0; i < fb.size(); i += 4) {
        BS_CHECK_EQ(fb[i], ToByte(0.25f));
        BS_CHECK_EQ(fb[i + 1], ToByte(0.5f));
        BS_CHECK_EQ(fb[i + 2], ToByte(0.75f));
        BS_CHECK_EQ(fb[i + 3], ToByte(1.0f));
    }
    BS_CHECK_EQ(renderer.GetTransitions(), 1);
}
#endif
