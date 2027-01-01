// banal/editor/imgui/src/EditorHost.cpp — the interactive editor host (M14).
//
// GLFW window (M13's RendererWindow) + ImGui context + official ImGui Vulkan
// backend, rendering the ImGui-free EditorModel. Headless CI path uses the GLFW
// null platform so no display is required.
#include <banal/editor/EditorHost.hpp>

#include <banal/renderer/RendererDevice.hpp>

#include <GLFW/glfw3.h>  // GLFW_INCLUDE_NONE is set on this target
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

#include <string>

namespace banal::editor {

EditorHost::EditorHost(Ref<EditorModel> model, bool windowing, banal::rhi::IDevice& device)
    : m_model(std::move(model)), m_windowing(windowing), m_device(device) {
    if (m_windowing) {
        banal::rhi::InitGlfw(true);  // null platform: headless CI, no display needed
        m_window = banal::rhi::CreateGlfwWindow(1280, 720, "banalEditor");
        if (m_window == nullptr) {
            m_error = "failed to create GLFW window";
            banal::rhi::ShutdownGlfw();
            return;
        }
    }
    if (!InitVulkan()) return;
    m_ready = true;
}

EditorHost::~EditorHost() {
    if (m_ctx != nullptr) {
        if (m_glfwInit) ImGui_ImplGlfw_Shutdown();
        ImGui_ImplVulkan_Shutdown();
        ImGui::DestroyContext(m_ctx);
        m_ctx = nullptr;
    }
    m_window.reset();
    if (m_windowing) banal::rhi::ShutdownGlfw();
}

bool EditorHost::InitVulkan() {
    const banal::rhi::VulkanHandles handles = banal::rhi::GetVulkanHandles(m_device);
    if (handles.instance == VK_NULL_HANDLE || handles.device == VK_NULL_HANDLE) {
        m_error = "renderer device exposes no Vulkan handles";
        return false;
    }

    ImGui::CreateContext();
    m_ctx = ImGui::GetCurrentContext();
    if (m_ctx == nullptr) {
        m_error = "ImGui::CreateContext failed";
        return false;
    }

    // Dynamic rendering + a backend-managed descriptor pool: no render pass or
    // framebuffer to set up, which keeps the headless path minimal. Load the
    // extension entry points through our instance first (the backend does not
    // resolve vkCmdBeginRendering*KHR without this).
    ImGui_ImplVulkan_LoadFunctions(
        VK_API_VERSION_1_3,
        [](const char* name, void* user_data) -> PFN_vkVoidFunction {
            return vkGetInstanceProcAddr(static_cast<VkInstance>(user_data), name);
        },
        reinterpret_cast<void*>(handles.instance));
    ImGui_ImplVulkan_InitInfo initInfo{};
    initInfo.Instance = handles.instance;
    initInfo.PhysicalDevice = handles.physical;
    initInfo.Device = handles.device;
    initInfo.QueueFamily = handles.queueFamily;
    initInfo.Queue = handles.queue;
    initInfo.DescriptorPoolSize = 1000;
    initInfo.ImageCount = 16;
    initInfo.MinImageCount = 2;
    initInfo.UseDynamicRendering = true;
    if (!ImGui_ImplVulkan_Init(&initInfo)) {
        m_error = "ImGui_ImplVulkan_Init failed";
        ImGui::DestroyContext(m_ctx);
        m_ctx = nullptr;
        return false;
    }
    // ImGui 1.92 uploads font atlas textures automatically through the
    // backend's texture update path (ImGui_ImplVulkan_UpdateTexture); there
    // is no explicit font-texture step anymore.

    // Interactive input: route the GLFW window's mouse/keyboard to ImGui.
    auto* glfwWindow = m_window != nullptr
                           ? static_cast<GLFWwindow*>(m_window->GetPlatformSurfaceHandle())
                           : nullptr;
    if (glfwWindow == nullptr || !ImGui_ImplGlfw_InitForVulkan(glfwWindow, true)) {
        m_error = "ImGui_ImplGlfw_InitForVulkan failed";
        ImGui_ImplVulkan_Shutdown();
        ImGui::DestroyContext(m_ctx);
        m_ctx = nullptr;
        return false;
    }
    m_glfwInit = true;
    return true;
}

void EditorHost::DrawPanels() {
    const EditorStats& stats = m_model->Stats();

    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            (void)ImGui::MenuItem("(banal editor, headless)");
            if (ImGui::MenuItem("Exit")) {
                /* no-op on the headless platform */
            }
            ImGui::EndMenu();
        }
        ImGui::EndMenuBar();
    }

    if (!ImGui::Begin("banal Editor", nullptr, ImGuiWindowFlags_NoResize)) {
        ImGui::End();
        return;
    }

    ImGui::Text("frame %.2f ms  |  frame %zu  |  selected %zu",
                stats.frameTimeMs, stats.frameCount, stats.selectedCount);
    ImGui::Separator();

    // Scene hierarchy (entity list from ECS).
    const std::vector<HierarchyRow>& hierarchy = m_model->Hierarchy();
    ImGui::Text("Hierarchy (%zu)", hierarchy.size());
    for (const HierarchyRow& row : hierarchy) {
        for (int i = 0; i < row.depth; ++i) ImGui::SameLine(8.0f * static_cast<float>(i + 1));
        const std::string label = (row.depth > 0 ? "  - " : "") + row.name;
        if (ImGui::Selectable(label.c_str(), m_model->IsSelected(row.entity))) {
            m_model->Select(row.entity);
            m_model->Focus(row.entity);
        }
    }
    ImGui::Separator();

    // Inspector (Transform fields via the reflection/command surface).
    const std::vector<InspectorField>& fields = m_model->Inspector();
    ImGui::Text("Inspector (%zu)", fields.size());
    for (const InspectorField& field : fields) {
        ImGui::Text("  %s.%s = %s", field.component.c_str(), field.field.c_str(), field.text.c_str());
    }
    ImGui::Separator();

    // Stats.
    ImGui::Text("entities=%zu console=%zu", stats.entityCount, stats.consoleCount);

    ImGui::End();
}

bool EditorHost::RunFrame(double frameTimeMs) {
    if (!m_ready) {
        m_error = "host not ready";
        return false;
    }
    // The GLFW null platform reports no framebuffer size; keep ImGui's
    // display size at the window's logical size so NewFrame is valid.
    ImGuiIO& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) {
        io.DisplaySize = ImVec2(1280.0f, 720.0f);
    }
    m_model->Update(frameTimeMs, m_frameCount);
    ImGui::NewFrame();
    DrawPanels();
    ImGui::EndFrame();
    ImGui::Render();
    m_drawData = ImGui::GetDrawData();
    return m_drawData != nullptr && m_drawData->CmdListsCount > 0;
}

void EditorHost::PollEvents() {
    if (m_window != nullptr) m_window->PollEvents();
}

} // namespace banal::editor
