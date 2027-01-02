// banal/renderer/src/RendererWindowGlfw.cpp — GLFW window backend (M13).
// Only compiled when BS_RENDERER_WINDOWING is ON. Windows are created with
// GLFW_NO_API; Vulkan owns all pixels via the surface/swapchain path.
#ifdef BS_RENDERER_WINDOWING

#include <banal/renderer/RendererWindow.hpp>

#define GLFW_INCLUDE_NONE 1  // Vulkan owns the pixels; no GL headers.
#include <GLFW/glfw3.h>

#include <memory>

namespace banal::rhi {
namespace {

int g_glfwRefs = 0;

} // namespace

bool InitGlfw(bool nullPlatform) {
    if (g_glfwRefs > 0) {
        ++g_glfwRefs;
        return true;
    }
#ifdef GLFW_PLATFORM
    if (nullPlatform) {
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
    }
#else
    (void)nullPlatform;  // GLFW_PLATFORM hint needs GLFW 3.4.
#endif
    if (glfwInit() != GLFW_TRUE) {
        return false;
    }
    ++g_glfwRefs;
    return true;
}

void ShutdownGlfw() {
    if (g_glfwRefs <= 0) {
        return;
    }
    if (--g_glfwRefs == 0) {
        glfwTerminate();
    }
}

class GlfwWindow final : public IWindow {
public:
    GlfwWindow(u32 width, u32 height, const std::string& title)
        : m_title(title) {
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
        m_window = glfwCreateWindow(static_cast<int>(width), static_cast<int>(height),
                                    title.c_str(), nullptr, nullptr);
    }

    ~GlfwWindow() override {
        if (m_window != nullptr) {
            glfwDestroyWindow(m_window);
        }
    }

    std::pair<u32, u32> GetSize() const override {
        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(m_window, &width, &height);
        return {static_cast<u32>(width), static_cast<u32>(height)};
    }

    const std::string& GetTitle() const override { return m_title; }

    bool ShouldClose() const override { return glfwWindowShouldClose(m_window) == GLFW_TRUE; }

    void PollEvents() override { glfwPollEvents(); }

    void* GetPlatformSurfaceHandle() const override { return m_window; }

    bool IsValid() const { return m_window != nullptr; }

private:
    GLFWwindow* m_window = nullptr;
    std::string m_title;
};

std::shared_ptr<IWindow> CreateGlfwWindow(u32 width, u32 height, const std::string& title) {
    auto window = std::make_shared<GlfwWindow>(width, height, title);
    if (!window->IsValid()) {
        return nullptr;
    }
    return window;
}

} // namespace banal::rhi

#endif // BS_RENDERER_WINDOWING
