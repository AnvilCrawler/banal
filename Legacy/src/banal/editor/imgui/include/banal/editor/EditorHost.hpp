#pragma once
// banal/editor/imgui/include/banal/editor/EditorHost.hpp — the interactive
// editor host (spec 10, M14).
//
// A GLFW window (from M13's RendererWindow) + an ImGui context + the official
// ImGui Vulkan backend, rendering the ImGui-free EditorModel. All ImGui/GLFW/
// Vulkan types live here; the model stays pure C++ so it is unit-testable
// headless. The ImGui draw code calls into the model and never touches the
// command surface directly.
#include <banal/core/Base.hpp>
#include <banal/editor/EditorModel.hpp>
#include <banal/renderer/RendererWindow.hpp>

#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace banal::editor {

// Interactive editor host. Owns the GLFW window, ImGui context, and Vulkan
// backend. windowing=false builds a null window (headless CI path); the draw
// loop is identical either way.
class EditorHost {
public:
    // Sets up the window + ImGui + Vulkan backend. On failure m_ready stays
    // false and m_error holds a human-readable reason.
    //
    // visibleWindow=true requests a REAL-platform GLFW window: a visible
    // window whenever a display exists. The old host forced GLFW's null
    // platform, so it could never show pixels (the M14 "invisible window"
    // defect); the null platform (default) remains the display-less CI path.
    EditorHost(Ref<EditorModel> model, bool windowing, banal::rhi::IDevice& device,
               bool visibleWindow = false);
    ~EditorHost();

    EditorHost(const EditorHost&) = delete;
    EditorHost& operator=(const EditorHost&) = delete;

    // Run one frame: update the model, draw the panels, render. Returns true if
    // the frame produced non-empty ImGui draw data.
    bool RunFrame(double frameTimeMs);

    // Rasterize the draw data produced by the last RunFrame() into a real
    // RGBA8 target via ImGui_ImplVulkan_RenderDrawData, then read the pixels
    // back. outMeanBrightness/outPeakBrightness are the mean/peak channel
    // value (0..255) of the rendered frame. Draw-list production alone was the
    // M14 defect: the data was never rasterized. This closes the loop and
    // proves pixels land, on any Vulkan device (including headless lavapipe,
    // where no window is presentable).
    bool RenderFrameToPixels(std::vector<std::uint8_t>* outRgba,
                             double* outMeanBrightness, std::uint32_t* outPeakBrightness);

    // Poll window events (no-op on the null platform).
    void PollEvents();

    // Acceptance-test accessors.
    bool Ready() const { return m_ready; }
    const std::string& Error() const { return m_error; }
    const ImDrawData* DrawData() const { return m_drawData; }
    std::size_t FrameCount() const { return m_frameCount; }
    banal::rhi::IWindow* Window() const { return m_window.get(); }

private:
    bool InitVulkan();
    void DrawPanels();
    bool EnsureRenderTarget();
    void DestroyRenderTarget();

    Ref<EditorModel> m_model;
    bool m_windowing;
    bool m_visibleWindow;
    banal::rhi::IDevice& m_device;
    std::shared_ptr<banal::rhi::IWindow> m_window;
    bool m_ready = false;
    bool m_glfwInit = false;
    std::string m_error;

    ImGuiContext* m_ctx = nullptr;
    ImDrawData* m_drawData = nullptr;
    std::size_t m_frameCount = 0;

    // Offscreen RGBA8 target used by RenderFrameToPixels().
    VkImage m_rtImage = VK_NULL_HANDLE;
    VkDeviceMemory m_rtMemory = VK_NULL_HANDLE;
    VkImageView m_rtView = VK_NULL_HANDLE;
    VkSampler m_rtSampler = VK_NULL_HANDLE;
    VkExtent2D m_rtExtent{};
};

} // namespace banal::editor
