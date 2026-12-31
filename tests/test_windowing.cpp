// test_windowing.cpp – basic Vulkan headless surface test.
// This test is only compiled when BS_RENDERER_WINDOWING is ON.
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererWindow.hpp>
#include <doctest/doctest.h>

#if defined(BS_RENDERER_WINDOWING) && defined(BS_RENDERER_HAS_VULKAN)
using namespace banal::rhi;

TEST_CASE("Vulkan headless surface creation") {
    // Create a null window with dummy size.
    NullWindow win(128, 128, "Test");
    // Create Vulkan device. The constructor will create a headless surface.
    auto device = CreateVulkanDevice();
    REQUIRE(device != nullptr);
}
#endif
