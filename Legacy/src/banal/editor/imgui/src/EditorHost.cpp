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

EditorHost::EditorHost(Ref<EditorModel> model, bool windowing, banal::rhi::IDevice& device,
                       bool visibleWindow)
    : m_model(std::move(model)), m_windowing(windowing), m_visibleWindow(visibleWindow),
      m_device(device) {
    if (m_windowing) {
        // Null platform is the display-less CI path; visibleWindow=true asks
        // for a real window, which only exists when a display is present.
        banal::rhi::InitGlfw(!m_visibleWindow);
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
    DestroyRenderTarget();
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
    // The editor keeps no window-layout persistence yet; without this ImGui
    // writes imgui.ini into the current directory on shutdown — in-tree test
    // and CI runs littered the repo with it.
    ImGui::GetIO().IniFilename = nullptr;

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
    initInfo.ApiVersion = VK_API_VERSION_1_3;
    initInfo.Instance = handles.instance;
    initInfo.PhysicalDevice = handles.physical;
    initInfo.Device = handles.device;
    initInfo.QueueFamily = handles.queueFamily;
    initInfo.Queue = handles.queue;
    initInfo.DescriptorPoolSize = 1000;
    initInfo.ImageCount = 16;
    initInfo.MinImageCount = 2;
    initInfo.UseDynamicRendering = true;
    // The draw pipeline must match the render target it is recorded into:
    // one RGBA8 colour attachment (the present surface and the readback
    // target share this format). Leaving this zeroed produced a pipeline
    // with no colour attachments — lavapipe faulted on such draws.
    static const VkFormat s_colorFormats[] = {VK_FORMAT_R8G8B8A8_UNORM};
    initInfo.PipelineInfoMain.PipelineRenderingCreateInfo.sType =
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
    initInfo.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1u;
    initInfo.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = s_colorFormats;
    initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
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
    // Drive the GLFW + Vulkan backend hooks (font texture upload, deferred
    // resource destruction) the official samples call each frame.
    ImGui_ImplGlfw_NewFrame();
    ImGui_ImplVulkan_NewFrame();
    m_model->Update(frameTimeMs, m_frameCount);
    ImGui::NewFrame();
    DrawPanels();
    ImGui::EndFrame();
    ImGui::Render();
    m_drawData = ImGui::GetDrawData();
    return m_drawData != nullptr && m_drawData->CmdListsCount > 0;
}

bool EditorHost::EnsureRenderTarget() {
    if (m_rtImage != VK_NULL_HANDLE) return true;
    const banal::rhi::VulkanHandles h = banal::rhi::GetVulkanHandles(m_device);
    if (h.device == VK_NULL_HANDLE || h.commandPool == VK_NULL_HANDLE) {
        m_error = "renderer device exposes no Vulkan handles";
        return false;
    }

    // Match the host's window/logical size so draw coordinates map 1:1.
    m_rtExtent = VkExtent2D{1280u, 720u};
    auto* glfwWindow = m_window != nullptr
                           ? static_cast<GLFWwindow*>(m_window->GetPlatformSurfaceHandle())
                           : nullptr;
    if (glfwWindow != nullptr) {
        int w = 0, hgt = 0;
        glfwGetWindowSize(glfwWindow, &w, &hgt);
        if (w > 0 && hgt > 0) m_rtExtent = VkExtent2D{static_cast<u32>(w), static_cast<u32>(hgt)};
    }

    const VkImageCreateInfo imageInfo{
        VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        nullptr,
        0,
        VK_IMAGE_TYPE_2D,
        VK_FORMAT_R8G8B8A8_UNORM,
        {m_rtExtent.width, m_rtExtent.height, 1},
        1,
        1,
        VK_SAMPLE_COUNT_1_BIT,
        VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        VK_SHARING_MODE_EXCLUSIVE,
        0,
        nullptr,
        VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vkCreateImage(h.device, &imageInfo, nullptr, &m_rtImage) != VK_SUCCESS) {
        m_error = "vkCreateImage(render target) failed";
        return false;
    }

    VkMemoryRequirements memReq{};
    vkGetImageMemoryRequirements(h.device, m_rtImage, &memReq);
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(h.physical, &memProps);
    u32 memoryType = 0;
    bool found = false;
    for (u32 i = 0; i < memProps.memoryTypeCount; ++i) {
        const VkMemoryPropertyFlags flags = memProps.memoryTypes[i].propertyFlags;
        if ((memReq.memoryTypeBits & (1u << i)) != 0 &&
            (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0 &&
            (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) {
            memoryType = i;
            found = true;
            break;
        }
    }
    if (!found) {
        for (u32 i = 0; i < memProps.memoryTypeCount; ++i) {
            if ((memReq.memoryTypeBits & (1u << i)) != 0 &&
                (memProps.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) {
                memoryType = i;
                found = true;
                break;
            }
        }
    }
    if (!found) {
        m_error = "no host-visible memory type for the render target";
        return false;
    }
    const VkMemoryAllocateInfo allocInfo{
        VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, memReq.size, memoryType};
    if (vkAllocateMemory(h.device, &allocInfo, nullptr, &m_rtMemory) != VK_SUCCESS) {
        m_error = "vkAllocateMemory(render target) failed";
        return false;
    }
    if (vkBindImageMemory(h.device, m_rtImage, m_rtMemory, 0) != VK_SUCCESS) {
        m_error = "vkBindImageMemory(render target) failed";
        return false;
    }

    const VkImageViewCreateInfo viewInfo{
        VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        nullptr,
        0,
        m_rtImage,
        VK_IMAGE_VIEW_TYPE_2D,
        VK_FORMAT_R8G8B8A8_UNORM,
        {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
         VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY},
        {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    if (vkCreateImageView(h.device, &viewInfo, nullptr, &m_rtView) != VK_SUCCESS) {
        m_error = "vkCreateImageView(render target) failed";
        return false;
    }

    const VkSamplerCreateInfo samplerInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .mipLodBias = 0.0f,
        .anisotropyEnable = VK_FALSE,
        .maxAnisotropy = 1.0f,
        .compareEnable = VK_FALSE,
        .compareOp = VK_COMPARE_OP_ALWAYS,
        .minLod = 0.0f,
        .maxLod = 1.0f,
        .borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,
        .unnormalizedCoordinates = VK_FALSE,
    };
    if (vkCreateSampler(h.device, &samplerInfo, nullptr, &m_rtSampler) != VK_SUCCESS) {
        m_error = "vkCreateSampler failed";
        return false;
    }
    return true;
}

void EditorHost::DestroyRenderTarget() {
    if (m_rtImage == VK_NULL_HANDLE) return;
    const banal::rhi::VulkanHandles h = banal::rhi::GetVulkanHandles(m_device);
    if (h.device == VK_NULL_HANDLE) return;
    vkDeviceWaitIdle(h.device);
    if (m_rtSampler != VK_NULL_HANDLE) vkDestroySampler(h.device, m_rtSampler, nullptr);
    if (m_rtView != VK_NULL_HANDLE) vkDestroyImageView(h.device, m_rtView, nullptr);
    if (m_rtMemory != VK_NULL_HANDLE) vkFreeMemory(h.device, m_rtMemory, nullptr);
    if (m_rtImage != VK_NULL_HANDLE) vkDestroyImage(h.device, m_rtImage, nullptr);
    m_rtSampler = VK_NULL_HANDLE;
    m_rtView = VK_NULL_HANDLE;
    m_rtMemory = VK_NULL_HANDLE;
    m_rtImage = VK_NULL_HANDLE;
}

bool EditorHost::RenderFrameToPixels(std::vector<std::uint8_t>* outRgba,
                                     double* outMeanBrightness,
                                     std::uint32_t* outPeakBrightness) {
    if (!m_ready || m_drawData == nullptr || m_drawData->CmdListsCount == 0) {
        m_error = "no draw data: call RunFrame() first";
        return false;
    }
    if (!EnsureRenderTarget()) return false;

    const banal::rhi::VulkanHandles h = banal::rhi::GetVulkanHandles(m_device);
    const VkDevice device = h.device;
    const u64 pixelBytes = static_cast<u64>(m_rtExtent.width) * m_rtExtent.height * 4u;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    const VkCommandBufferAllocateInfo cmdAlloc{
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, h.commandPool,
        VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    if (vkAllocateCommandBuffers(device, &cmdAlloc, &cmd) != VK_SUCCESS) {
        m_error = "vkAllocateCommandBuffers failed";
        return false;
    }
    const VkCommandBufferBeginInfo beginInfo{
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
        VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    vkBeginCommandBuffer(cmd, &beginInfo);

    const auto barrier = [&](VkImageLayout oldLayout, VkImageLayout newLayout,
                             VkPipelineStageFlags srcStages, VkPipelineStageFlags dstStages,
                             VkAccessFlags srcAccess, VkAccessFlags dstAccess) {
        const VkImageMemoryBarrier b{
            VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, srcAccess, dstAccess,
            oldLayout, newLayout, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
            m_rtImage, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vkCmdPipelineBarrier(cmd, srcStages, dstStages, 0, 0, nullptr, 0, nullptr, 1, &b);
    };

    // undefined -> color attachment for the dynamic-render pass ImGui draws into.
    barrier(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);

    const VkRenderingAttachmentInfo colorAttachment{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .pNext = nullptr,
        .imageView = m_rtView,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = VkClearValue{{0.0f, 0.0f, 0.0f, 1.0f}},
    };
    const VkRenderingInfo renderingInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .pNext = nullptr,
        .flags = 0,
        .renderArea = VkRect2D{{0, 0}, m_rtExtent},
        .layerCount = 1,
        .viewMask = 0,
        .colorAttachmentCount = 1u,
        .pColorAttachments = &colorAttachment,
        .pDepthAttachment = nullptr,
        .pStencilAttachment = nullptr,
    };
    vkCmdBeginRendering(cmd, &renderingInfo);
    ImGui_ImplVulkan_RenderDrawData(m_drawData, cmd);
    vkCmdEndRendering(cmd);

    // color attachment -> transfer source for the readback copy.
    barrier(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);

    VkBuffer readback = VK_NULL_HANDLE;
    VkDeviceMemory readbackMemory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    bool ok = true;
    const VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0,
                                        pixelBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                        VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};
    if (ok && vkCreateBuffer(device, &bufferInfo, nullptr, &readback) != VK_SUCCESS) ok = false;
    if (ok) {
        VkMemoryRequirements memReq{};
        vkGetBufferMemoryRequirements(device, readback, &memReq);
        VkPhysicalDeviceMemoryProperties memProps{};
        vkGetPhysicalDeviceMemoryProperties(h.physical, &memProps);
        u32 memoryType = 0;
        bool found = false;
        for (u32 i = 0; i < memProps.memoryTypeCount; ++i) {
            if ((memReq.memoryTypeBits & (1u << i)) != 0 &&
                (memProps.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) {
                memoryType = i;
                found = true;
                break;
            }
        }
        if (!found) ok = false;
        if (ok) {
            const VkMemoryAllocateInfo allocInfo{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr,
                                                 memReq.size, memoryType};
            if (vkAllocateMemory(device, &allocInfo, nullptr, &readbackMemory) != VK_SUCCESS)
                ok = false;
            else if (vkBindBufferMemory(device, readback, readbackMemory, 0) != VK_SUCCESS)
                ok = false;
        }
    }
    if (ok) {
        const VkBufferMemoryBarrier bufferBarrier{
            VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, readback, 0, VK_WHOLE_SIZE};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 1, &bufferBarrier, 0, nullptr);
        const VkBufferImageCopy region{
            0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {m_rtExtent.width, m_rtExtent.height, 1}};
        vkCmdCopyImageToBuffer(cmd, m_rtImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback, 1,
                               &region);
    }
    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) ok = false;

    if (ok) {
        const VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr,
                                      1, &cmd, 0, nullptr};
        if (vkQueueSubmit(h.queue, 1, &submitInfo, VK_NULL_HANDLE) != VK_SUCCESS) ok = false;
        else if (vkQueueWaitIdle(h.queue) != VK_SUCCESS) ok = false;
    }
    if (ok) {
        if (vkMapMemory(device, readbackMemory, 0, pixelBytes, 0, &mapped) != VK_SUCCESS)
            ok = false;
    }
    if (ok) {
        outRgba->assign(static_cast<std::uint8_t*>(mapped),
                        static_cast<std::uint8_t*>(mapped) + pixelBytes);
        vkUnmapMemory(device, readbackMemory);
        mapped = nullptr;  // already unmapped; the cleanup below must not unmap twice
        std::uint64_t sum = 0;
        std::uint32_t peak = 0;
        for (u64 i = 0; i < pixelBytes; i += 4) {
            for (int c = 0; c < 3; ++c) {
                const std::uint32_t v = (*outRgba)[i + c];
                sum += v;
                if (v > peak) peak = v;
            }
        }
        *outMeanBrightness = static_cast<double>(sum) / (static_cast<double>(pixelBytes / 4u) * 3.0);
        *outPeakBrightness = peak;
    } else {
        m_error = "render-to-pixels submission/copy failed";
    }

    if (mapped != nullptr && readbackMemory != VK_NULL_HANDLE) vkUnmapMemory(device, readbackMemory);
    if (readback != VK_NULL_HANDLE) vkDestroyBuffer(device, readback, nullptr);
    if (readbackMemory != VK_NULL_HANDLE) vkFreeMemory(device, readbackMemory, nullptr);
    vkFreeCommandBuffers(device, h.commandPool, 1, &cmd);
    return ok;
}

void EditorHost::PollEvents() {
    if (m_window != nullptr) m_window->PollEvents();
}

} // namespace banal::editor
