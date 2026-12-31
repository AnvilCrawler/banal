// banal/rhi/RendererVulkan.cpp — real Vulkan backend for the renderer abstraction.
// Spec 06. This first production increment implements an offscreen Vulkan device,
// images, resource views, and clear/readback execution through the public IDevice
// interface. It targets headless Lavapipe validation before shader/draw support.
#include <banal/renderer/RendererDevice.hpp>

#ifdef BS_RENDERER_HAS_VULKAN
#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace banal::rhi {
namespace {

VkFormat ToVkFormat(Format format) {
    switch (format) {
        case Format::RGBA8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
        case Format::BGRA8_UNORM: return VK_FORMAT_B8G8R8A8_UNORM;
        case Format::RG8_UNORM:   return VK_FORMAT_R8G8_UNORM;
        case Format::R32_FLOAT:   return VK_FORMAT_R32_SFLOAT;
        case Format::R8_UNORM:    return VK_FORMAT_R8_UNORM;
        case Format::Unknown:     break;
    }
    return VK_FORMAT_UNDEFINED;
}

class VulkanDevice;

class VulkanResource final : public IResource {
public:
    VulkanResource(VulkanDevice* device, ResourceDesc desc, ResourceId id);
    ~VulkanResource() override;

    void Initialize();

    ResourceId GetId() const override { return m_id; }
    const ResourceDesc& GetDesc() const override { return m_desc; }

    void* Map() override { return m_cpuPtr; }
    void Unmap() override {}

    const void* GetData() const override { return m_cpuPtr; }
    void* GetData() override { return m_cpuPtr; }
    u64 GetDataSize() const override { return m_dataSize; }

    VkImage GetImage() const { return m_image; }
    VkBuffer GetBuffer() const { return m_buffer; }
    VkBuffer GetReadbackBuffer() const { return m_readbackBuffer; }
    u32 GetArrayLayers() const { return m_desc.arraySize > 0 ? m_desc.arraySize : 1u; }
    VkImageLayout GetLayout() const { return m_layout; }
    void SetLayout(VkImageLayout layout) { m_layout = layout; }

    void TransitionTo(VkCommandBuffer commandBuffer, VkImageLayout target,
                      VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
                      VkPipelineStageFlags dstStage, VkAccessFlags dstAccess) const;

private:
    VulkanDevice* m_device;
    ResourceDesc m_desc;
    ResourceId m_id;
    VkImage m_image = VK_NULL_HANDLE;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VkDeviceMemory m_memory = VK_NULL_HANDLE;
    VkBuffer m_readbackBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_readbackMemory = VK_NULL_HANDLE;
    void* m_cpuPtr = nullptr;
    u64 m_dataSize = 0;
    VkImageLayout m_layout = VK_IMAGE_LAYOUT_UNDEFINED;
};

class VulkanResourceView final : public IResourceView {
public:
    VulkanResourceView(ResourceViewDesc desc, VulkanResource* resource, VkImageView view);
    ~VulkanResourceView() override;

    ResourceViewType GetType() const override { return m_desc.type; }
    ResourceId GetResourceId() const override { return m_desc.resource; }
    IResource* GetResource() const override { return m_resource; }
    VkImageView GetView() const { return m_view; }

private:
    ResourceViewDesc m_desc;
    VulkanResource* m_resource;
    VkImageView m_view;
};

class VulkanCommandBuffer final : public ICommandBuffer {
public:
    explicit VulkanCommandBuffer(VulkanDevice* device);
    ~VulkanCommandBuffer() override;

