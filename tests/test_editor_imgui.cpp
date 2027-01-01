// test_editor_imgui.cpp — M14 ImGui editor acceptance test.
//
// Compiled into banal_imgui_tests, which only exists when BS_EDITOR_IMGUI is ON
// (i.e. BS_RENDERER_WINDOWING + BS_RENDERER_VULKAN both ON). It inits GLFW on
// the null platform, builds the ImGui Vulkan backend via EditorHost, renders
// >=1 frame, and asserts no error + non-empty ImGui draw data.
#include <banal/editor/EditorHost.hpp>
#include <banal/editor/EditorModel.hpp>
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererWindow.hpp>
#include <doctest/doctest.h>

#include <banal/ecs/Components.hpp>
#include <banal/ecs/Entity.hpp>
#include <banal/ecs/Scene.hpp>

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#if defined(BS_RENDERER_WINDOWING) && defined(BS_RENDERER_HAS_VULKAN)
using namespace banal;
using namespace banal::editor;
using namespace banal::ecs;

TEST_CASE("imgui editor renders a headless frame") {
    // Build a small scene the editor can render.
    auto scene = Ref<Scene>::Create("EditorScene");
    auto model = Ref<EditorModel>::Create(scene);
    auto& surface = model->Surface();
    CHECK(surface.CreateEntity("Root") == CommandError::None);
    Entity root = surface.Scene().GetEntities()[0];
    CHECK(surface.CreateEntity("Child") == CommandError::None);
    Entity child = surface.Scene().GetEntities().back();
    CHECK(surface.SetParent(child, root) == CommandError::None);
    CHECK(model->Select(root) == CommandError::None);
    model->Update(16.0, 1);

    auto device = rhi::CreateVulkanDevice();
    if (device == nullptr) return;  // no Vulkan available in this environment

    // windowing=true -> GLFW null platform + ImGui Vulkan backend.
    EditorHost host(std::move(model), /*windowing=*/true, *device);
    INFO("editor host: " << (host.Ready() ? "ready" : host.Error()));
    REQUIRE(host.Ready());

    bool rendered = false;
    for (int i = 0; i < 3; ++i) {
        rendered = host.RunFrame(0.016);
        host.PollEvents();
    }
    INFO("editor host rendered=" << rendered);
    REQUIRE(rendered);

    const ImDrawData* data = host.DrawData();
    REQUIRE(data != nullptr);
    CHECK(data->CmdListsCount > 0);
    CHECK(data->TotalVtxCount > 0);
}

// M14 regression: the original host stopped at draw-data production — the
// draw lists were never rasterized, the window was always on the invisible
// null platform, and banalEditor never built an EditorHost at all. This case
// rasterizes the panels through ImGui_ImplVulkan_RenderDrawData into a real
// RGBA8 target and reads the pixels back: a black frame fails the test.
TEST_CASE("imgui editor rasterizes a visible frame to pixels") {
    auto scene = Ref<Scene>::Create("EditorPixelScene");
    auto model = Ref<EditorModel>::Create(scene);
    auto& surface = model->Surface();
    CHECK(surface.CreateEntity("Root") == CommandError::None);
    CHECK(surface.CreateEntity("Panel Target") == CommandError::None);
    CHECK(model->Select(surface.Scene().GetEntities()[0]) == CommandError::None);
    model->Update(16.0, 1);

    auto device = rhi::CreateVulkanDevice();
    if (device == nullptr) return;  // no Vulkan available in this environment

    EditorHost host(std::move(model), /*windowing=*/true, *device);
    INFO("editor host: " << (host.Ready() ? "ready" : host.Error()));
    REQUIRE(host.Ready());
    // The first ImGui frame is backend warm-up (font atlas upload); the
    // panels draw from the second frame on — same loop as the headless case.
    bool ran = false;
    for (int i = 0; i < 3 && !ran; ++i) ran = host.RunFrame(0.016);
    REQUIRE(ran);

    std::vector<std::uint8_t> rgba;
    double mean = 0.0;
    std::uint32_t peak = 0;
    const bool rendered = host.RenderFrameToPixels(&rgba, &mean, &peak);
    INFO("render-to-pixels: " << (rendered ? "ok" : host.Error())
                              << " mean=" << mean << " peak=" << peak);
    REQUIRE(rendered);
    CHECK(rgba.size() == 1280u * 720u * 4u);
    // ImGui panels + default font over a black clear: real content is on
    // screen. A renderer that draws nothing leaves mean == peak == 0.
    CHECK(peak > 0u);
    CHECK(mean > 1.0);
}

// M14 regression, visible-window half: with a display present (CI's Xvfb in
// the Vulkan job, DISPLAY exported) the host must create a REAL GLFW window,
// not the null-platform stand-in. Skipped when no display exists.
TEST_CASE("imgui editor opens a real window when a display exists") {
    if (std::getenv("DISPLAY") == nullptr && std::getenv("WAYLAND_DISPLAY") == nullptr) {
        MESSAGE("no DISPLAY/WAYLAND_DISPLAY — visible window path not testable here");
        return;
    }
    auto scene = Ref<Scene>::Create("EditorWindowScene");
    auto model = Ref<EditorModel>::Create(scene);
    CHECK(model->Surface().CreateEntity("Root") == CommandError::None);
    model->Update(16.0, 1);

    auto device = rhi::CreateVulkanDevice();
    if (device == nullptr) return;

    EditorHost host(std::move(model), /*windowing=*/true, *device,
                    /*visibleWindow=*/true);
    INFO("visible-window host: " << (host.Ready() ? "ready" : host.Error()));
    REQUIRE(host.Ready());
    REQUIRE(host.Window() != nullptr);
    const auto [width, height] = host.Window()->GetSize();
    CHECK(width >= 1u);
    CHECK(height >= 1u);
    bool ran = false;
    for (int i = 0; i < 3 && !ran; ++i) ran = host.RunFrame(0.016);
    REQUIRE(ran);

    std::vector<std::uint8_t> rgba;
    double mean = 0.0;
    std::uint32_t peak = 0;
    REQUIRE_MESSAGE(host.RenderFrameToPixels(&rgba, &mean, &peak), host.Error());
    CHECK(peak > 0u);
}
#endif // BS_RENDERER_WINDOWING && BS_RENDERER_HAS_VULKAN
