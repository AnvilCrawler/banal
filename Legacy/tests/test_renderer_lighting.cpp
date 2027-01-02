// tests/test_renderer_lighting.cpp — M12 full lighting stack (spec 06).
//
// Null backend: structural/feature coverage only (pass-list shape, light
// buffer packing, Mat4 helpers, shader compilation, pipeline creation and a
// full lighting RenderScene that must not crash and must produce the right
// framebuffer size). Pixel-accurate coverage lives in the Vulkan golden below,
// which runs on the deterministic Lavapipe CPU driver.
#include <banal/renderer/RendererRenderer.hpp>
#include <banal/renderer/RendererLighting.hpp>
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererPass.hpp>
#include <banal/renderer/RendererContent.hpp>
#include <banal/renderer/ShaderCompiler.hpp>
#include <test_harness.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace banal;
using namespace banal::rhi;

// ---------------------------------------------------------------------------
// Golden helpers (same mechanism as tests/test_renderer.cpp).
// ---------------------------------------------------------------------------

std::filesystem::path GoldenDirectory() {
#ifdef BANAL_TEST_GOLDEN_DIR
    return std::filesystem::path(BANAL_TEST_GOLDEN_DIR);
#else
    return std::filesystem::path(__FILE__).parent_path() / "golden";
#endif
}

bool UpdateGoldensRequested() {
    const char* env = std::getenv("BS_RENDERER_UPDATE_GOLDENS");
    return env != nullptr && std::string(env) != "0";
}

void SaveGoldenBytes(const std::filesystem::path& dir, const std::string& name,
                     const std::vector<u8>& bytes) {
    std::filesystem::create_directories(dir);
    std::ofstream out(dir / name, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::vector<u8> LoadGoldenBytes(const std::filesystem::path& dir, const std::string& name,
                                bool* found) {
    std::ifstream in(dir / name, std::ios::binary);
    if (!in) {
        *found = false;
        return {};
    }
    std::vector<u8> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    *found = true;
    return bytes;
}

u32 MaxByteDifference(const std::vector<u8>& a, const std::vector<u8>& b) {
    if (a.size() != b.size()) return 0xFFFFFFFFu;
    u32 worst = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        worst = std::max(worst, static_cast<u32>(std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]))));
    }
    return worst;
}

// ---------------------------------------------------------------------------
// Scene helpers.
// ---------------------------------------------------------------------------

