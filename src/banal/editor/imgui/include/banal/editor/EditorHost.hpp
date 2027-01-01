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

#include <memory>
#include <string>

namespace banal::editor {

// Interactive editor host. Owns the GLFW window, ImGui context, and Vulkan
// backend. windowing=false builds a null window (headless CI path); the draw
// loop is identical either way.
class EditorHost {
public:
    // Sets up the window + ImGui + Vulkan backend. On failure m_ready stays
    // false and m_error holds a human-readable reason.
    EditorHost(Ref<EditorModel> model, bool windowing, banal::rhi::IDevice& device);
    ~EditorHost();

    EditorHost(const EditorHost&) = delete;
    EditorHost& operator=(const EditorHost&) = delete;

    // Run one frame: update the model, draw the panels, render. Returns true if
    // the frame produced non-empty ImGui draw data.
    bool RunFrame(double frameTimeMs);

    // Poll window events (no-op on the null platform).
    void PollEvents();

    // Acceptance-test accessors.
    bool Ready() const { return m_ready; }
    const std::string& Error() const { return m_error; }
    const ImDrawData* DrawData() const { return m_drawData; }
    std::size_t FrameCount() const { return m_frameCount; }

private:
    bool InitVulkan();
    void DrawPanels();

    Ref<EditorModel> m_model;
    bool m_windowing;
    banal::rhi::IDevice& m_device;
    std::shared_ptr<banal::rhi::IWindow> m_window;
    bool m_ready = false;
    bool m_glfwInit = false;
    std::string m_error;

    ImGuiContext* m_ctx = nullptr;
    ImDrawData* m_drawData = nullptr;
    std::size_t m_frameCount = 0;
};

} // namespace banal::editor