    void Begin() override;
    void End() override;
    void Transition(IResource* resource, ResourceState, ResourceState target) override;
    void ClearRenderTarget(IResourceView* view, const Color& color) override;
    void ClearDepthStencil(IResourceView* view, f32 depth, u32 stencil) override;
    void SetViewport(f32, f32, f32, f32, f32, f32) override { ++m_viewports; }
    void SetScissor(i32, i32, u32, u32) override { ++m_scissors; }
    void Draw(u32 vertexCount, u32 instanceCount) override {
        m_draws += instanceCount;
        ++m_drawCount;
        (void)vertexCount;
    }
    void DrawIndexed(u32 indexCount, u32 instanceCount) override {
        m_draws += instanceCount;
        ++m_drawCount;
        (void)indexCount;
    }
    void Dispatch(u32 groupX, u32 groupY, u32 groupZ) override {
        m_dispatches += static_cast<u64>(groupX) * groupY * groupZ;
        ++m_dispatchCount;
    }

private:
    void EnsureRecording();

    VulkanDevice* m_device;
    VkCommandBuffer m_cmd = VK_NULL_HANDLE;
    bool m_bad = false;
    u64 m_draws = 0;
    u64 m_drawCount = 0;
    u64 m_dispatches = 0;
    u64 m_dispatchCount = 0;
    u64 m_transitions = 0;
    u64 m_viewports = 0;
    u64 m_scissors = 0;
};

class VulkanDevice final : public IDevice {
public:
    VulkanDevice();
    ~VulkanDevice() override;

    const char* GetName() const override { return "Vulkan (offscreen)"; }

    std::shared_ptr<IResource> CreateResource(const ResourceDesc& desc) override;
    std::shared_ptr<IResourceView> CreateView(const ResourceViewDesc& desc) override;
    std::shared_ptr<ICommandBuffer> CreateCommandBuffer() override;

    VkDevice GetVkDevice() const { return m_device; }
    VkQueue GetQueue() const { return m_queue; }
    VkCommandPool GetCommandPool() const { return m_commandPool; }
    const VkPhysicalDeviceMemoryProperties& GetMemoryProperties() const { return m_memoryProperties; }
    ResourceId NextId() { return ++m_nextId; }

private:
    VkInstance m_instance = VK_NULL_HANDLE;
    VkPhysicalDevice m_physical = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    u32 m_queueFamily = 0;
    ResourceId m_nextId = 0;
    VkPhysicalDeviceMemoryProperties m_memoryProperties{};
    std::unordered_map<ResourceId, std::shared_ptr<VulkanResource>> m_resources;
    std::unordered_map<ResourceId, std::shared_ptr<VulkanResourceView>> m_views;
};

void ThrowVk(const char* where, VkResult result) {
    throw std::runtime_error(std::string(where) + " failed: " + std::to_string(static_cast<int>(result)));
}

template <typename T>
void CheckVk(const char* where, T result) {
    if (result != VK_SUCCESS) ThrowVk(where, result);
}

u32 FindMemoryType(const VulkanDevice* device, u32 typeBits,
                   VkMemoryPropertyFlags required,
                   VkMemoryPropertyFlags preferred = 0) {
    const VkPhysicalDeviceMemoryProperties& props = device->GetMemoryProperties();
    const VkMemoryPropertyFlags first = required | preferred;
    for (u32 i = 0; i < props.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) != 0 && (props.memoryTypes[i].propertyFlags & first) == first) return i;
    }
    for (u32 i = 0; i < props.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) != 0 && (props.memoryTypes[i].propertyFlags & required) == required) return i;
    }
    for (u32 i = 0; i < props.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) != 0) return i;
    }
    throw std::runtime_error("no compatible Vulkan memory type");
}

void AllocateMemory(const VulkanDevice* device, const VkMemoryRequirements& requirements,
                    VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred,
                    VkDeviceMemory& memory) {
    VkMemoryAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocate.allocationSize = requirements.size;
    allocate.memoryTypeIndex = FindMemoryType(device, requirements.memoryTypeBits, required, preferred);
    CheckVk("vkAllocateMemory", vkAllocateMemory(device->GetVkDevice(), &allocate, nullptr, &memory));
}