// Full-target triangle (NDC +-2 covers the whole target), normals +Z, red
// albedo — same geometry family as the golden triangle in test_renderer.cpp.
// Used by the structural null-backend cases; the golden renders real 3D.
Mesh MakeTriangleMesh(IDevice* dev) {
    Mesh mesh;
    mesh.name = "triangle";
    mesh.vertices = {
        {Vec3{-2.0f, -2.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec2{0.0f, 0.0f}},
        {Vec3{2.0f, -2.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec2{1.0f, 0.0f}},
        {Vec3{0.0f, 2.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}, Vec2{0.5f, 1.0f}},
    };
    mesh.vertexBuffer = dev->CreateBuffer(mesh.vertices.data(),
                                          mesh.vertices.size() * sizeof(Vertex));
    return mesh;
}

// An axis-aligned box: 24 vertices (four per face, outward normals) and 36
// indices, so the PBR pass shades each face by its own normal and the lit and
// shadowed sides of the same box differ.
Mesh MakeBoxMesh(IDevice* dev, const std::string& name, const Vec3& center,
                 const Vec3& half) {
    Mesh mesh;
    mesh.name = name;
    struct Face { Vec3 n; Vec3 c[4]; };
    const f32 x = half.x, y = half.y, z = half.z;
    const Face faces[6] = {
        {{0.0f, 0.0f, 1.0f}, {{-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z}}},
        {{0.0f, 0.0f, -1.0f}, {{x, -y, -z}, {-x, -y, -z}, {-x, y, -z}, {x, y, -z}}},
        {{1.0f, 0.0f, 0.0f}, {{x, -y, z}, {x, -y, -z}, {x, y, -z}, {x, y, z}}},
        {{-1.0f, 0.0f, 0.0f}, {{-x, -y, -z}, {-x, -y, z}, {-x, y, z}, {-x, y, -z}}},
        {{0.0f, 1.0f, 0.0f}, {{-x, y, z}, {x, y, z}, {x, y, -z}, {-x, y, -z}}},
        {{0.0f, -1.0f, 0.0f}, {{-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z}}},
    };
    for (const Face& f : faces) {
        const u32 base = static_cast<u32>(mesh.vertices.size());
        for (const Vec3& corner : f.c) {
            mesh.vertices.push_back({Vec3{center.x + corner.x, center.y + corner.y,
                                          center.z + corner.z},
                                     f.n, Vec2{0.5f, 0.5f}});
        }
        const u32 quad[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
        for (u32 i : quad) mesh.indices.push_back(i);
    }
    mesh.vertexBuffer = dev->CreateBuffer(mesh.vertices.data(),
                                          mesh.vertices.size() * sizeof(Vertex));
    mesh.indexBuffer = dev->CreateBuffer(mesh.indices.data(),
                                         mesh.indices.size() * sizeof(u32));
    mesh.indexFormat = IndexFormat::U32;
    return mesh;
}

// Ground plane in the x/z plane at y = 0, normal +y.
Mesh MakeGroundMesh(IDevice* dev, f32 extent) {
    Mesh mesh;
    mesh.name = "ground";
    mesh.vertices = {
        {Vec3{-extent, 0.0f, -extent}, Vec3{0.0f, 1.0f, 0.0f}, Vec2{0.0f, 0.0f}},
        {Vec3{extent, 0.0f, -extent}, Vec3{0.0f, 1.0f, 0.0f}, Vec2{1.0f, 0.0f}},
        {Vec3{extent, 0.0f, extent}, Vec3{0.0f, 1.0f, 0.0f}, Vec2{1.0f, 1.0f}},
        {Vec3{-extent, 0.0f, extent}, Vec3{0.0f, 1.0f, 0.0f}, Vec2{0.0f, 1.0f}},
    };
    const u32 quad[6] = {0u, 1u, 2u, 0u, 2u, 3u};
    for (u32 i : quad) mesh.indices.push_back(i);
    mesh.vertexBuffer = dev->CreateBuffer(mesh.vertices.data(),
                                          mesh.vertices.size() * sizeof(Vertex));
    mesh.indexBuffer = dev->CreateBuffer(mesh.indices.data(),
                                         mesh.indices.size() * sizeof(u32));
    mesh.indexFormat = IndexFormat::U32;
    return mesh;
}

// Sun along the fixed shadow-camera direction (RendererLighting.hpp) plus one
// warm point light. Intensities stay modest: the composite tonemaps, and a
// blown-out frame would make the structure checks meaningless.
std::vector<Light> MakeTestLights() {
    Light sun;
    sun.type = LightType::Directional;
    sun.direction = kLightingSunDirection;
    sun.color = Color{1.0f, 0.98f, 0.94f, 1.0f};
    sun.intensity = 2.2f;

    Light point;
    point.type = LightType::Point;
    point.position = Vec3{-0.4f, 1.5f, 1.9f};
    point.color = Color{1.0f, 0.72f, 0.45f, 1.0f};
    point.intensity = 0.9f;
    point.range = 5.0f;

    return {sun, point};
}

// ---------------------------------------------------------------------------
// Null-backend structural tests.
// ---------------------------------------------------------------------------

BS_TEST_CASE(LightingPassListShape) {
    const PassList& list = GetLightingPassList();
    BS_CHECK_EQ(list.Size(), 7u);
    BS_CHECK(std::string(list[0].name) == "DepthNormalPrepass");
    BS_CHECK(std::string(list[1].name) == "ForwardPlus");
    BS_CHECK(std::string(list[2].name) == "PostHDR");
    BS_CHECK(std::string(list[3].name) == kShadowDepthPassName);
    BS_CHECK(std::string(list[4].name) == kLightingMainPassName);
    BS_CHECK(std::string(list[5].name) == kGTAOPassName);
    BS_CHECK(std::string(list[6].name) == kCompositeHDRPassName);
    BS_CHECK(std::string(kShadowDepthPassName) == "ShadowDepth");
    BS_CHECK(std::string(kLightingMainPassName) == "LightingMain");
    BS_CHECK(std::string(kGTAOPassName) == "GTAO");
    BS_CHECK(std::string(kCompositeHDRPassName) == "CompositeHDR");

    // The default list is untouched by the lighting stack.
    const PassList& def = GetDefaultPassList();
    BS_CHECK_EQ(def.Size(), 3u);
    BS_CHECK(std::string(def[1].name) == "ForwardPlus");
}

BS_TEST_CASE(PackLightBufferLayout) {
    std::vector<u8> empty = PackLightBuffer({});
    BS_CHECK_EQ(empty.size(), static_cast<std::size_t>(kLightHeaderBytes));
    BS_CHECK_EQ(static_cast<u32>(empty[0]), 0u);

    // Own lights with distinct values: packing must not depend on whatever the
    // scene tests happen to light their set with.
    std::vector<Light> lights;
    {
        Light sun;
        sun.type = LightType::Directional;
        sun.direction = Vec3{0.3f, 0.4f, -0.9f};
        sun.color = Color{1.0f, 1.0f, 1.0f, 1.0f};
        sun.intensity = 3.0f;
        sun.range = 99.0f;  // ignored for a directional light
        Light point;
        point.type = LightType::Point;
        point.position = Vec3{1.0f, 1.0f, 1.0f};
        point.color = Color{1.0f, 0.5f, 0.25f, 1.0f};
        point.intensity = 2.0f;
        point.range = 4.0f;
        lights = {sun, point};
    }
    std::vector<u8> bytes = PackLightBuffer(lights);
    BS_CHECK_EQ(bytes.size(),
                static_cast<std::size_t>(kLightHeaderBytes + 2u * kLightRecordBytes));
    BS_CHECK_EQ(static_cast<u32>(bytes[0]), 2u);  // count
    BS_CHECK_EQ(static_cast<u32>(bytes[1]), 0u);  // padding

    // First record: directional light at origin, direction (0.3,0.4,-0.9),
    // intensity 3, type flag 0; the range field is forced to 0.
    const u8* rec0 = bytes.data() + kLightHeaderBytes;
    auto readF32 = [](const u8* p) {
        f32 value;
        std::memcpy(&value, p, sizeof(value));
        return value;
    };
    BS_CHECK(std::fabs(readF32(rec0 + 12)) < 1e-6f);           // type = directional
    BS_CHECK(std::fabs(readF32(rec0 + 16) - 0.3f) < 1e-5f);    // direction.x
    BS_CHECK(std::fabs(readF32(rec0 + 28) - 3.0f) < 1e-5f);    // intensity
    BS_CHECK(std::fabs(readF32(rec0 + 44)) < 1e-6f);           // range = 0 for directional

    // Second record: point light, position (1,1,1), range 4, type flag 1.
    const u8* rec1 = bytes.data() + kLightHeaderBytes + kLightRecordBytes;
    BS_CHECK(std::fabs(readF32(rec1 + 0) - 1.0f) < 1e-5f);
    BS_CHECK(std::fabs(readF32(rec1 + 12) - 1.0f) < 1e-6f);    // type = point
    BS_CHECK(std::fabs(readF32(rec1 + 32) - 1.0f) < 1e-5f);    // color.r
    BS_CHECK(std::fabs(readF32(rec1 + 44) - 4.0f) < 1e-5f);    // range
}

BS_TEST_CASE(PackLightBufferClampsToCapacity) {
    // Regression: more lights than the scene block/shader capacity used to
    // grow the light buffer past kSceneBufferBytes, so PackSceneBuffer's
    // memcpy wrote past its end. 22 lights must clamp to the first
    // kMaxLights and stay within the fixed scene block.
    std::vector<Light> lights;
    for (int i = 0; i < 22; ++i) {
        Light point;
        point.type = LightType::Point;
        point.position = Vec3{static_cast<f32>(i), 1.0f, 0.0f};
        point.color = Color{1.0f, 1.0f, 1.0f, 1.0f};
        point.intensity = 1.0f;
        point.range = 4.0f;
        lights.push_back(point);
    }
    const std::vector<u8> packed = PackLightBuffer(lights);
    BS_CHECK_EQ(packed.size(),
                static_cast<std::size_t>(kLightHeaderBytes + kMaxLights * kLightRecordBytes));
    BS_CHECK_EQ(static_cast<u32>(packed[0]), kMaxLights);  // header reports the clamped count

    const std::vector<u8> scene = PackSceneBuffer(lights, Mat4{}, Mat4{}, Vec4{}, Vec4{});
    BS_CHECK_EQ(scene.size(), static_cast<std::size_t>(kSceneBufferBytes));
    // The eighth record is the last one packed (the 22nd is dropped): its
    // position.x must be 7, never 21.
    const u8* last = packed.data() + kLightHeaderBytes + (kMaxLights - 1u) * kLightRecordBytes;
    f32 x = 0.0f;
    std::memcpy(&x, last, sizeof(x));
    BS_CHECK(std::fabs(x - 7.0f) < 1e-5f);
}

BS_TEST_CASE(Mat4Helpers) {
    Mat4 identity = Mat4::Identity();
    BS_CHECK(std::fabs(identity.m[0] - 1.0f) < 1e-6f);
    BS_CHECK(std::fabs(identity.m[5] - 1.0f) < 1e-6f);
    BS_CHECK(std::fabs(identity.m[10] - 1.0f) < 1e-6f);
    BS_CHECK(std::fabs(identity.m[15] - 1.0f) < 1e-6f);
    BS_CHECK(std::fabs(identity.m[1]) < 1e-6f);

    // Ortho maps the cube corners to NDC corners.
    Mat4 ortho = Mat4::Ortho(-1.0f, 1.0f, -1.0f, 1.0f, 1.0f, 100.0f);
    Vec4 nearCenter = ortho.TransformPoint(Vec4{0.0f, 0.0f, -1.0f, 1.0f});
    BS_CHECK(std::fabs(nearCenter.x) < 1e-5f);
    BS_CHECK(std::fabs(nearCenter.y) < 1e-5f);
    BS_CHECK(std::fabs(nearCenter.z - (-1.0f)) < 1e-5f);
    Vec4 farCorner = ortho.TransformPoint(Vec4{1.0f, 1.0f, -100.0f, 1.0f});
    BS_CHECK(std::fabs(farCorner.x - 1.0f) < 1e-5f);
    BS_CHECK(std::fabs(farCorner.y - 1.0f) < 1e-5f);
    BS_CHECK(std::fabs(farCorner.z - 1.0f) < 1e-5f);

    // LookAt from +Z toward the origin with +Y up is the identity transform.
    Mat4 view = Mat4::LookAt(Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, 0.0f},
                             Vec3{0.0f, 1.0f, 0.0f});
    Vec4 eyePoint = view.TransformPoint(Vec4{0.0f, 0.0f, 5.0f, 1.0f});
    BS_CHECK(std::fabs(eyePoint.x) < 1e-5f);
    BS_CHECK(std::fabs(eyePoint.y) < 1e-5f);
    BS_CHECK(std::fabs(eyePoint.z) < 1e-5f);

    // Multiply by identity is a no-op.
    Mat4 product = ortho.Multiply(identity);
    for (u32 i = 0; i < 16u; ++i) {
        BS_CHECK(std::fabs(product.m[i] - ortho.m[i]) < 1e-5f);
    }
}

BS_TEST_CASE(MakeLightViewProjDeterministic) {
    Mat4 a = MakeLightViewProj(Vec3{0.3f, 0.4f, -0.9f}, 4.0f, 0.1f, 12.0f);
    Mat4 b = MakeLightViewProj(Vec3{0.3f, 0.4f, -0.9f}, 4.0f, 0.1f, 12.0f);
    for (u32 i = 0; i < 16u; ++i) {
        BS_CHECK(a.m[i] == b.m[i]);
    }
    Mat4 c = MakeLightViewProj(Vec3{-0.3f, 0.4f, -0.9f}, 4.0f, 0.1f, 12.0f);
    bool differs = false;
    for (u32 i = 0; i < 16u; ++i) {
        if (a.m[i] != c.m[i]) differs = true;
    }
    BS_CHECK(differs);
}

BS_TEST_CASE(LightingShadersCompile) {
    LightingShaders shaders = MakeLightingShaders();
    const Shader* all[8] = {&shaders.shadowVertex, &shaders.shadowFragment,
                            &shaders.mainVertex, &shaders.mainFragment,
                            &shaders.gtaoVertex, &shaders.gtaoFragment,
                            &shaders.compositeVertex, &shaders.compositeFragment};
    for (const Shader* shader : all) {
        BS_CHECK(!shader->source.empty());
        std::string error;
        const bool compiled = const_cast<Shader*>(shader)->Compile(&error);
        if (!compiled) {
            std::fprintf(stderr, "shader compile failed: %s\n", error.c_str());
        }
        BS_CHECK(compiled);
        BS_CHECK(!shader->spirv.empty());
        BS_CHECK(shader->spirv.size() >= 4u);
        if (shader->spirv.size() >= 4u) {
            BS_CHECK(shader->spirv[0] == 0x07230203u);  // SPIR-V magic
        }
    }
}

BS_TEST_CASE(NullLightingPipelineCreation) {
    std::shared_ptr<IDevice> dev = CreateNullDevice();
    LightingShaders shaders = MakeLightingShaders();

    PipelineDesc desc;
    desc.vertexShader = &shaders.mainVertex;
    desc.fragmentShader = &shaders.mainFragment;
    desc.renderTargetFormat = Format::RGBA16F;
    desc.depthWrite = false;
    desc.lighting = true;
    std::shared_ptr<IPipeline> pipeline = dev->CreateGraphicsPipeline(desc);
    BS_CHECK(pipeline != nullptr);
    BS_CHECK(pipeline->GetDesc().lighting);
    BS_CHECK(pipeline->GetDesc().renderTargetFormat == Format::RGBA16F);

    // RGBA16F resources allocate 8 bytes per pixel.
    BS_CHECK_EQ(FormatBytesPerPixel(Format::RGBA16F), 8u);
    ResourceDesc resDesc;
    resDesc.type = ResourceType::Texture;
    resDesc.format = Format::RGBA16F;
    resDesc.width = 4;
    resDesc.height = 4;
    std::shared_ptr<IResource> resource = dev->CreateResource(resDesc);
    BS_CHECK(resource != nullptr);
    BS_CHECK_EQ(resource->GetDataSize(), 4u * 4u * 8u);
}

BS_TEST_CASE(NullLightingRenderSceneStructural) {
    std::shared_ptr<IDevice> dev = CreateNullDevice();
    RendererConfig config;
    config.width = 64;
    config.height = 64;
    config.lighting = true;
    config.lights = MakeTestLights();
    Renderer renderer(dev, config);

    Mesh mesh = MakeTriangleMesh(dev.get());
    BS_CHECK(mesh.vertexBuffer != nullptr);

    DrawCommand draw;
    draw.mesh = &mesh;
    draw.vertexCount = 3;
    renderer.RenderScene({draw});

    BS_CHECK_EQ(renderer.GetFramebuffer().size(), 64u * 64u * 4u);
    BS_CHECK(renderer.GetDrawCalls() > 0u);
}

BS_TEST_CASE(LightingPassCarriesResources) {
    // The lighting pass list is static; the renderer binds concrete targets at
    // RenderScene time. Verify the pass struct fields round-trip.
    Pass pass;
    pass.name = "test";
    IBuffer* buffer = reinterpret_cast<IBuffer*>(0x1);
    IResourceView* view = reinterpret_cast<IResourceView*>(0x2);
    pass.storageBuffers.push_back(buffer);
    pass.shaderResources.push_back(view);
    pass.pushConstants.assign(96u, 7u);
    BS_CHECK_EQ(pass.storageBuffers.size(), 1u);
    BS_CHECK_EQ(pass.shaderResources.size(), 1u);
    BS_CHECK_EQ(pass.pushConstants.size(), 96u);
}

// ---------------------------------------------------------------------------
// Vulkan golden: deterministic Lavapipe render of the lighting stack.
// ---------------------------------------------------------------------------

#ifdef BS_RENDERER_HAS_VULKAN
namespace {

/// Measures the scene structure the lighting stack is supposed to produce, so a
/// regenerated golden cannot quietly become flat again. Regions are fixed by
/// the 64x64 scene built by the test below.
struct FrameStats {
    int redPixels = 0;
    int bluePixels = 0;
    int yellowPixels = 0;
    int groundPixels = 0;
    double groundDarkMean = 0.0;
    double groundLightMean = 0.0;
    double boxTopMean = 0.0;
    double boxSideMean = 0.0;
    std::size_t distinctColours = 0;
};

double Luminance(u8 r, u8 g, u8 b) {
    return 0.2126 * static_cast<double>(r) + 0.7152 * static_cast<double>(g) +
           0.0722 * static_cast<double>(b);
}

double RegionLuminance(const std::vector<u8>& f, int x0, int x1, int y0, int y1) {
    double sum = 0.0;
    int n = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * 64u + static_cast<std::size_t>(x)) * 4u;
            sum += Luminance(f[i], f[i + 1], f[i + 2]);
            ++n;
        }
    }
    return n > 0 ? sum / static_cast<double>(n) : 0.0;
}

