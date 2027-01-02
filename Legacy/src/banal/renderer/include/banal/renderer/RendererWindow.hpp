// banal/rhi/RendererWindow.hpp — window abstraction for Vulkan surfaces (M13).
// The GLFW backend (RendererWindowGlfw.cpp) is compiled behind
// BS_RENDERER_WINDOWING; the null stub is always available so windowless
// builds keep behaving exactly like before.
#ifndef BANAL_RENDERER_WINDOW_HPP
#define BANAL_RENDERER_WINDOW_HPP

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <banal/core/Base.hpp>

namespace banal::rhi {

struct IWindow {
    virtual ~IWindow() = default;
    virtual std::pair<u32, u32> GetSize() const = 0;
    virtual const std::string& GetTitle() const = 0;
    virtual bool ShouldClose() const = 0;
    virtual void PollEvents() = 0;
    virtual void* GetPlatformSurfaceHandle() const = 0;
};

class NullWindow : public IWindow {
public:
    NullWindow(u32 width, u32 height, const std::string& title)
        : m_width(width), m_height(height), m_title(title) {}
    std::pair<u32, u32> GetSize() const override { return {m_width, m_height}; }
    const std::string& GetTitle() const override { return m_title; }
    bool ShouldClose() const override { return m_shouldClose; }
    void PollEvents() override {}
    void* GetPlatformSurfaceHandle() const override { return nullptr; }
    void Close() { m_shouldClose = true; }

private:
    u32 m_width;
    u32 m_height;
    std::string m_title;
    bool m_shouldClose = false;
};

#ifdef BS_RENDERER_WINDOWING
// Initialize GLFW once (refcounted). With nullPlatform=true GLFW's display-less
// null platform is selected, which still supports the full window/event-loop
// API — this is the CI path. Returns false when initialization fails.
bool InitGlfw(bool nullPlatform);
void ShutdownGlfw();

// Create a Vulkan-oriented GLFW window. InitGlfw() must have succeeded first;
// returns nullptr when window creation fails.
std::shared_ptr<IWindow> CreateGlfwWindow(u32 width, u32 height, const std::string& title);

// End-to-end swapchain smoke against a Vulkan device: creates a VkSurfaceKHR
// (VK_EXT_headless_surface), a swapchain on it, renders one clear-color frame,
// presents it and reads the pixels back into RGBA bytes (outRgba). Returns
// false with an explanatory message when the path is unsupported.
bool RunHeadlessSwapchainSmoke(class IDevice& device, u32 width, u32 height,
                               std::vector<u8>* outRgba, std::string* outError);
#endif

} // namespace banal::rhi

#endif // BANAL_RENDERER_WINDOW_HPP
