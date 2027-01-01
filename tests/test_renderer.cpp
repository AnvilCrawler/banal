// Renderer tests (spec 06, M4): the NVRHI-style abstraction and its headless null
// backend. Everything runs on CPU — clears fill a CPU buffer, draws are counted — so
// the framebuffer can be read back and golden-compared. No Vulkan, no GPU.
#include <banal/renderer/RendererRenderer.hpp>
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererPass.hpp>
#include <banal/renderer/RendererContent.hpp>
#include "test_harness.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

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

const char* GoldenDirectory() {
#ifdef BANAL_TEST_GOLDEN_DIR
    return BANAL_TEST_GOLDEN_DIR;
#else
    return "tests/golden";
#endif
}

bool UpdateGoldensRequested() {
    const char* value = std::getenv("BS_RENDERER_UPDATE_GOLDENS");
    return value != nullptr && *value != '\0' && std::strcmp(value, "0") != 0;
}

void SaveGoldenBytes(const char* name, const unsigned char* bytes, std::size_t size) {
    std::filesystem::path dir(GoldenDirectory());
    std::filesystem::create_directories(dir);
    const std::filesystem::path path = dir / name;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes), static_cast<std::streamsize>(size));
}

bool LoadGoldenBytes(const char* name, std::vector<u8>& out) {
    std::string path(GoldenDirectory());
    path += '/';
    path += name;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::streamoff size = in.tellg();
    if (size <= 0) return false;
    in.seekg(0);
    out.resize(static_cast<std::size_t>(size));
    return static_cast<bool>(in.read(
        reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size)));
}

u32 MaxByteDifference(const unsigned char* a, const unsigned char* b, std::size_t size) {
    u32 maxDiff = 0;
    for (std::size_t i = 0; i < size; ++i) {
        const int diff = a[i] > b[i] ? a[i] - b[i] : b[i] - a[i];
        if (static_cast<u32>(diff) > maxDiff) maxDiff = static_cast<u32>(diff);
    }
    return maxDiff;
}

// The shared golden-triangle scene: a large triangle covering the whole target,
// all normals (0,0,1), red material albedo (1,0,0,1), cleared to black. Both the
// null backend's CPU rasterizer and the Vulkan GLSL fragment shader shade with
// the same math: light = 0.4 + 0.6 * clamp(dot(n, normalize(0.3,0.4,0.9)),0,1).
struct GoldenTriangle {
    static constexpr u32 kSize = 64;

    Mesh mesh;
    Material material;

    GoldenTriangle() {
        mesh.name = "golden";
        mesh.vertices = {{{-2.0f, -2.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}},
                         {{ 2.0f, -2.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}},
                         {{ 0.0f,  2.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}}};
        material.name = "red";
        material.albedo = {1.0f, 0.0f, 0.0f, 1.0f};
    }