FrameStats AnalyzeFrame(const std::vector<u8>& f) {
    FrameStats s;
    std::vector<std::array<u8, 3>> colours;
    std::vector<double> ground;
    colours.reserve(f.size() / 4u);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * 64u + static_cast<std::size_t>(x)) * 4u;
            const int r = f[i], g = f[i + 1], b = f[i + 2];
            colours.push_back({{f[i], f[i + 1], f[i + 2]}});
            if (r > g + 40 && r > b + 40) ++s.redPixels;            // red box
            if (b > r + 40 && b > g + 40) ++s.bluePixels;           // blue box
            if (r > 140 && g > 140 && (r > g ? r - g : g - r) < 45 && g > b + 55) ++s.yellowPixels;
            if (g > 140 && g > r + 30 && g > b + 20) ground.push_back(Luminance(f[i], f[i + 1], f[i + 2]));
        }
    }
    std::sort(colours.begin(), colours.end());
    s.distinctColours = static_cast<std::size_t>(
        std::unique(colours.begin(), colours.end()) - colours.begin());
    s.groundPixels = static_cast<int>(ground.size());
    if (ground.size() >= 20u) {
        std::sort(ground.begin(), ground.end());
        const std::size_t k = ground.size() / 20u;  // darkest/brightest 5 %
        double dark = 0.0, light = 0.0;
        for (std::size_t i = 0; i < k; ++i) dark += ground[i];
        for (std::size_t i = ground.size() - k; i < ground.size(); ++i) light += ground[i];
        s.groundDarkMean = dark / static_cast<double>(k);
        s.groundLightMean = light / static_cast<double>(k);
    }
    s.boxTopMean = RegionLuminance(f, 22, 30, 20, 25);   // upward face of the red box
    s.boxSideMean = RegionLuminance(f, 28, 33, 28, 33);  // its shaded right face
    return s;
}

} // namespace

