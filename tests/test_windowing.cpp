// test_windowing.cpp — M13 windowing + swapchain acceptance tests.
// Compiled when BS_RENDERER_WINDOWING is ON; the Vulkan swapchain case is
// additionally guarded by BS_RENDERER_HAS_VULKAN (the smoke path needs the
// real backend). The null/GLFW cases cover the window abstraction itself.
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererWindow.hpp>
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#if defined(BS_RENDERER_WINDOWING)
using namespace banal::rhi;
using banal::u32;
using banal::u8;

TEST_CASE("null window semantics") {
    NullWindow window(128, 64, "Headless");
    CHECK(window.GetSize() == std::pair<u32, u32>{128, 64});
    CHECK(window.GetTitle() == "Headless");
    CHECK_FALSE(window.ShouldClose());
    CHECK(window.GetPlatformSurfaceHandle() == nullptr);
    window.PollEvents();
    window.Close();
    CHECK(window.ShouldClose());
}

TEST_CASE("glfw window lifecycle on the null platform") {
    REQUIRE(InitGlfw(/*nullPlatform=*/true));
    auto window = CreateGlfwWindow(160, 96, "GlfwNull");
    REQUIRE(window != nullptr);
    CHECK(window->GetTitle() == "GlfwNull");
    CHECK_FALSE(window->ShouldClose());
    window->PollEvents();
    auto size = window->GetSize();
    CHECK(size.first >= 160u);
    CHECK(size.second >= 96u);
    window.reset();
    ShutdownGlfw();
}

#if defined(BS_RENDERER_HAS_VULKAN)
TEST_CASE("headless swapchain renders, presents and reads back") {
    auto device = CreateVulkanDevice();
    if (device == nullptr) return;  // no Vulkan available in this environment

    std::vector<u8> rgba;
    std::string error;
    const bool ok = RunHeadlessSwapchainSmoke(*device, 64, 64, &rgba, &error);
    INFO("swapchain smoke: " << error
         << " first px=" << (rgba.size() >= 8 ? std::to_string(rgba[0]) + "," + std::to_string(rgba[1]) + ","
                                               + std::to_string(rgba[2]) + "," + std::to_string(rgba[3]) : "n/a"));
    REQUIRE(ok);
    REQUIRE(rgba.size() == 64u * 64u * 4u);

    // Clear color (0.25, 0.5, 0.75, 1.0): every pixel must match within
    // 8-bit rounding (bytes are B,G,R,A for the chosen B8G8R8A8 formats).
    int maxDiff = 0;
    for (size_t i = 0; i < rgba.size(); i += 4) {
        maxDiff = std::max(maxDiff, std::abs(static_cast<int>(rgba[i + 0]) - 191));
        maxDiff = std::max(maxDiff, std::abs(static_cast<int>(rgba[i + 1]) - 128));
        maxDiff = std::max(maxDiff, std::abs(static_cast<int>(rgba[i + 2]) - 64));
    }
    CHECK(maxDiff <= 2);
    for (size_t i = 3; i < rgba.size(); i += 4) {
        CHECK(rgba[i] >= 253);
    }
}
#endif // BS_RENDERER_HAS_VULKAN
#endif // BS_RENDERER_WINDOWING
