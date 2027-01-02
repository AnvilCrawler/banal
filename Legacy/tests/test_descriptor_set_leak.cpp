// tests/test_descriptor_set_leak.cpp — M14 fix: the per-frame lighting
// descriptor sets must not leak the pool.
//
// Before the fix, every lighting pass allocated fresh descriptor sets from
// the shared lighting pool and nothing ever freed them, so the 64-set pool
// was exhausted within a few dozen frames and further frames could not
// allocate. The fix resets the pool once per frame, after the queue has been
// waited on at
// VulkanCommandBuffer::End(). 100 frames of lighting renders is the gate:
// past the pool's 64-set capacity, deterministic on Lavapipe. NOTE: Lavapipe
// does not enforce maxSets at runtime, so this test cannot itself observe the
// exhaustion (a conformant driver would throw from CheckVk around frame 17-64);
// it guards the opposite risk — that the per-frame pool reset breaks normal
// rendering — while the reset placement itself is the leak fix.
#include <banal/renderer/RendererRenderer.hpp>
#include <banal/renderer/RendererLighting.hpp>
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererContent.hpp>
#include <test_harness.hpp>

#include <vector>

// Everything below needs the real Vulkan backend (CreateVulkanDevice).
#ifdef BS_RENDERER_HAS_VULKAN

namespace {

using namespace banal;
using namespace banal::rhi;

// A quad in the x/z plane at y = 0 — enough geometry for every lighting pass
// to allocate its per-frame sets.
Mesh MakeQuadMesh(IDevice* dev) {
    Mesh mesh;
    mesh.name = "quad";
    mesh.vertices = {
        {Vec3{-2.0f, 0.0f, -2.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec2{0.0f, 0.0f}},
        {Vec3{2.0f, 0.0f, -2.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec2{1.0f, 0.0f}},
        {Vec3{2.0f, 0.0f, 2.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec2{1.0f, 1.0f}},
        {Vec3{-2.0f, 0.0f, 2.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec2{0.0f, 1.0f}},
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

std::vector<Light> MakeLeakTestLights() {
    Light sun;
    sun.type = LightType::Directional;
    sun.direction = kLightingSunDirection;
    sun.color = Color{1.0f, 1.0f, 1.0f, 1.0f};
    sun.intensity = 2.0f;

    Light point;
    point.type = LightType::Point;
    point.position = Vec3{0.5f, 1.5f, 1.0f};
    point.color = Color{1.0f, 0.8f, 0.6f, 1.0f};
    point.intensity = 1.0f;
    point.range = 5.0f;

    return {sun, point};
}

}  // namespace

BS_TEST_CASE(VulkanLighting100FramesDescriptorPoolDiscipline) {
    std::shared_ptr<IDevice> dev = CreateVulkanDevice();
    BS_CHECK(dev != nullptr);
    if (dev == nullptr) return;

    RendererConfig config;
    config.width = 64;
    config.height = 64;
    config.lighting = true;
    config.lights = MakeLeakTestLights();
    Renderer renderer(dev, config);

    Mesh quad = MakeQuadMesh(dev.get());
    Material mat;
    mat.name = "floor";
    mat.albedo = Color{0.5f, 0.5f, 0.55f, 1.0f};
    mat.roughness = 0.6f;

    DrawCommand d;
    d.mesh = &quad;
    d.material = &mat;
    d.indexed = true;
    d.indexCount = quad.IndexCount();
    d.vertexCount = quad.VertexCount();
    std::vector<DrawCommand> draws{d};

    // The lighting pool holds 64 sets and sets are never recycled within it;
    // every frame allocates fresh ones from it. Frames past that capacity
    // must still complete — the per-frame pool reset (after the queue wait in
    // VulkanCommandBuffer::End) is what makes that possible. Without the
    // reset, vkAllocateDescriptorSets fails at ~frame 64 and CheckVk throws.
    for (int frame = 0; frame < 100; ++frame) {
        renderer.RenderScene(draws);
        // m_drawCalls is per-frame: non-zero means this frame's passes ran.
        BS_CHECK(renderer.GetDrawCalls() > 0u);
    }
}

#endif  // BS_RENDERER_HAS_VULKAN