BS_TEST_CASE(VulkanLightingGolden) {
    std::shared_ptr<IDevice> dev = CreateVulkanDevice();
    BS_CHECK(dev != nullptr);
    if (dev == nullptr) return;

    constexpr u32 kSize = 64;
    RendererConfig config;
    config.width = kSize;
    config.height = kSize;
    config.lighting = true;
    config.lights = MakeTestLights();
    Renderer renderer(dev, config);

    // Ground + three distinctly coloured boxes, lit by the fixed sun and one
    // warm point light. Everything sits inside the sun's orthographic shadow
    // volume, so the shadow pass has depth to write and the main pass has
    // occlusion to sample.
    Mesh ground = MakeGroundMesh(dev.get(), 4.5f);
    Mesh boxA = MakeBoxMesh(dev.get(), "boxA", Vec3{-1.10f, 0.60f, -0.40f}, Vec3{0.60f, 0.60f, 0.60f});
    Mesh boxB = MakeBoxMesh(dev.get(), "boxB", Vec3{0.85f, 0.40f, 0.80f}, Vec3{0.45f, 0.40f, 0.45f});
    Mesh boxC = MakeBoxMesh(dev.get(), "boxC", Vec3{1.50f, 0.90f, -1.00f}, Vec3{0.40f, 0.90f, 0.40f});

    Material groundMat;
    groundMat.name = "ground";
    groundMat.albedo = Color{0.15f, 0.80f, 0.20f, 1.0f};
    groundMat.roughness = 0.9f;
    Material matA;
    matA.name = "red";
    matA.albedo = Color{0.85f, 0.08f, 0.08f, 1.0f};
    matA.roughness = 0.55f;
    Material matB;
    matB.name = "green";
    matB.albedo = Color{0.10f, 0.15f, 0.85f, 1.0f};
    matB.roughness = 0.55f;
    Material matC;
    matC.name = "blue";
    matC.albedo = Color{0.85f, 0.80f, 0.10f, 1.0f};
    matC.roughness = 0.45f;

    std::vector<DrawCommand> draws;
    struct Entry { Mesh* mesh; Material* mat; };
    const Entry entries[4] = {{&ground, &groundMat}, {&boxA, &matA}, {&boxB, &matB}, {&boxC, &matC}};
    for (const Entry& e : entries) {
        DrawCommand d;
        d.mesh = e.mesh;
        d.material = e.mat;
        d.indexed = true;
        d.indexCount = e.mesh->IndexCount();
        d.vertexCount = e.mesh->VertexCount();
        draws.push_back(d);
    }
    renderer.RenderScene(draws);

    const std::vector<u8>& framebuffer = renderer.GetFramebuffer();
    BS_CHECK_EQ(framebuffer.size(), static_cast<std::size_t>(kSize) * kSize * 4u);

    const std::filesystem::path dir = GoldenDirectory();
    bool found = false;
    std::vector<u8> golden = LoadGoldenBytes(dir, "vulkan_lighting.bin", &found);
    if (UpdateGoldensRequested()) {
        SaveGoldenBytes(dir, "vulkan_lighting.bin", framebuffer);
        BS_CHECK(true);
        return;
    }
    // A missing golden is a test failure, not an invitation to author one
    // silently: CI must never grade its own homework.
    BS_CHECK(found);
    if (!found) return;
    BS_CHECK_EQ(framebuffer.size(), golden.size());
    // A reference image must actually contain the scene: reject flat goldens
    // (e.g. an all-black render committed as "expected") by checking the
    // reference itself carries colour variation in its RGB channels.
    {
        u8 lo = 255, hi = 0;
        for (std::size_t i = 0; i + 3 < golden.size(); i += 4) {
            for (std::size_t c = 0; c < 3; ++c) {
                lo = golden[i + c] < lo ? golden[i + c] : lo;
                hi = golden[i + c] > hi ? golden[i + c] : hi;
            }
        }
        BS_CHECK(static_cast<u32>(hi) - static_cast<u32>(lo) > 16u);
    }
    // Structural guard on the reference image. The golden comparison above
    // only proves "unchanged"; these checks prove the frame actually contains
    // the lit scene, so regenerating a golden cannot hide a broken pass.
    {
        const FrameStats s = AnalyzeFrame(golden);
        // Ground plane plus three distinctly coloured boxes must all be present.
        BS_CHECK(s.groundPixels > 500);
        BS_CHECK(s.redPixels > 60);
        BS_CHECK(s.bluePixels > 60);
        BS_CHECK(s.yellowPixels > 60);
        // Per-pixel shading, not four flat quads: a real tonemapped frame
        // carries a long tail of distinct colours.
        BS_CHECK(s.distinctColours >= 200u);
        // Shadow mapping: a flat ground under a directional light is shaded
        // uniformly, so a dark cluster adjacent to the boxes is cast shadow.
        // (Verified against the debug dump: GTAO reads 255 = fully open there,
        // so the darkening is the shadow map, not ambient occlusion.)
        BS_CHECK(s.groundLightMean > 0.0);
        BS_CHECK(s.groundDarkMean < s.groundLightMean * 0.85);
        // Directional shading: the box top faces the sun, its side does not.
        BS_CHECK(s.boxTopMean > s.boxSideMean * 1.4);
    }
    BS_CHECK(MaxByteDifference(framebuffer, golden) <= 8u);
}
#endif

} // namespace