VkImageAspectFlags AspectFor(const ResourceDesc& desc) {
    return desc.format == Format::R32_FLOAT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

VulkanResource::VulkanResource(VulkanDevice* device, ResourceDesc desc, ResourceId id)
    : m_device(device), m_desc(std::move(desc)), m_id(id) {}

VulkanResource::~VulkanResource() {
    if (m_device == nullptr || m_device->GetVkDevice() == VK_NULL_HANDLE) return;
    if (m_readbackBuffer != VK_NULL_HANDLE) vkDestroyBuffer(m_device->GetVkDevice(), m_readbackBuffer, nullptr);
    if (m_readbackMemory != VK_NULL_HANDLE) vkFreeMemory(m_device->GetVkDevice(), m_readbackMemory, nullptr);
    if (m_image != VK_NULL_HANDLE) vkDestroyImage(m_device->GetVkDevice(), m_image, nullptr);
    if (m_buffer != VK_NULL_HANDLE) vkDestroyBuffer(m_device->GetVkDevice(), m_buffer, nullptr);
    if (m_memory != VK_NULL_HANDLE) vkFreeMemory(m_device->GetVkDevice(), m_memory, nullptr);
}

void VulkanResource::Initialize() {
    if (m_desc.type == ResourceType::Buffer) {
        m_dataSize = m_desc.bufferSize;
        VkBufferCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = m_dataSize;
        info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
        CheckVk("vkCreateBuffer", vkCreateBuffer(m_device->GetVkDevice(), &info, nullptr, &m_buffer));

        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(m_device->GetVkDevice(), m_buffer, &req);
        AllocateMemory(m_device, req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_memory);
        CheckVk("vkBindBufferMemory", vkBindBufferMemory(m_device->GetVkDevice(), m_buffer, m_memory, 0));
        CheckVk("vkMapMemory", vkMapMemory(m_device->GetVkDevice(), m_memory, 0, m_dataSize, 0, &m_cpuPtr));
        return;
    }

    const u32 width = m_desc.width > 0 ? m_desc.width : 1u;
    const u32 height = m_desc.height > 0 ? m_desc.height : 1u;
    const u32 arraySize = m_desc.arraySize > 0 ? m_desc.arraySize : 1u;
    const u32 mipCount = m_desc.mipCount > 0 ? m_desc.mipCount : 1u;
    const u32 bytesPerPixel = FormatBytesPerPixel(m_desc.format);
    const u32 bpp = bytesPerPixel > 0 ? bytesPerPixel : 4u;
    m_dataSize = static_cast<u64>(width) * height * bpp;

    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = arraySize > 1 ? VK_IMAGE_TYPE_2D_ARRAY : VK_IMAGE_TYPE_2D;
    info.format = ToVkFormat(m_desc.format);
    if (info.format == VK_FORMAT_UNDEFINED) info.format = VK_FORMAT_R8G8B8A8_UNORM;
    info.extent = {width, height, m_desc.depth > 0 ? m_desc.depth : 1u};
    info.mipLevels = mipCount;
    info.arrayLayers = arraySize;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (m_desc.format == Format::R32_FLOAT) {
        info.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    } else {
        info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    CheckVk("vkCreateImage", vkCreateImage(m_device->GetVkDevice(), &info, nullptr, &m_image));

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(m_device->GetVkDevice(), m_image, &req);
    AllocateMemory(m_device, req, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_memory);
    CheckVk("vkBindImageMemory", vkBindImageMemory(m_device->GetVkDevice(), m_image, m_memory, 0));

    if (m_desc.cpuAccessible) {
        VkBufferCreateInfo staging{};
        staging.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        staging.size = m_dataSize;
        staging.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        CheckVk("vkCreateBuffer", vkCreateBuffer(m_device->GetVkDevice(), &staging, nullptr, &m_readbackBuffer));

        VkMemoryRequirements stagingReq{};
        vkGetBufferMemoryRequirements(m_device->GetVkDevice(), m_readbackBuffer, &stagingReq);
        AllocateMemory(m_device, stagingReq, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, m_readbackMemory);
        CheckVk("vkBindBufferMemory",
                vkBindBufferMemory(m_device->GetVkDevice(), m_readbackBuffer, m_readbackMemory, 0));
        CheckVk("vkMapMemory",
                vkMapMemory(m_device->GetVkDevice(), m_readbackMemory, 0, m_dataSize, 0, &m_cpuPtr));
        if (m_cpuPtr != nullptr) std::memset(m_cpuPtr, 0, m_dataSize);
    }
}

void VulkanResource::TransitionTo(VkCommandBuffer commandBuffer, VkImageLayout target,
                                  VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
                                  VkPipelineStageFlags dstStage, VkAccessFlags dstAccess) const {
    if (m_image == VK_NULL_HANDLE || m_layout == target) return;
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = m_layout;
    barrier.newLayout = target;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = m_image;
    barrier.subresourceRange = {AspectFor(m_desc), 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;
    const VkPipelineStageFlags source =
        m_layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : srcStage;
    vkCmdPipelineBarrier(commandBuffer, source, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

VulkanResourceView::VulkanResourceView(ResourceViewDesc desc, VulkanResource* resource, VkImageView view)
    : m_desc(std::move(desc)), m_resource(resource), m_view(view) {}

VulkanResourceView::~VulkanResourceView() = default;

VulkanCommandBuffer::VulkanCommandBuffer(VulkanDevice* device) : m_device(device) {}

VulkanCommandBuffer::~VulkanCommandBuffer() {
    if (m_cmd != VK_NULL_HANDLE && m_device != nullptr && m_device->GetVkDevice() != VK_NULL_HANDLE) {
        vkFreeCommandBuffers(m_device->GetVkDevice(), m_device->GetCommandPool(), 1, &m_cmd);
    }
}

void VulkanCommandBuffer::EnsureRecording() {
    if (m_cmd != VK_NULL_HANDLE || m_bad) return;
    VkCommandBufferAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate.commandPool = m_device->GetCommandPool();
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(m_device->GetVkDevice(), &allocate, &m_cmd) != VK_SUCCESS) {
        m_cmd = VK_NULL_HANDLE;
        m_bad = true;
        return;
    }
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(m_cmd, &begin) != VK_SUCCESS) {
        vkFreeCommandBuffers(m_device->GetVkDevice(), m_device->GetCommandPool(), 1, &m_cmd);
        m_cmd = VK_NULL_HANDLE;
        m_bad = true;
    }
}

void VulkanCommandBuffer::Begin() {
    EnsureRecording();
}

void VulkanCommandBuffer::End() {
    if (m_cmd == VK_NULL_HANDLE || m_bad) return;
    if (vkEndCommandBuffer(m_cmd) != VK_SUCCESS) {
        m_bad = true;
        vkFreeCommandBuffers(m_device->GetVkDevice(), m_device->GetCommandPool(), 1, &m_cmd);
        m_cmd = VK_NULL_HANDLE;
        return;
    }

    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &m_cmd;
    if (vkQueueSubmit(m_device->GetQueue(), 1, &submit, VK_NULL_HANDLE) != VK_SUCCESS) m_bad = true;
    if (vkQueueWaitIdle(m_device->GetQueue()) != VK_SUCCESS) m_bad = true;

    vkFreeCommandBuffers(m_device->GetVkDevice(), m_device->GetCommandPool(), 1, &m_cmd);
    m_cmd = VK_NULL_HANDLE;
}

void VulkanCommandBuffer::Transition(IResource* resource, ResourceState, ResourceState target) {
    ++m_transitions;
    if (m_bad || resource == nullptr) return;
    auto* vkResource = dynamic_cast<VulkanResource*>(resource);
    if (vkResource == nullptr || vkResource->GetImage() == VK_NULL_HANDLE) return;
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;

    VkImageLayout layout = VK_IMAGE_LAYOUT_GENERAL;
    VkPipelineStageFlags dstStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkAccessFlags dstAccess = 0;
    if (target == ResourceState::RenderTarget) {
        layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        dstStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dstAccess = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    } else if (target == ResourceState::DepthWrite) {
        layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        dstStage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dstAccess = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    } else if (target == ResourceState::ShaderRead) {
        layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dstAccess = VK_ACCESS_SHADER_READ_BIT;
    }
    vkResource->TransitionTo(m_cmd, layout, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, dstStage, dstAccess);
    vkResource->SetLayout(layout);
}

void VulkanCommandBuffer::ClearRenderTarget(IResourceView* view, const Color& color) {
    if (m_bad || view == nullptr) return;
    auto* vkView = dynamic_cast<VulkanResourceView*>(view);
    if (vkView == nullptr) return;
    auto* resource = dynamic_cast<VulkanResource*>(vkView->GetResource());
    if (resource == nullptr || resource->GetImage() == VK_NULL_HANDLE) return;

    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;

    const ResourceDesc& desc = resource->GetDesc();
    const VkImageAspectFlags aspect = AspectFor(desc);
    const VkImageSubresourceRange range{aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    const VkImageSubresourceLayers layers{aspect, 0, 0, resource->GetArrayLayers()};

    resource->TransitionTo(m_cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0,
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    const VkImageLayout colorLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    resource->SetLayout(colorLayout);

    if (aspect == VK_IMAGE_ASPECT_COLOR_BIT) {
        const VkClearColorValue value{{color.r, color.g, color.b, color.a}};
        vkCmdClearColorImage(m_cmd, resource->GetImage(), colorLayout, &value, 1, &range);
    } else {
        const VkClearDepthStencilValue value{color.r, 0u};
        vkCmdClearDepthStencilImage(m_cmd, resource->GetImage(), colorLayout, &value, 1, &range);
    }

    resource->TransitionTo(m_cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    resource->SetLayout(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

    if (resource->GetReadbackBuffer() != VK_NULL_HANDLE) {
        const u32 width = desc.width > 0 ? desc.width : 1u;
        const u32 height = desc.height > 0 ? desc.height : 1u;
        VkBufferImageCopy region{};
        region.imageSubresource = layers;
        region.imageExtent = {width, height, desc.depth > 0 ? desc.depth : 1u};
        vkCmdCopyImageToBuffer(m_cmd, resource->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               resource->GetReadbackBuffer(), 1, &region);
    }
}

void VulkanCommandBuffer::ClearDepthStencil(IResourceView* view, f32 depth, u32 stencil) {
    if (m_bad || view == nullptr) return;
    auto* vkView = dynamic_cast<VulkanResourceView*>(view);
    if (vkView == nullptr) return;
    auto* resource = dynamic_cast<VulkanResource*>(vkView->GetResource());
    if (resource == nullptr || resource->GetImage() == VK_NULL_HANDLE) return;

    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;

    const VkImageSubresourceRange range{AspectFor(resource->GetDesc()), 0, VK_REMAINING_MIP_LEVELS, 0,
                                        VK_REMAINING_ARRAY_LAYERS};
    resource->TransitionTo(m_cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0,
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    resource->SetLayout(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const VkClearDepthStencilValue value{depth, stencil};
    vkCmdClearDepthStencilImage(m_cmd, resource->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &range);
}

VulkanDevice::VulkanDevice() {
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "banal";
    app.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    app.pEngineName = "banal";
    app.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    app.apiVersion = VK_API_VERSION_1_1;

    VkInstanceCreateInfo instanceInfo{};
    instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instanceInfo.pApplicationInfo = &app;
    CheckVk("vkCreateInstance", vkCreateInstance(&instanceInfo, nullptr, &m_instance));

    u32 count = 0;
    CheckVk("vkEnumeratePhysicalDevices", vkEnumeratePhysicalDevices(m_instance, &count, nullptr));
    if (count == 0) throw std::runtime_error("Vulkan backend has no physical devices");
    std::vector<VkPhysicalDevice> candidates(count);
    CheckVk("vkEnumeratePhysicalDevices", vkEnumeratePhysicalDevices(m_instance, &count, candidates.data()));

    for (const VkPhysicalDevice candidate : candidates) {
        u32 familyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(familyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, families.data());
        for (u32 i = 0; i < familyCount; ++i) {
            if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
                m_physical = candidate;
                m_queueFamily = i;
                break;
            }
        }
        if (m_physical != VK_NULL_HANDLE) break;
    }
    if (m_physical == VK_NULL_HANDLE) throw std::runtime_error("Vulkan backend found no graphics queue");

    vkGetPhysicalDeviceMemoryProperties(m_physical, &m_memoryProperties);

    const float queuePriority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo{};
    queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueInfo.queueFamilyIndex = m_queueFamily;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &queuePriority;

    VkDeviceCreateInfo deviceInfo{};
    deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceInfo.queueCreateInfoCount = 1;
    deviceInfo.pQueueCreateInfos = &queueInfo;
    CheckVk("vkCreateDevice", vkCreateDevice(m_physical, &deviceInfo, nullptr, &m_device));
    vkGetDeviceQueue(m_device, m_queueFamily, 0, &m_queue);

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = m_queueFamily;
    CheckVk("vkCreateCommandPool", vkCreateCommandPool(m_device, &poolInfo, nullptr, &m_commandPool));
}

VulkanDevice::~VulkanDevice() {
    if (m_device != VK_NULL_HANDLE) vkDeviceWaitIdle(m_device);
    m_views.clear();
    m_resources.clear();
    if (m_device != VK_NULL_HANDLE && m_commandPool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(m_device, m_commandPool, nullptr);
    }
    if (m_device != VK_NULL_HANDLE) vkDestroyDevice(m_device, nullptr);
    if (m_instance != VK_NULL_HANDLE) vkDestroyInstance(m_instance, nullptr);
}

std::shared_ptr<IResource> VulkanDevice::CreateResource(const ResourceDesc& desc) {
    auto resource = std::make_shared<VulkanResource>(this, desc, NextId());
    resource->Initialize();
    m_resources[resource->GetId()] = resource;
    return resource;
}

std::shared_ptr<IResourceView> VulkanDevice::CreateView(const ResourceViewDesc& desc) {
    auto found = m_resources.find(desc.resource);
    if (found == m_resources.end() || found->second->GetImage() == VK_NULL_HANDLE) return nullptr;
    VulkanResource* resource = found->second.get();

    VkImageView view = VK_NULL_HANDLE;
    VkImageViewCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    info.image = resource->GetImage();
    info.viewType = resource->GetArrayLayers() > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    info.format = ToVkFormat(resource->GetDesc().format);
    if (info.format == VK_FORMAT_UNDEFINED) info.format = VK_FORMAT_R8G8B8A8_UNORM;
    const u32 mipCount = resource->GetDesc().mipCount > 0 ? resource->GetDesc().mipCount : 1u;
    const u32 arrayCount = resource->GetArrayLayers();
    const u32 mipLast = desc.mipLast > 0 ? desc.mipLast : mipCount;
    const u32 arrayLast = desc.arrayLast > 0 ? desc.arrayLast : arrayCount;
    info.subresourceRange = {AspectFor(resource->GetDesc()), desc.mipFirst,
                             mipLast - desc.mipFirst, desc.arrayFirst, arrayLast - desc.arrayFirst};
    if (vkCreateImageView(m_device, &info, nullptr, &view) != VK_SUCCESS) return nullptr;

    auto result = std::make_shared<VulkanResourceView>(desc, resource, view);
    m_views[NextId()] = result;
    return result;
}

std::shared_ptr<ICommandBuffer> VulkanDevice::CreateCommandBuffer() {
    return std::make_shared<VulkanCommandBuffer>(this);
}

} // namespace

std::shared_ptr<IDevice> CreateVulkanDevice() {
    try {
        return std::make_shared<VulkanDevice>();
    } catch (...) {
        return nullptr;
    }
}

} // namespace banal::rhi

#endif // BS_RENDERER_HAS_VULKAN