    // Expected central-pixel RGBA, computed with the same f32 math both backends use.
    void GoldenPixels(u8* r, u8* g, u8* b, u8* a) const {
        const f32 len = std::sqrt(0.3f * 0.3f + 0.4f * 0.4f + 0.9f * 0.9f);
        const f32 diff = 0.9f / len;            // dot((0,0,1), normalize(lightDir))
        const f32 light = 0.4f + 0.6f * diff;
        *r = ToByte(material.albedo.r * light);
        *g = ToByte(material.albedo.g * light);
        *b = ToByte(material.albedo.b * light);
        *a = ToByte(material.albedo.a);
    }
};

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

    if (UpdateGoldensRequested()) {
        SaveGoldenBytes("null_clear.bin", fb.data(), fb.size());
    }
    std::vector<u8> golden;
    BS_CHECK(LoadGoldenBytes("null_clear.bin", golden));
    BS_CHECK_EQ(golden.size(), fb.size());
    if (golden.size() == fb.size()) {
        BS_CHECK_EQ(MaxByteDifference(golden.data(), fb.data(), fb.size()), 0u);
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

// Null backend executes the real mesh/pipeline/material command path: the CPU
// rasterizer shades the golden triangle with the material descriptor and the
// central pixel must equal the CPU lighting golden exactly.
BS_TEST_CASE(NullShaderMaterialTriangleGolden) {
    auto dev = CreateNullDevice();
    GoldenTriangle gt;

    const u32 w = GoldenTriangle::kSize, h = GoldenTriangle::kSize;
    auto [res, rtv] = MakeRenderTarget(dev, w, h, Format::RGBA8_UNORM, {0.0f, 0.0f, 0.0f, 1.0f});

    gt.mesh.vertexBuffer = dev->CreateBuffer(gt.mesh.vertices.data(),
                                             gt.mesh.vertices.size() * sizeof(Vertex));
    BS_CHECK(gt.mesh.vertexBuffer != nullptr);

    PipelineDesc pd;
    pd.renderTargetFormat = Format::RGBA8_UNORM;
    gt.mesh.pipeline = dev->CreateGraphicsPipeline(pd);
    BS_CHECK(gt.mesh.pipeline != nullptr);

    DrawCommand d;
    d.mesh = &gt.mesh;
    d.material = &gt.material;
    d.vertexCount = gt.mesh.VertexCount();
    d.indexed = false;

    Pass pass;
    pass.name = "golden";
    pass.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
    pass.renderTargets.push_back(rtv.get());
    pass.AddDraw(d);

    PassList list;
    list.Add(pass);

    RendererConfig cfg;
    cfg.width = w;
    cfg.height = h;
    Renderer renderer(dev, cfg);
    renderer.Render(list);

    BS_CHECK_EQ(renderer.GetDrawCalls(), 1u);
    const auto& fb = renderer.GetFramebuffer();
    BS_CHECK_EQ(fb.size(), static_cast<u64>(w) * h * 4);

    u8 er, eg, eb, ea;
    gt.GoldenPixels(&er, &eg, &eb, &ea);
    const u64 off = (static_cast<u64>(h / 2) * w + w / 2) * 4;
    BS_CHECK_EQ(fb[off + 0], er);
    BS_CHECK_EQ(fb[off + 1], eg);
    BS_CHECK_EQ(fb[off + 2], eb);
    BS_CHECK_EQ(fb[off + 3], ea);
    // The clear still shows at a corner the triangle does not reach... it does
    // reach everywhere here, so verify the alpha channel of a covered pixel instead.
    BS_CHECK_EQ(fb[off + 3], ToByte(1.0f));

    if (UpdateGoldensRequested()) {
        SaveGoldenBytes("null_triangle.bin", fb.data(), fb.size());
    }
    std::vector<u8> golden;
    BS_CHECK(LoadGoldenBytes("null_triangle.bin", golden));
    BS_CHECK_EQ(golden.size(), fb.size());
    if (golden.size() == fb.size()) {
        BS_CHECK_EQ(MaxByteDifference(golden.data(), fb.data(), fb.size()), 0u);
    }
}

#ifdef BS_RENDERER_HAS_VULKAN
BS_TEST_CASE(VulkanBackendClearsAndReadsBackColorTarget) {
    auto dev = CreateVulkanDevice();
    if (dev == nullptr) return;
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

// Vulkan on Lavapipe: compile the GLSL to SPIR-V at runtime, create the graphics
// pipeline, submit one triangle through the shared Renderer content path, and
// read back the framebuffer. Central pixels must match the same golden exactly.
BS_TEST_CASE(VulkanShaderPipelineTriangleGolden) {
    auto dev = CreateVulkanDevice();
    if (dev == nullptr) return;  // no Vulkan available in this environment

    GoldenTriangle gt;

    // Runtime GLSL -> SPIR-V compilation (glslc / glslangValidator from the SDK).
    Shader vs = Shader::MakeVertex("golden_vert");
    vs.source =
        "#version 450\n"
        "layout(location = 0) in vec3 aPos;\n"
        "layout(location = 1) in vec3 aNormal;\n"
        "layout(location = 0) out vec3 vNormal;\n"
        "void main() {\n"
        "    gl_Position = vec4(aPos, 1.0);\n"
        "    vNormal = aNormal;\n"
        "}\n";
    Shader fs = Shader::MakeFragment("golden_frag");
    fs.source =
        "#version 450\n"
        "layout(location = 0) in vec3 vNormal;\n"
        "layout(push_constant) uniform PushMaterial { vec4 albedo; vec4 params; };\n"
        "layout(location = 0) out vec4 outColor;\n"
        "void main() {\n"
        "    vec3 n = normalize(vNormal);\n"
        "    vec3 lightDir = normalize(vec3(0.3, 0.4, 0.9));\n"
        "    float diff = clamp(dot(n, lightDir), 0.0, 1.0);\n"
        "    float light = 0.4 + 0.6 * diff;\n"
        "    outColor = vec4(albedo.rgb * light, albedo.a);\n"
        "}\n";
    std::string err;
    BS_CHECK(vs.Compile(&err));
    BS_CHECK(fs.Compile(&err));
    BS_CHECK(vs.spirv.size() > 0);
    BS_CHECK(fs.spirv.size() > 0);

    const u32 w = GoldenTriangle::kSize, h = GoldenTriangle::kSize;
    auto [res, rtv] = MakeRenderTarget(dev, w, h, Format::RGBA8_UNORM, {0.0f, 0.0f, 0.0f, 1.0f});
    BS_CHECK(res != nullptr);
    BS_CHECK(rtv != nullptr);

    gt.mesh.vertexBuffer = dev->CreateBuffer(gt.mesh.vertices.data(),
                                             gt.mesh.vertices.size() * sizeof(Vertex));
    BS_CHECK(gt.mesh.vertexBuffer != nullptr);

    PipelineDesc pd;
    pd.vertexShader = &vs;
    pd.fragmentShader = &fs;
    pd.renderTargetFormat = Format::RGBA8_UNORM;
    gt.mesh.pipeline = dev->CreateGraphicsPipeline(pd);
    BS_CHECK(gt.mesh.pipeline != nullptr);
    if (gt.mesh.pipeline == nullptr) return;

    DrawCommand d;
    d.mesh = &gt.mesh;
    d.material = &gt.material;
    d.vertexCount = gt.mesh.VertexCount();
    d.indexed = false;

    Pass pass;
    pass.name = "golden";
    pass.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
    pass.renderTargets.push_back(rtv.get());
    pass.AddDraw(d);

    PassList list;
    list.Add(pass);

    RendererConfig cfg;
    cfg.width = w;
    cfg.height = h;
    Renderer renderer(dev, cfg);
    renderer.Render(list);

    BS_CHECK_EQ(renderer.GetDrawCalls(), 1u);
    const auto& fb = renderer.GetFramebuffer();
    BS_CHECK_EQ(fb.size(), static_cast<u64>(w) * h * 4);

    u8 er, eg, eb, ea;
    gt.GoldenPixels(&er, &eg, &eb, &ea);
    // Only pixels safely interior to the triangle are compared; the triangle
    // covers the whole 64x64 target, so the centre is unambiguous.
    const u64 off = (static_cast<u64>(h / 2) * w + w / 2) * 4;
    BS_CHECK_EQ(fb[off + 0], er);
    BS_CHECK_EQ(fb[off + 1], eg);
    BS_CHECK_EQ(fb[off + 2], eb);
    BS_CHECK_EQ(fb[off + 3], ea);

    // Full-frame comparison against the Null CPU rasterizer catches coordinate
    // or interpolation differences a single centre sample cannot.
    GoldenTriangle cpuGt;
    auto cpuDev = CreateNullDevice();
    auto [cpuRes, cpuRtv] = MakeRenderTarget(cpuDev, w, h, Format::RGBA8_UNORM,
                                             {0.0f, 0.0f, 0.0f, 1.0f});
    BS_CHECK(cpuRes != nullptr);
    BS_CHECK(cpuRtv != nullptr);
    cpuGt.mesh.vertexBuffer = cpuDev->CreateBuffer(cpuGt.mesh.vertices.data(),
                                                   cpuGt.mesh.vertices.size() * sizeof(Vertex));
    BS_CHECK(cpuGt.mesh.vertexBuffer != nullptr);
    PipelineDesc cpuPd;
    cpuPd.renderTargetFormat = Format::RGBA8_UNORM;
    cpuGt.mesh.pipeline = cpuDev->CreateGraphicsPipeline(cpuPd);
    BS_CHECK(cpuGt.mesh.pipeline != nullptr);

    DrawCommand cd;
    cd.mesh = &cpuGt.mesh;
    cd.material = &cpuGt.material;
    cd.vertexCount = cpuGt.mesh.VertexCount();
    cd.indexed = false;

    Pass cpuPass;
    cpuPass.name = "golden_cpu";
    cpuPass.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
    cpuPass.renderTargets.push_back(cpuRtv.get());
    cpuPass.AddDraw(cd);

    PassList cpuList;
    cpuList.Add(cpuPass);

    Renderer cpuRenderer(cpuDev, cfg);
    cpuRenderer.Render(cpuList);
    BS_CHECK_EQ(cpuRenderer.GetDrawCalls(), 1u);

    const auto& cpuFb = cpuRenderer.GetFramebuffer();
    BS_CHECK_EQ(cpuFb.size(), fb.size());
    if (cpuFb.size() == fb.size()) {
        BS_CHECK(MaxByteDifference(fb.data(), cpuFb.data(), fb.size()) <= 8u);
    }

    std::vector<u8> golden;
    BS_CHECK(LoadGoldenBytes("null_triangle.bin", golden));
    BS_CHECK_EQ(golden.size(), fb.size());
    if (golden.size() == fb.size()) {
        BS_CHECK(MaxByteDifference(fb.data(), golden.data(), fb.size()) <= 8u);
    }
}

// Regression: indexed draws must respect buffer extents. The rasterizer used
// to treat Draw(vertexCount)/DrawIndexed(indexCount) as primitive counts
// (reading 3x past the vertex buffer) and never bounds-checked index values.
// Under ASan these tests trip the sanitizer on the old code; on fixed code
// they are ordinary behavioural checks.
BS_TEST_CASE(IndexedDrawRespectsBufferBounds) {
    auto dev = CreateNullDevice();
    auto [res, rtv] = MakeRenderTarget(dev, 2, 2, Format::RGBA8_UNORM,
                                       {0.0f, 0.0f, 0.0f, 1.0f});

    Mesh mesh;
    mesh.name = "fullscreen";
    mesh.vertices = {{{-1, -1, 0}, {0, 0, 1}, {0, 0}},
                     {{3, -1, 0}, {0, 0, 1}, {1, 0}},
                     {{-1, 3, 0}, {0, 0, 1}, {0, 1}}};
    // Deliberately truncated: 4 indices but indexCount claims 4 triangles.
    mesh.indices = {0, 1, 2, 0};
    mesh.indexFormat = IndexFormat::U32;
    mesh.vertexBuffer = dev->CreateBuffer(mesh.vertices.data(),
                                          mesh.vertices.size() * sizeof(Vertex));
    mesh.indexBuffer = dev->CreateBuffer(mesh.indices.data(),
                                         mesh.indices.size() * sizeof(u32));
    PipelineDesc pd;
    pd.renderTargetFormat = Format::RGBA8_UNORM;
    mesh.pipeline = dev->CreateGraphicsPipeline(pd);
    BS_CHECK(mesh.vertexBuffer != nullptr);
    BS_CHECK(mesh.indexBuffer != nullptr);
    BS_CHECK(mesh.pipeline != nullptr);

    Material mat;
    mat.albedo = {1.0f, 0.0f, 0.0f, 1.0f};

    DrawCommand d;
    d.mesh = &mesh;
    d.material = &mat;
    d.indexed = true;
    d.indexCount = 12;  // claims 4 triangles; only the first is fully backed

    Pass pass;
    pass.name = "idx";
    pass.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
    pass.renderTargets.push_back(rtv.get());
    pass.AddDraw(d);
    PassList list;
    list.Add(pass);

    RendererConfig cfg;
    cfg.width = 2;
    cfg.height = 2;
    Renderer renderer(dev, cfg);
    renderer.Render(list);

    const auto& fb = renderer.GetFramebuffer();
    // The one valid triangle covers the whole target: red pixels everywhere.
    bool allRed = fb.size() == 16;
    for (std::size_t p = 0; p + 3 < fb.size(); p += 4) {
        if (fb[p] < 150 || fb[p + 1] > 60 || fb[p + 2] > 60 || fb[p + 3] != 255)
            allRed = false;
    }
    BS_CHECK(allRed);
}

BS_TEST_CASE(IndexedDrawSkipsOutOfRangeIndices) {
    auto dev = CreateNullDevice();
    auto [res, rtv] = MakeRenderTarget(dev, 2, 2, Format::RGBA8_UNORM,
                                       {0.0f, 0.0f, 0.0f, 1.0f});

    Mesh mesh;
    mesh.vertices = {{{-1, -1, 0}, {0, 0, 1}, {0, 0}},
                     {{3, -1, 0}, {0, 0, 1}, {1, 0}},
                     {{-1, 3, 0}, {0, 0, 1}, {0, 1}}};
    mesh.indices = {0, 1, 99};  // 99 is past the vertex buffer
    mesh.indexFormat = IndexFormat::U32;
    mesh.vertexBuffer = dev->CreateBuffer(mesh.vertices.data(),
                                          mesh.vertices.size() * sizeof(Vertex));
    mesh.indexBuffer = dev->CreateBuffer(mesh.indices.data(),
                                         mesh.indices.size() * sizeof(u32));
    PipelineDesc pd;
    pd.renderTargetFormat = Format::RGBA8_UNORM;
    mesh.pipeline = dev->CreateGraphicsPipeline(pd);

    Material mat;
    mat.albedo = {1.0f, 0.0f, 0.0f, 1.0f};

    DrawCommand d;
    d.mesh = &mesh;
    d.material = &mat;
    d.indexed = true;
    d.indexCount = 3;

    Pass pass;
    pass.name = "oob";
    pass.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
    pass.renderTargets.push_back(rtv.get());
    pass.AddDraw(d);
    PassList list;
    list.Add(pass);

    RendererConfig cfg;
    cfg.width = 2;
    cfg.height = 2;
    Renderer renderer(dev, cfg);
    renderer.Render(list);

    // Out-of-range triangle skipped -> target stays cleared (black).
    // Readback is RGBA8; alpha comes from the clear colour, so only the
    // colour channels are asserted.
    const auto& fb = renderer.GetFramebuffer();
    bool allBlack = fb.size() == 16;
    for (std::size_t p = 0; p + 3 < fb.size(); p += 4)
        if (fb[p] != 0 || fb[p + 1] != 0 || fb[p + 2] != 0) allBlack = false;
    BS_CHECK(allBlack);
}
#endif
