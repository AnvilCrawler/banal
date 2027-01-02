// banal/rhi/RendererVulkan.cpp — real Vulkan backend for the renderer abstraction.
// Spec 06 (M4). Offscreen Vulkan device with runtime shader compilation, graphics
// pipeline creation, mesh/material submission, and real draw execution through the
// public IDevice interface. Targets headless Lavapipe (llvmpipe) validation.
//
// Layout of this file (ordering matters — helper/method bodies that touch
// VulkanDevice members live after the full class definition):
//   1. free helpers (format/topology mapping, vk result checks)
//   2. forward declarations of every anonymous class
//   3. full `class VulkanDevice` definition
//   4. FindMemoryType / AllocateMemory bodies
//   5. VulkanResource / VulkanResourceView / VulkanBuffer / VulkanPipeline /
//      VulkanCommandBuffer definitions and their method bodies
//   6. VulkanDevice method bodies
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererContent.hpp>
#include <banal/renderer/ShaderCompiler.hpp>

#ifdef BS_RENDERER_HAS_VULKAN
#include <vulkan/vulkan.h>

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <csignal>
#include <csetjmp>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace banal::rhi {
namespace {

// Push-constant block size: albedo (vec4) + params (vec4) = 32 bytes. Lighting
// pipelines widen the range to 96 bytes (material @0, per-pass extras @32).
constexpr u32 kPushConstantSize = 32;
constexpr u32 kLightingPushConstantSize = 96;

VkFormat ToVkFormat(Format format) {
    switch (format) {
        case Format::RGBA8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
        case Format::BGRA8_UNORM: return VK_FORMAT_B8G8R8A8_UNORM;
        case Format::RG8_UNORM:   return VK_FORMAT_R8G8_UNORM;
        case Format::R32_FLOAT:   return VK_FORMAT_R32_SFLOAT;
        case Format::R8_UNORM:    return VK_FORMAT_R8_UNORM;
        case Format::RGBA16F:     return VK_FORMAT_R16G16B16A16_SFLOAT;
        case Format::D32_FLOAT:   return VK_FORMAT_D32_SFLOAT;
        default: return VK_FORMAT_UNDEFINED;
    }
}

bool IsDepthFormat(Format format) { return format == Format::D32_FLOAT; }

// Depth resources (scene depth, sun shadow map) carry the depth aspect: they
// are attached as D32S depth attachments and later sampled as textures, which
// is what makes the shadow and GTAO passes real depth reads.
VkImageAspectFlags AspectFor(const ResourceDesc& desc) {
    return IsDepthFormat(desc.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

VkPrimitiveTopology ToVkTopology(PrimitiveTopology t) {
    switch (t) {
        case PrimitiveTopology::TriangleList:  return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        case PrimitiveTopology::TriangleStrip: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        case PrimitiveTopology::PointList:     return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
        case PrimitiveTopology::LineList:      return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
        case PrimitiveTopology::LineStrip:     return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
        default: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    }
}

VkIndexType ToVkIndexType(IndexFormat f) {
    switch (f) {
        case IndexFormat::U16: return VK_INDEX_TYPE_UINT16;
        case IndexFormat::U32: return VK_INDEX_TYPE_UINT32;
        default: return VK_INDEX_TYPE_UINT32;
    }
}

void ThrowVk(const char* where, VkResult result) {
    throw std::runtime_error(std::string(where) + " failed: " + std::to_string(static_cast<int>(result)));
}

template <typename T>
void CheckVk(const char* where, T result) {
    if (result != VK_SUCCESS) ThrowVk(where, result);
}

// Some headless Lavapipe (Mesa llvmpipe) builds segfault inside
// vkCreateGraphicsPipelines for every input descriptor. Guard the call so the
// backend degrades to a null pipeline instead of killing the process.
static sigjmp_buf g_vkSegvJump;
static void VkSegvHandler(int, siginfo_t*, void*) { siglongjmp(g_vkSegvJump, 1); }

template <typename Fn>
bool VkCallGuarded(Fn&& fn) {
    struct sigaction sa{};
    struct sigaction old{};
    sa.sa_sigaction = VkSegvHandler;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, &old);
    bool crashed = false;
    if (sigsetjmp(g_vkSegvJump, 0) == 0) {
        fn();
    } else {
        crashed = true;
    }
    sigaction(SIGSEGV, nullptr, &old);
    return !crashed;
}

// ---------------------------------------------------------------- forward declarations

class VulkanDevice;
class VulkanResource;
class VulkanResourceView;
class VulkanBuffer;
class VulkanPipeline;
class VulkanCommandBuffer;

// ---------------------------------------------------------------- VulkanDevice (full definition)

class VulkanDevice final : public IDevice {
public:
    VulkanDevice();
    ~VulkanDevice() override;

    const char* GetName() const override { return "Vulkan (offscreen)"; }

    // Resets the per-frame lighting descriptor pool; call only when the
    // queue is idle (VulkanCommandBuffer::End does exactly that).
    void ResetLightingPool();

    std::shared_ptr<IResource> CreateResource(const ResourceDesc& desc) override;
    std::shared_ptr<IResourceView> CreateView(const ResourceViewDesc& desc) override;
    std::shared_ptr<ICommandBuffer> CreateCommandBuffer() override;
    std::shared_ptr<IBuffer> CreateBuffer(const void* data, u64 size) override;
    std::shared_ptr<IPipeline> CreateGraphicsPipeline(const PipelineDesc& desc) override;

    // Device-cached render pass for a color format (LOAD op; the backend clears
    // explicitly with vkCmdClearColorImage before the render pass). Owned by the
    // device; command buffers borrow it and never destroy it.
    // One render pass per (colour, depth) attachment pair: colour-only for the
    // legacy M4 path, depth-only for the sun shadow pass, colour+depth for the
    // PBR main pass. Keyed by both formats and cached for the device lifetime.
    VkRenderPass GetRenderPass(VkFormat colorFormat, VkFormat depthFormat);

    // M12 lighting descriptor objects (set layout / pool / sampler), created
    // with the device and destroyed with it.
    VkDescriptorSetLayout GetLightingSetLayout() const { return m_lightingSetLayout; }
    VkSampler GetSampler() const { return m_sampler; }
    // Point sampler for depth-format views: linear filtering of D32S is not a
    // required format feature, and the depth reads use texelFetch anyway.
    VkSampler GetDepthSampler() const { return m_depthSampler; }
    VkDescriptorSet AllocLightingSet();

    VkDevice GetVkDevice() const { return m_device; }
    VkQueue GetQueue() const { return m_queue; }
    VkCommandPool GetCommandPool() const { return m_commandPool; }
    const VkPhysicalDeviceMemoryProperties& GetMemoryProperties() const { return m_memoryProperties; }
    ResourceId NextId() { return ++m_nextId; }

    // Raw Vulkan handles, exposed so external subsystems (e.g. the ImGui Vulkan
    // backend) can share this device instead of creating a second one.
    VkInstance GetInstance() const { return m_instance; }
    VkPhysicalDevice GetPhysicalDevice() const { return m_physical; }
    uint32_t GetQueueFamily() const { return m_queueFamily; }
    VkSurfaceKHR GetSurface() const { return m_surface; }

#ifdef BS_RENDERER_WINDOWING
    // Headless swapchain smoke: swapchain on the headless surface, one clear
    // frame rendered + presented, pixels read back as RGBA. Implemented at the
    // bottom of this file (M13 windowing acceptance path).
    bool HeadlessSwapchainSmoke(u32 width, u32 height, std::vector<u8>* outRgba,
                                std::string* outError);
#endif

private:
    VkInstance m_instance = VK_NULL_HANDLE;
    VkPhysicalDevice m_physical = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_queue = VK_NULL_HANDLE;
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    bool m_headlessSupported = false;
    u32 m_queueFamily = 0;
    ResourceId m_nextId = 0;
    VkPhysicalDeviceMemoryProperties m_memoryProperties{};
    std::unordered_map<ResourceId, std::shared_ptr<VulkanResource>> m_resources;
    std::unordered_map<ResourceId, std::shared_ptr<VulkanResourceView>> m_views;
    std::unordered_map<u64, VkRenderPass> m_renderPasses;
    VkDescriptorSetLayout m_lightingSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_lightingPool = VK_NULL_HANDLE;
    VkSampler m_sampler = VK_NULL_HANDLE;
    VkSampler m_depthSampler = VK_NULL_HANDLE;

    bool IsHeadlessSurfaceSupported() const { return m_headlessSupported; }
};

// ---------------------------------------------------------------- ResetLightingPool method definition
void VulkanDevice::ResetLightingPool() {
    if (m_lightingPool != VK_NULL_HANDLE) vkResetDescriptorPool(m_device, m_lightingPool, 0);
}

// ---------------------------------------------------------------- memory helpers (after VulkanDevice)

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

// ---------------------------------------------------------------- VulkanResource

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
    // Default image view covering the whole resource; created in Initialize and
    // used for the framebuffer / render pass. Destroyed with the resource.
    VkImageView GetView() const { return m_view; }
    VkBuffer GetReadbackBuffer() const { return m_readbackBuffer; }
    VkDeviceMemory GetReadbackMemory() const { return m_readbackMemory; }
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
    VkImageView m_view = VK_NULL_HANDLE;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VkBuffer m_readbackBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_memory = VK_NULL_HANDLE;
    VkDeviceMemory m_readbackMemory = VK_NULL_HANDLE;
    void* m_cpuPtr = nullptr;
    u64 m_dataSize = 0;
    VkImageLayout m_layout = VK_IMAGE_LAYOUT_UNDEFINED;
};

VulkanResource::VulkanResource(VulkanDevice* device, ResourceDesc desc, ResourceId id)
    : m_device(device), m_desc(std::move(desc)), m_id(id) {}

VulkanResource::~VulkanResource() {
    if (m_device == nullptr || m_device->GetVkDevice() == VK_NULL_HANDLE) return;
    if (m_view != VK_NULL_HANDLE) vkDestroyImageView(m_device->GetVkDevice(), m_view, nullptr);
    if (m_buffer != VK_NULL_HANDLE) vkDestroyBuffer(m_device->GetVkDevice(), m_buffer, nullptr);
    if (m_readbackBuffer != VK_NULL_HANDLE) vkDestroyBuffer(m_device->GetVkDevice(), m_readbackBuffer, nullptr);
    if (m_readbackMemory != VK_NULL_HANDLE) vkFreeMemory(m_device->GetVkDevice(), m_readbackMemory, nullptr);
    if (m_image != VK_NULL_HANDLE) vkDestroyImage(m_device->GetVkDevice(), m_image, nullptr);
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
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = ToVkFormat(m_desc.format);
    if (info.format == VK_FORMAT_UNDEFINED) info.format = VK_FORMAT_R8G8B8A8_UNORM;
    info.extent = {width, height, m_desc.depth > 0 ? m_desc.depth : 1u};
    info.mipLevels = mipCount;
    info.arrayLayers = arraySize;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                 VK_IMAGE_USAGE_SAMPLED_BIT;
    if (IsDepthFormat(m_desc.format)) {
        info.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    } else {
        info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    CheckVk("vkCreateImage", vkCreateImage(m_device->GetVkDevice(), &info, nullptr, &m_image));

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(m_device->GetVkDevice(), m_image, &req);
    AllocateMemory(m_device, req, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_memory);
    CheckVk("vkBindImageMemory", vkBindImageMemory(m_device->GetVkDevice(), m_image, m_memory, 0));

    // Default full-resource image view (framebuffer attachment).
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = m_image;
    viewInfo.viewType = arraySize > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = info.format;
    viewInfo.subresourceRange = {AspectFor(m_desc), 0, mipCount, 0, arraySize};
    CheckVk("vkCreateImageView", vkCreateImageView(m_device->GetVkDevice(), &viewInfo, nullptr, &m_view));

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

// ---------------------------------------------------------------- VulkanResourceView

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
    VkImageView m_view;  // owned by the resource
};

VulkanResourceView::VulkanResourceView(ResourceViewDesc desc, VulkanResource* resource, VkImageView view)
    : m_desc(std::move(desc)), m_resource(resource), m_view(view) {}

VulkanResourceView::~VulkanResourceView() = default;

// ---------------------------------------------------------------- VulkanBuffer

class VulkanBuffer final : public IBuffer {
public:
    VulkanBuffer(VulkanDevice* device, const void* data, u64 size);
    ~VulkanBuffer() override;

    u32 GetId() const override { return m_id; }
    const void* GetData() const override { return m_mapped; }
    u64 GetSize() const override { return m_size; }
    VkBuffer GetBuffer() const { return m_buffer; }

private:
    VulkanDevice* m_device;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VkDeviceMemory m_memory = VK_NULL_HANDLE;
    void* m_mapped = nullptr;
    u64 m_size = 0;
    u32 m_id = 0;
};

VulkanBuffer::VulkanBuffer(VulkanDevice* device, const void* data, u64 size)
    : m_device(device), m_size(size), m_id(device->NextId()) {
    VkDevice dev = device->GetVkDevice();
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = size > 0 ? size : 1;
    info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    CheckVk("vkCreateBuffer", vkCreateBuffer(dev, &info, nullptr, &m_buffer));

    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(dev, m_buffer, &req);
    AllocateMemory(device, req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, m_memory);
    CheckVk("vkBindBufferMemory", vkBindBufferMemory(dev, m_buffer, m_memory, 0));

    if (size > 0 && data != nullptr) {
        CheckVk("vkMapMemory", vkMapMemory(dev, m_memory, 0, size, 0, &m_mapped));
        std::memcpy(m_mapped, data, size);
        vkUnmapMemory(dev, m_memory);
    }
}

VulkanBuffer::~VulkanBuffer() {
    if (m_device == nullptr || m_device->GetVkDevice() == VK_NULL_HANDLE) return;
    if (m_buffer != VK_NULL_HANDLE) vkDestroyBuffer(m_device->GetVkDevice(), m_buffer, nullptr);
    if (m_memory != VK_NULL_HANDLE) vkFreeMemory(m_device->GetVkDevice(), m_memory, nullptr);
}

// ---------------------------------------------------------------- VulkanPipeline

class VulkanPipeline final : public IPipeline {
public:
    VulkanPipeline(VulkanDevice* device, VkPipeline pipe, VkPipelineLayout layout, PipelineDesc desc);
    ~VulkanPipeline() override;

    const PipelineDesc& GetDesc() const override { return m_desc; }
    VkPipeline GetPipe() const { return m_pipe; }
    VkPipelineLayout GetLayout() const { return m_layout; }
    const std::vector<u8>& MaterialBytes() const { return m_packedMaterial; }

private:
    VulkanDevice* m_device;
    VkPipeline m_pipe = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    PipelineDesc m_desc;
    std::vector<u8> m_packedMaterial;
};

VulkanPipeline::VulkanPipeline(VulkanDevice* device, VkPipeline pipe, VkPipelineLayout layout, PipelineDesc desc)
    : m_device(device), m_pipe(pipe), m_layout(layout), m_desc(std::move(desc)) {
    m_desc.material.packed = PackMaterialDescriptor(m_desc.material);
    m_packedMaterial = m_desc.material.packed;
}

VulkanPipeline::~VulkanPipeline() {
    if (m_device == nullptr || m_device->GetVkDevice() == VK_NULL_HANDLE) return;
    if (m_pipe != VK_NULL_HANDLE) vkDestroyPipeline(m_device->GetVkDevice(), m_pipe, nullptr);
    if (m_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(m_device->GetVkDevice(), m_layout, nullptr);
}

// ---------------------------------------------------------------- VulkanCommandBuffer

class VulkanCommandBuffer final : public ICommandBuffer {
public:
    explicit VulkanCommandBuffer(VulkanDevice* device);
    ~VulkanCommandBuffer() override;

    void Begin() override;
    void End() override;
    void Transition(IResource* resource, ResourceState from, ResourceState target) override;
    void ClearRenderTarget(IResourceView* view, const Color& color) override;
    void ClearDepthStencil(IResourceView* view, f32 depth, u32 stencil) override;
    // Closes the render pass opened by the previous pass's draws, so each pass
    // in the frame is a real vkCmdBeginRenderPass/vkCmdEndRenderPass pair.
    void EndPass() override;
    void SetViewport(f32 x, f32 y, f32 width, f32 height, f32 minDepth, f32 maxDepth) override;
    void SetScissor(i32 x, i32 y, u32 width, u32 height) override;

    void SetPipeline(IPipeline* pipeline) override;
    void BindVertexBuffer(u32 slot, IBuffer* buffer, u32 stride, u32 offset) override;
    void BindIndexBuffer(IBuffer* buffer, IndexFormat format, u32 offset) override;
    void SetPrimitiveTopology(PrimitiveTopology topology) override;
    void SetMaterialDescriptor(const MaterialDescriptor& material) override;

    void Draw(u32 vertexCount, u32 instanceCount) override;
    void DrawIndexed(u32 indexCount, u32 instanceCount) override;
    void Dispatch(u32 groupX, u32 groupY, u32 groupZ) override;

    // M12 lighting bindings (descriptor set 0 of the lighting pipelines).
    void BindStorageBuffer(u32 slot, IBuffer* buffer) override;
    void BindShaderResource(u32 slot, IResourceView* view) override;
    void SetPushConstantData(const void* data, u32 size) override;

private:
    void EnsureRecording();
    void EnsureRenderPass();
    void EndActivePass();
    void BindDrawState();
    void PrepareLightingResources();
    void UpdateLightingDescriptors();
    void DestroyFramebuffers();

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

    // M4 pipeline state.
    VulkanPipeline* m_pipeline = nullptr;
    VulkanBuffer* m_vertexBuffer = nullptr;
    VulkanBuffer* m_indexBuffer = nullptr;
    IndexFormat m_indexFormat = IndexFormat::None;
    PrimitiveTopology m_topology = PrimitiveTopology::TriangleList;
    std::vector<u8> m_material;   // packed material descriptor for push constants
    bool m_hasMaterial = false;

    // M12 lighting state: slot-indexed shader resources, the light SSBO and
    // the extra push-constant bytes pushed at offset 32 for every draw.
    VulkanBuffer* m_storageBuffer = nullptr;
    VulkanResourceView* m_shaderResources[4] = {nullptr, nullptr, nullptr, nullptr};
    std::vector<u8> m_pushExtras;
    bool m_hasPushExtras = false;
    VkDescriptorSet m_lightingSet = VK_NULL_HANDLE;
    bool m_lightingDirty = true;   // bindings changed since m_lightingSet was written

    // Render-pass + readback bookkeeping. The render pass is device-cached and
    // borrowed; the framebuffer is owned (and destroyed) by this command buffer.
    // The app binds one attachment pair per pass; when either changes, the open
    // render pass is closed and the next draw begins a new one.
    VulkanResource* m_currentColorAttachment = nullptr;
    VulkanResource* m_currentDepthAttachment = nullptr;
    VulkanResource* m_renderPassColor = nullptr;
    VulkanResource* m_renderPassDepth = nullptr;
    std::vector<VulkanResource*> m_readbackTargets;
    VkRenderPass m_renderPass = VK_NULL_HANDLE;
    VkFramebuffer m_framebuffer = VK_NULL_HANDLE;
    // Framebuffers of earlier passes: the recording command buffer still refers
    // to them, so they are destroyed only once the queue is idle.
    std::vector<VkFramebuffer> m_retiredFramebuffers;
    bool m_renderPassActive = false;
};

VulkanCommandBuffer::VulkanCommandBuffer(VulkanDevice* device) : m_device(device) {}

void VulkanCommandBuffer::DestroyFramebuffers() {
    if (m_framebuffer != VK_NULL_HANDLE) m_retiredFramebuffers.push_back(m_framebuffer);
    m_framebuffer = VK_NULL_HANDLE;
    for (VkFramebuffer framebuffer : m_retiredFramebuffers) {
        vkDestroyFramebuffer(m_device->GetVkDevice(), framebuffer, nullptr);
    }
    m_retiredFramebuffers.clear();
}

VulkanCommandBuffer::~VulkanCommandBuffer() {
    if (m_device != nullptr && m_device->GetVkDevice() != VK_NULL_HANDLE) {
        if (m_cmd != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(m_device->GetVkDevice(), m_device->GetCommandPool(), 1, &m_cmd);
            m_cmd = VK_NULL_HANDLE;
        }
        DestroyFramebuffers();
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
    if (m_bad) return;
    EndActivePass();   // a recording already in progress is kept
    m_draws = 0;
    m_drawCount = 0;
    m_dispatches = 0;
    m_dispatchCount = 0;
    m_transitions = 0;
    m_viewports = 0;
    m_scissors = 0;
    m_pipeline = nullptr;
    m_vertexBuffer = nullptr;
    m_indexBuffer = nullptr;
    m_indexFormat = IndexFormat::None;
    m_topology = PrimitiveTopology::TriangleList;
    m_material.clear();
    m_hasMaterial = false;
    m_storageBuffer = nullptr;
    for (VulkanResourceView*& view : m_shaderResources) view = nullptr;
    m_pushExtras.clear();
    m_hasPushExtras = false;
    m_currentColorAttachment = nullptr;
    m_currentDepthAttachment = nullptr;
    m_renderPassColor = nullptr;
    m_renderPassDepth = nullptr;
    m_readbackTargets.clear();
    m_renderPass = VK_NULL_HANDLE;
    // Framebuffers are rebuilt per pass in EnsureRenderPass.
    if (m_cmd == VK_NULL_HANDLE) DestroyFramebuffers();
    m_lightingSet = VK_NULL_HANDLE;
    m_lightingDirty = true;
    m_renderPassActive = false;
    EnsureRecording();
}

void VulkanCommandBuffer::SetViewport(f32 x, f32 y, f32 width, f32 height, f32 minDepth, f32 maxDepth) {
    if (m_bad) return;
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;
    VkViewport vp{x, y, width, height, minDepth, maxDepth};
    vkCmdSetViewport(m_cmd, 0, 1, &vp);
    ++m_viewports;
}

void VulkanCommandBuffer::SetScissor(i32 x, i32 y, u32 width, u32 height) {
    if (m_bad) return;
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;
    VkRect2D sc{{x, y}, {width, height}};
    vkCmdSetScissor(m_cmd, 0, 1, &sc);
    ++m_scissors;
}

void VulkanCommandBuffer::SetPipeline(IPipeline* pipeline) {
    m_pipeline = static_cast<VulkanPipeline*>(pipeline);
}

void VulkanCommandBuffer::BindVertexBuffer(u32 slot, IBuffer* buffer, u32 stride, u32 offset) {
    (void)stride;
    if (m_bad) return;
    m_vertexBuffer = static_cast<VulkanBuffer*>(buffer);
}

void VulkanCommandBuffer::BindIndexBuffer(IBuffer* buffer, IndexFormat format, u32 offset) {
    (void)offset;
    if (m_bad) return;
    m_indexBuffer = static_cast<VulkanBuffer*>(buffer);
    m_indexFormat = format;
}

void VulkanCommandBuffer::SetPrimitiveTopology(PrimitiveTopology topology) {
    m_topology = topology;
}

void VulkanCommandBuffer::SetMaterialDescriptor(const MaterialDescriptor& material) {
    m_material = PackMaterialDescriptor(material);
    m_hasMaterial = true;
}

void VulkanCommandBuffer::BindStorageBuffer(u32 slot, IBuffer* buffer) {
    auto* storage = static_cast<VulkanBuffer*>(buffer);
    if (slot != 1u || m_storageBuffer == storage) return;
    m_storageBuffer = storage;
    m_lightingDirty = true;
}

void VulkanCommandBuffer::BindShaderResource(u32 slot, IResourceView* view) {
    auto* resource = static_cast<VulkanResourceView*>(view);
    if (slot >= 4u || m_shaderResources[slot] == resource) return;
    m_shaderResources[slot] = resource;
    m_lightingDirty = true;
}

void VulkanCommandBuffer::SetPushConstantData(const void* data, u32 size) {
    if (data == nullptr || size == 0u) {
        m_pushExtras.clear();
        m_hasPushExtras = false;
        return;
    }
    const u8* bytes = static_cast<const u8*>(data);
    m_pushExtras.assign(bytes, bytes + size);
    m_hasPushExtras = true;
}

// Bind pipeline + buffers + dynamic viewport/scissor + push constants. Called by
// Draw/DrawIndexed after the render pass is active. The viewport uses a negative
// height so Vulkan NDC (+y up) maps to the row-0=top CPU rasterizer convention.
void VulkanCommandBuffer::BindDrawState() {
    vkCmdBindPipeline(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->GetPipe());

    if (m_vertexBuffer != nullptr) {
        VkBuffer vb = m_vertexBuffer->GetBuffer();
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(m_cmd, 0, 1, &vb, &offset);
    }
    if (m_indexBuffer != nullptr && m_indexFormat != IndexFormat::None) {
        VkBuffer ib = m_indexBuffer->GetBuffer();
        VkDeviceSize offset = 0;
        vkCmdBindIndexBuffer(m_cmd, ib, offset, ToVkIndexType(m_indexFormat));
    }

    // Either attachment defines the pass extent: the shadow pass has no colour.
    VulkanResource* extentSource = m_currentColorAttachment != nullptr
                                       ? m_currentColorAttachment
                                       : m_currentDepthAttachment;
    const ResourceDesc& desc = extentSource->GetDesc();
    const f32 width = static_cast<f32>(desc.width > 0 ? desc.width : 1u);
    const f32 height = static_cast<f32>(desc.height > 0 ? desc.height : 1u);
    VkViewport vp{0.0f, height, width, -height, 0.0f, 1.0f};
    vkCmdSetViewport(m_cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, {desc.width > 0 ? desc.width : 1u, desc.height > 0 ? desc.height : 1u}};
    vkCmdSetScissor(m_cmd, 0, 1, &sc);

    const std::vector<u8>& mat = m_hasMaterial ? m_material : m_pipeline->MaterialBytes();
    VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    if (m_pipeline->GetDesc().lighting) {
        UpdateLightingDescriptors();
        vkCmdPushConstants(m_cmd, m_pipeline->GetLayout(), stages, 0,
                           static_cast<u32>(mat.size()), mat.data());
        if (m_hasPushExtras && !m_pushExtras.empty()) {
            vkCmdPushConstants(m_cmd, m_pipeline->GetLayout(), stages, kPushConstantSize,
                               static_cast<u32>(m_pushExtras.size()), m_pushExtras.data());
        }
        return;
    }
    vkCmdPushConstants(m_cmd, m_pipeline->GetLayout(), stages,
                       0, static_cast<u32>(mat.size()), mat.data());
}

// Transition every bound shader resource to its read-only layout. Barriers are
// not allowed inside a render pass, so this runs before the draw's pass begins
// and closes an open one first (the passes LOAD, so reopening keeps the image).
void VulkanCommandBuffer::PrepareLightingResources() {
    if (!m_pipeline->GetDesc().lighting) return;
    for (VulkanResourceView* view : m_shaderResources) {
        if (view == nullptr) continue;
        auto* resource = static_cast<VulkanResource*>(view->GetResource());
        if (resource == nullptr) continue;
        // An attachment of this draw cannot be sampled by it.
        if (resource == m_currentColorAttachment || resource == m_currentDepthAttachment) continue;

        // The attachment was just written by the pass that ended, so the source
        // stage/access follows its previous layout; depth images must go to
        // DEPTH_READ_ONLY_OPTIMAL (SHADER_READ_ONLY is not legal for a depth
        // aspect) and colour images to SHADER_READ_ONLY_OPTIMAL.
        const bool depth = IsDepthFormat(resource->GetDesc().format);
        const VkImageLayout target = depth ? VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL
                                           : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        if (resource->GetLayout() == target) continue;
        EndActivePass();   // also updates the tracked layouts read below

        VkPipelineStageFlags srcStage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        VkAccessFlags srcAccess = 0;
        switch (resource->GetLayout()) {
            case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
                srcStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
                srcAccess = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                break;
            case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
                srcStage = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
                srcAccess = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
                break;
            case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
                srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
                srcAccess = VK_ACCESS_TRANSFER_WRITE_BIT;
                break;
            case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
                srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
                srcAccess = VK_ACCESS_TRANSFER_READ_BIT;
                break;
            default:
                break;
        }
        resource->TransitionTo(m_cmd, target, srcStage, srcAccess,
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        resource->SetLayout(target);
    }
}

// Bind descriptor set 0 for this draw. A set must not be rewritten once it is
// bound, so changed bindings get a new one. The light SSBO needs no barrier:
// host writes made before vkQueueSubmit are visible to the device.
void VulkanCommandBuffer::UpdateLightingDescriptors() {
    if (m_lightingSet != VK_NULL_HANDLE && !m_lightingDirty) {
        vkCmdBindDescriptorSets(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->GetLayout(),
                                0, 1, &m_lightingSet, 0, nullptr);
        return;
    }
    m_lightingSet = m_device->AllocLightingSet();
    if (m_lightingSet == VK_NULL_HANDLE) {
        m_bad = true;
        return;
    }

    VkDescriptorImageInfo imageInfos[4]{};
    for (u32 slot = 0; slot < 4u; ++slot) {
        VulkanResourceView* view = m_shaderResources[slot];
        if (view == nullptr) continue;
        auto* resource = static_cast<VulkanResource*>(view->GetResource());
        const bool depth = IsDepthFormat(resource->GetDesc().format);
        imageInfos[slot].sampler = depth ? m_device->GetDepthSampler() : m_device->GetSampler();
        imageInfos[slot].imageView = resource->GetView();
        imageInfos[slot].imageLayout = depth ? VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL
                                             : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    VkDescriptorBufferInfo bufferInfo{};
    if (m_storageBuffer != nullptr) {
        bufferInfo.buffer = m_storageBuffer->GetBuffer();
        bufferInfo.offset = 0;
        bufferInfo.range = VK_WHOLE_SIZE;
    }

    // Only write descriptors for slots that are actually bound; a null
    // imageView/bufferInfo would be invalid and crashes the CPU driver.
    VkWriteDescriptorSet writes[4]{};
    u32 writeCount = 0;
    for (u32 slot = 0; slot < 4u; ++slot) {
        if (m_shaderResources[slot] == nullptr && !(slot == 1u && m_storageBuffer != nullptr)) {
            continue;
        }
        VkWriteDescriptorSet& write = writes[writeCount];
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = m_lightingSet;
        write.dstBinding = slot;
        write.dstArrayElement = 0;
        write.descriptorCount = 1;
        if (slot == 1u) {
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &bufferInfo;
        } else {
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &imageInfos[slot];
        }
        ++writeCount;
    }
    vkUpdateDescriptorSets(m_device->GetVkDevice(), writeCount, writes, 0, nullptr);
    m_lightingDirty = false;

    vkCmdBindDescriptorSets(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->GetLayout(),
                            0, 1, &m_lightingSet, 0, nullptr);
}

void VulkanCommandBuffer::Draw(u32 vertexCount, u32 instanceCount) {
    // A pass may be depth-only (shadow) or colour-only, so either attachment
    // makes a draw legal.
    if (m_bad || m_pipeline == nullptr ||
        (m_currentColorAttachment == nullptr && m_currentDepthAttachment == nullptr)) {
        return;
    }
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;
    PrepareLightingResources();
    EnsureRenderPass();
    if (m_bad) return;
    BindDrawState();
    if (m_bad) return;
    vkCmdDraw(m_cmd, vertexCount, instanceCount, 0, 0);
    m_draws += instanceCount;
    ++m_drawCount;
}

void VulkanCommandBuffer::DrawIndexed(u32 indexCount, u32 instanceCount) {
    if (m_bad || m_pipeline == nullptr ||
        (m_currentColorAttachment == nullptr && m_currentDepthAttachment == nullptr)) {
        return;
    }
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;
    PrepareLightingResources();
    EnsureRenderPass();
    if (m_bad) return;
    BindDrawState();
    if (m_bad) return;
    vkCmdDrawIndexed(m_cmd, indexCount, instanceCount, 0, 0, 0);
    m_draws += instanceCount;
    ++m_drawCount;
}

void VulkanCommandBuffer::Dispatch(u32 groupX, u32 groupY, u32 groupZ) {
    if (m_bad) return;
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;
    m_dispatches += static_cast<u64>(groupX) * groupY * groupZ;
    ++m_dispatchCount;
}

void VulkanCommandBuffer::EnsureRenderPass() {
    VulkanResource* color = m_currentColorAttachment;
    VulkanResource* depth = m_currentDepthAttachment;
    if (m_renderPassActive) {
        if (m_renderPassColor == color && m_renderPassDepth == depth) return;
        // The app moved on to a new attachment set: close the previous pass
        // first, so the frame really is a sequence of passes.
        EndActivePass();
    }
    if (color == nullptr && depth == nullptr) return;

    VkFormat colorFormat = color != nullptr ? ToVkFormat(color->GetDesc().format) : VK_FORMAT_UNDEFINED;
    VkFormat depthFormat = depth != nullptr ? ToVkFormat(depth->GetDesc().format) : VK_FORMAT_UNDEFINED;
    if (colorFormat == VK_FORMAT_UNDEFINED && depthFormat == VK_FORMAT_UNDEFINED) {
        colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
    }
    m_renderPass = m_device->GetRenderPass(colorFormat, depthFormat);  // device-cached
    if (m_renderPass == VK_NULL_HANDLE) {
        m_bad = true;
        return;
    }

    if (m_framebuffer != VK_NULL_HANDLE) {
        m_retiredFramebuffers.push_back(m_framebuffer);
        m_framebuffer = VK_NULL_HANDLE;
    }
    // Attachment order must match VulkanDevice::GetRenderPass: colour, depth.
    VkImageView views[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    u32 viewCount = 0;
    if (colorFormat != VK_FORMAT_UNDEFINED) views[viewCount++] = color->GetView();
    if (depthFormat != VK_FORMAT_UNDEFINED) views[viewCount++] = depth->GetView();

    VulkanResource* extentSource = color != nullptr ? color : depth;
    const ResourceDesc& sizeDesc = extentSource->GetDesc();
    const u32 width = sizeDesc.width > 0 ? sizeDesc.width : 1u;
    const u32 height = sizeDesc.height > 0 ? sizeDesc.height : 1u;

    VkFramebufferCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = m_renderPass;
    fci.width = width;
    fci.height = height;
    fci.layers = 1;
    fci.attachmentCount = viewCount;
    fci.pAttachments = views;
    m_framebuffer = VK_NULL_HANDLE;
    CheckVk("vkCreateFramebuffer",
            vkCreateFramebuffer(m_device->GetVkDevice(), &fci, nullptr, &m_framebuffer));
    if (m_framebuffer == VK_NULL_HANDLE) {
        m_bad = true;
        return;
    }

    VkRenderPassBeginInfo bbi{};
    bbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    bbi.renderPass = m_renderPass;
    bbi.framebuffer = m_framebuffer;
    bbi.renderArea.offset = {0, 0};
    bbi.renderArea.extent = {width, height};
    // LOAD: every attachment was cleared explicitly before the pass began.
    bbi.clearValueCount = 0;
    bbi.pClearValues = nullptr;
    vkCmdBeginRenderPass(m_cmd, &bbi, VK_SUBPASS_CONTENTS_INLINE);
    m_renderPassActive = true;
    m_renderPassColor = color;
    m_renderPassDepth = depth;
}

void VulkanCommandBuffer::EndActivePass() {
    if (!m_renderPassActive) return;
    vkCmdEndRenderPass(m_cmd);
    m_renderPassActive = false;
    // finalLayouts of the render pass created above.
    if (m_renderPassColor != nullptr) {
        m_renderPassColor->SetLayout(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    if (m_renderPassDepth != nullptr) {
        m_renderPassDepth->SetLayout(VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    }
    // Descriptor sets belong to the pass that bound them: the next pass binds
    // different views, so force a fresh set.
    m_lightingSet = VK_NULL_HANDLE;
}

void VulkanCommandBuffer::EndPass() {
    if (m_bad) return;
    EndActivePass();
    m_currentColorAttachment = nullptr;
    m_currentDepthAttachment = nullptr;
}

void VulkanCommandBuffer::ClearRenderTarget(IResourceView* view, const Color& color) {
    if (m_bad || view == nullptr) return;
    auto* vkView = dynamic_cast<VulkanResourceView*>(view);
    if (vkView == nullptr) return;
    auto* resource = dynamic_cast<VulkanResource*>(vkView->GetResource());
    if (resource == nullptr || resource->GetImage() == VK_NULL_HANDLE) return;

    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;

    EndActivePass();
    m_currentColorAttachment = resource;
    m_readbackTargets.push_back(resource);

    // TRANSFER_DST -> clear -> COLOR_ATTACHMENT so the render pass can LOAD it.
    resource->TransitionTo(m_cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    resource->SetLayout(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

    const ResourceDesc& desc = resource->GetDesc();
    const VkImageAspectFlags aspect = AspectFor(desc);
    const VkImageSubresourceRange range{aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    if (aspect == VK_IMAGE_ASPECT_COLOR_BIT) {
        const VkClearColorValue value{{color.r, color.g, color.b, color.a}};
        vkCmdClearColorImage(m_cmd, resource->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                             &value, 1, &range);
    } else {
        const VkClearDepthStencilValue value{color.r, 0u};
        vkCmdClearDepthStencilImage(m_cmd, resource->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    &value, 1, &range);
    }

    resource->TransitionTo(m_cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    resource->SetLayout(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
}

void VulkanCommandBuffer::ClearDepthStencil(IResourceView* view, f32 depth, u32) {
    if (m_bad || view == nullptr) return;
    auto* vkView = dynamic_cast<VulkanResourceView*>(view);
    if (vkView == nullptr) return;
    auto* resource = dynamic_cast<VulkanResource*>(vkView->GetResource());
    if (resource == nullptr || resource->GetImage() == VK_NULL_HANDLE) return;

    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;

    // A new depth attachment means a new pass; close the previous one first.
    // The pass's colour attachment (if any) is already bound by the clear that
    // preceded this call, so it is left alone.
    EndActivePass();
    m_currentDepthAttachment = resource;
    m_readbackTargets.push_back(resource);

    // ATTACHMENT -> TRANSFER_DST -> clear -> ATTACHMENT, so the pass can LOAD
    // the cleared values (the render pass uses LOAD, not CLEAR).
    resource->TransitionTo(m_cmd, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    resource->SetLayout(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

    const ResourceDesc& desc = resource->GetDesc();
    const VkImageSubresourceRange range{AspectFor(desc), 0, VK_REMAINING_MIP_LEVELS, 0,
                                        VK_REMAINING_ARRAY_LAYERS};
    const VkClearDepthStencilValue value{depth, 0u};
    vkCmdClearDepthStencilImage(m_cmd, resource->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                &value, 1, &range);

    resource->TransitionTo(m_cmd, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    resource->SetLayout(VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
}

void VulkanCommandBuffer::End() {
    if (m_cmd == VK_NULL_HANDLE || m_bad) return;

    // Close the final pass of the frame (CompositeHDR).
    EndActivePass();

    // Copy readback targets to host-visible staging buffers.
    for (VulkanResource* att : m_readbackTargets) {
        if (att == nullptr || att->GetReadbackBuffer() == VK_NULL_HANDLE) continue;
        // The source stage/access follows the attachment's current layout: a
        // depth attachment was last written by the depth tests, a colour
        // attachment by the colour writes, a sampled input by the shader.
        VkPipelineStageFlags srcStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkAccessFlags srcAccess = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        switch (att->GetLayout()) {
            case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
                srcStage = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
                srcAccess = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
                break;
            case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
            case VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL:
                srcStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
                srcAccess = VK_ACCESS_SHADER_READ_BIT;
                break;
            default:
                break;
        }
        att->TransitionTo(m_cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          srcStage, srcAccess,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        const ResourceDesc& d = att->GetDesc();
        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = AspectFor(d);
        region.imageSubresource.mipLevel = 0;
        region.imageSubresource.baseArrayLayer = 0;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = {d.width > 0 ? d.width : 1u, d.height > 0 ? d.height : 1u, 1};
        vkCmdCopyImageToBuffer(m_cmd, att->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               att->GetReadbackBuffer(), 1, &region);
        att->SetLayout(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }

    vkEndCommandBuffer(m_cmd);

    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &m_cmd;
    VkResult sr = vkQueueSubmit(m_device->GetQueue(), 1, &submit, VK_NULL_HANDLE);
    if (sr != VK_SUCCESS) m_bad = true;
    if (vkQueueWaitIdle(m_device->GetQueue()) != VK_SUCCESS) m_bad = true;
    m_device->ResetLightingPool();

    vkFreeCommandBuffers(m_device->GetVkDevice(), m_device->GetCommandPool(), 1, &m_cmd);
    m_cmd = VK_NULL_HANDLE;
    DestroyFramebuffers();
}

void VulkanCommandBuffer::Transition(IResource* resource, ResourceState, ResourceState target) {
    ++m_transitions;
    if (m_bad || resource == nullptr) return;
    auto* vkResource = dynamic_cast<VulkanResource*>(resource);
    if (vkResource == nullptr || vkResource->GetImage() == VK_NULL_HANDLE) return;
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;

    // Transitions are recorded outside a render pass. If one targets a resource
    // that is not part of the currently open pass, the app has moved on to the
    // next pass, so close the current one first.
    if (m_renderPassActive && vkResource != m_renderPassColor && vkResource != m_renderPassDepth) {
        EndActivePass();
    }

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

// ---------------------------------------------------------------- VulkanDevice bodies

VkRenderPass VulkanDevice::GetRenderPass(VkFormat colorFormat, VkFormat depthFormat) {
    const u64 key = (static_cast<u64>(colorFormat) << 32) | static_cast<u64>(depthFormat);
    auto it = m_renderPasses.find(key);
    if (it != m_renderPasses.end()) return it->second;

    std::vector<VkAttachmentDescription> attachments;
    VkAttachmentReference colorRef{};
    colorRef.attachment = 0;
    colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference depthRef{};
    depthRef.attachment = 0;
    depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    bool hasColor = false;
    bool hasDepth = false;

    if (colorFormat != VK_FORMAT_UNDEFINED) {
        VkAttachmentDescription desc{};
        desc.format = colorFormat;
        desc.samples = VK_SAMPLE_COUNT_1_BIT;
        // LOAD (not CLEAR): the backend clears explicitly with
        // vkCmdClearColorImage after transitioning to TRANSFER_DST.
        desc.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        desc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        desc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        desc.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        desc.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        // Matches the layout tracked by VulkanResource after the pass ends, so
        // the readback transition (and later shader sampling) starts from a
        // layout the driver actually has.
        desc.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorRef.attachment = static_cast<u32>(attachments.size());
        attachments.push_back(desc);
        hasColor = true;
    }
    if (depthFormat != VK_FORMAT_UNDEFINED) {
        VkAttachmentDescription desc{};
        desc.format = depthFormat;
        desc.samples = VK_SAMPLE_COUNT_1_BIT;
        desc.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        desc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        desc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        desc.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        desc.initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        desc.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthRef.attachment = static_cast<u32>(attachments.size());
        attachments.push_back(desc);
        hasDepth = true;
    }
    if (attachments.empty()) {
        return VK_NULL_HANDLE;
    }

    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = hasColor ? 1u : 0u;
    sub.pColorAttachments = hasColor ? &colorRef : nullptr;
    sub.pDepthStencilAttachment = hasDepth ? &depthRef : nullptr;

    // External dependencies, not a self-dependency: the renderer barriers
    // attachments into read-only layouts between passes, and those barriers
    // have to be visible to the next pass's fragment / depth stages.
    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[0].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    deps[1].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    VkRenderPassCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ci.attachmentCount = static_cast<u32>(attachments.size());
    ci.pAttachments = attachments.data();
    ci.subpassCount = 1;
    ci.pSubpasses = &sub;
    ci.dependencyCount = 2;
    ci.pDependencies = deps;
    VkRenderPass rp = VK_NULL_HANDLE;
    CheckVk("vkCreateRenderPass", vkCreateRenderPass(m_device, &ci, nullptr, &rp));
    if (rp == VK_NULL_HANDLE) {
        return VK_NULL_HANDLE;
    }
    m_renderPasses[key] = rp;
    return rp;
}

VulkanDevice::VulkanDevice() {
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "banal";
    app.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    app.pEngineName = "banal";
    app.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    // 1.3 so instance-level vkGetInstanceProcAddr resolves the core dynamic
    // rendering entry points the ImGui Vulkan backend loads (VK_KHR
    // dynamic_rendering is core in 1.3; all backends here support >= 1.3).
    app.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo instanceInfo{};
    instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instanceInfo.pApplicationInfo = &app;
#ifdef BS_RENDERER_WINDOWING
    std::vector<const char*> enabledExtensions;
    {
        std::vector<const char*> wanted = { VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME };
        u32 extCount = 0;
        CheckVk("vkEnumerateInstanceExtensionProperties", vkEnumerateInstanceExtensionProperties(nullptr, &extCount, nullptr));
        std::vector<VkExtensionProperties> available(extCount);
        CheckVk("vkEnumerateInstanceExtensionProperties", vkEnumerateInstanceExtensionProperties(nullptr, &extCount, available.data()));
        for (const char* ext : wanted) {
            for (const VkExtensionProperties& prop : available) {
                if (std::strcmp(prop.extensionName, ext) == 0) { enabledExtensions.push_back(ext); break; }
            }
        }
        m_headlessSupported = std::find(enabledExtensions.begin(), enabledExtensions.end(), VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME) != enabledExtensions.end();
        instanceInfo.enabledExtensionCount = static_cast<u32>(enabledExtensions.size());
        instanceInfo.ppEnabledExtensionNames = enabledExtensions.data();
    }
#endif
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

    // The ImGui backend renders with dynamic rendering; enable it when supported.
    VkPhysicalDeviceVulkan13Features device13Features{};
    device13Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(m_physical, &properties);
    if (properties.apiVersion >= VK_API_VERSION_1_3) {
        VkPhysicalDeviceVulkan13Features queried13Features{};
        queried13Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        VkPhysicalDeviceFeatures2 features2{};
        features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        features2.pNext = &queried13Features;
        vkGetPhysicalDeviceFeatures2(m_physical, &features2);
        device13Features.dynamicRendering = queried13Features.dynamicRendering;
    }

    VkDeviceCreateInfo deviceInfo{};
    deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceInfo.queueCreateInfoCount = 1;
    deviceInfo.pQueueCreateInfos = &queueInfo;
#ifdef BS_RENDERER_WINDOWING
    const char* deviceExtensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    deviceInfo.enabledExtensionCount = 1;
    deviceInfo.ppEnabledExtensionNames = deviceExtensions;
#endif
    if (device13Features.dynamicRendering == VK_TRUE) deviceInfo.pNext = &device13Features;
    CheckVk("vkCreateDevice", vkCreateDevice(m_physical, &deviceInfo, nullptr, &m_device));
    vkGetDeviceQueue(m_device, m_queueFamily, 0, &m_queue);

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = m_queueFamily;
    CheckVk("vkCreateCommandPool", vkCreateCommandPool(m_device, &poolInfo, nullptr, &m_commandPool));

#ifdef BS_RENDERER_WINDOWING
    // Create headless surface for offscreen rendering when VK_EXT_headless_surface is available.
    if (m_headlessSupported) {
        auto fpCreateHeadlessSurface = reinterpret_cast<PFN_vkCreateHeadlessSurfaceEXT>(
            vkGetInstanceProcAddr(m_instance, "vkCreateHeadlessSurfaceEXT"));
        if (!fpCreateHeadlessSurface) {
            throw std::runtime_error("BS_RENDERER_WINDOWING enabled but vkCreateHeadlessSurfaceEXT not available");
        }
        VkHeadlessSurfaceCreateInfoEXT hsc{};
        hsc.sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT;
        hsc.flags = 0;
        VkResult surfaceResult = fpCreateHeadlessSurface(m_instance, &hsc, nullptr, &m_surface);
        if (surfaceResult != VK_SUCCESS) {
            throw std::runtime_error("vkCreateHeadlessSurfaceEXT failed: " + std::to_string(static_cast<int>(surfaceResult)));
        }
    } else {
        fprintf(stderr, "[banal/renderer] VK_EXT_headless_surface not available; headless surface creation skipped\n");
    }
#endif

    // M12 lighting descriptor objects.
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.maxLod = 1.0f;
    CheckVk("vkCreateSampler", vkCreateSampler(m_device, &samplerInfo, nullptr, &m_sampler));

    samplerInfo.magFilter = VK_FILTER_NEAREST;
    samplerInfo.minFilter = VK_FILTER_NEAREST;
    CheckVk("vkCreateSampler", vkCreateSampler(m_device, &samplerInfo, nullptr, &m_depthSampler));

    VkDescriptorSetLayoutBinding lightingBindings[4]{};
    lightingBindings[0].binding = 0;
    lightingBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    lightingBindings[0].descriptorCount = 1;
    lightingBindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    lightingBindings[1].binding = 1;
    lightingBindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    lightingBindings[1].descriptorCount = 1;
    // Vertex stage too: the shadow and main passes take their projections from
    // the scene block.
    lightingBindings[1].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    lightingBindings[2].binding = 2;
    lightingBindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    lightingBindings[2].descriptorCount = 1;
    lightingBindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    lightingBindings[3].binding = 3;
    lightingBindings[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    lightingBindings[3].descriptorCount = 1;
    lightingBindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setInfo.bindingCount = 4;
    setInfo.pBindings = lightingBindings;
    CheckVk("vkCreateDescriptorSetLayout",
            vkCreateDescriptorSetLayout(m_device, &setInfo, nullptr, &m_lightingSetLayout));

    VkDescriptorPoolSize poolSizes[2]{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[0].descriptorCount = 256;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSizes[1].descriptorCount = 64;
    VkDescriptorPoolCreateInfo poolCreateInfo{};
    poolCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    // Each pass gets its own descriptor set (the bindings differ per pass, so a
    // single shared set would alias), and sets are never recycled.
    poolCreateInfo.maxSets = 64;
    poolCreateInfo.poolSizeCount = 2;
    poolCreateInfo.pPoolSizes = poolSizes;
    CheckVk("vkCreateDescriptorPool",
            vkCreateDescriptorPool(m_device, &poolCreateInfo, nullptr, &m_lightingPool));
}

VkDescriptorSet VulkanDevice::AllocLightingSet() {
    VkDescriptorSetAllocateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    info.descriptorPool = m_lightingPool;
    info.descriptorSetCount = 1;
    info.pSetLayouts = &m_lightingSetLayout;

    VkDescriptorSet set = VK_NULL_HANDLE;
    CheckVk("vkAllocateDescriptorSets", vkAllocateDescriptorSets(m_device, &info, &set));
    return set;
}

VulkanDevice::~VulkanDevice() {
    if (m_device != VK_NULL_HANDLE) vkDeviceWaitIdle(m_device);
    m_views.clear();
    m_resources.clear();
    for (auto& rp : m_renderPasses) {
        if (rp.first != VK_FORMAT_UNDEFINED) vkDestroyRenderPass(m_device, rp.second, nullptr);
    }
    m_renderPasses.clear();
    if (m_lightingPool != VK_NULL_HANDLE) vkDestroyDescriptorPool(m_device, m_lightingPool, nullptr);
    if (m_lightingSetLayout != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(m_device, m_lightingSetLayout, nullptr);
    }
    if (m_sampler != VK_NULL_HANDLE) vkDestroySampler(m_device, m_sampler, nullptr);
    if (m_depthSampler != VK_NULL_HANDLE) vkDestroySampler(m_device, m_depthSampler, nullptr);
    if (m_device != VK_NULL_HANDLE && m_commandPool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(m_device, m_commandPool, nullptr);
    }
    if (m_device != VK_NULL_HANDLE) vkDestroyDevice(m_device, nullptr);
    if (m_instance != VK_NULL_HANDLE && m_surface != VK_NULL_HANDLE) {
        auto fpDestroySurface = reinterpret_cast<PFN_vkDestroySurfaceKHR>(
            vkGetInstanceProcAddr(m_instance, "vkDestroySurfaceKHR"));
        if (fpDestroySurface) fpDestroySurface(m_instance, m_surface, nullptr);
    }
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
    // The resource owns a default full-resource image view; views share it.
    auto result = std::make_shared<VulkanResourceView>(desc, resource, resource->GetView());
    m_views[NextId()] = result;
    return result;
}

std::shared_ptr<ICommandBuffer> VulkanDevice::CreateCommandBuffer() {
    return std::make_shared<VulkanCommandBuffer>(this);
}

std::shared_ptr<IBuffer> VulkanDevice::CreateBuffer(const void* data, u64 size) {
    return std::make_shared<VulkanBuffer>(this, data, size);
}

VkShaderModule CreateShaderModule(VkDevice dev, const std::vector<u32>& spirv) {
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = spirv.size() * sizeof(u32);
    ci.pCode = spirv.data();
    VkShaderModule mod = VK_NULL_HANDLE;
    CheckVk("vkCreateShaderModule", vkCreateShaderModule(dev, &ci, nullptr, &mod));
    return mod;
}

// Compile GLSL from the pipeline descriptor's shader sources/stages at runtime
// (glslc / glslangValidator discovered from $VULKAN_SDK / $PATH). Returns
// nullptr on compile failure rather than throwing.
std::shared_ptr<IPipeline> VulkanDevice::CreateGraphicsPipeline(const PipelineDesc& desc) {
    VkDevice dev = m_device;

    std::vector<u32> vsSpirv, fsSpirv;
    if (desc.vertexShader != nullptr) {
        if (!desc.vertexShader->spirv.empty()) {
            vsSpirv = desc.vertexShader->spirv;
        } else {
            std::optional<CompiledShader> cs = CompileGLSLToSPIRV(
                Shader::Stage::Vertex, desc.vertexShader->name, desc.vertexShader->source);
            if (!cs) return nullptr;
            vsSpirv = cs->spirv;
        }
    }
    if (desc.fragmentShader != nullptr) {
        if (!desc.fragmentShader->spirv.empty()) {
            fsSpirv = desc.fragmentShader->spirv;
        } else {
            std::optional<CompiledShader> cs = CompileGLSLToSPIRV(
                Shader::Stage::Fragment, desc.fragmentShader->name, desc.fragmentShader->source);
            if (!cs) return nullptr;
            fsSpirv = cs->spirv;
        }
    }
    if (vsSpirv.empty() || fsSpirv.empty()) return nullptr;

    VkShaderModule vsModule = CreateShaderModule(dev, vsSpirv);
    VkShaderModule fsModule = CreateShaderModule(dev, fsSpirv);

    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = sizeof(Vertex);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attr[3];
    attr[0].location = 0;
    attr[0].binding = 0;
    attr[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    attr[0].offset = offsetof(Vertex, position);
    attr[1].location = 1;
    attr[1].binding = 0;
    attr[1].format = VK_FORMAT_R32G32B32_SFLOAT;
    attr[1].offset = offsetof(Vertex, normal);
    attr[2].location = 2;
    attr[2].binding = 0;
    attr[2].format = VK_FORMAT_R32G32_SFLOAT;
    attr[2].offset = offsetof(Vertex, uv);
    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &binding;
    vi.vertexAttributeDescriptionCount = 3;
    vi.pVertexAttributeDescriptions = attr;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = ToVkTopology(desc.topology);

    // Viewport/scissor are dynamic state; set per draw in BindDrawState.
    VkPipelineViewportStateCreateInfo vpc{};
    vpc.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vpc.viewportCount = 1;
    vpc.pViewports = nullptr;
    vpc.scissorCount = 1;
    vpc.pScissors = nullptr;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = desc.cullTriangle ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    // A depth-only pipeline (shadow pass) has no colour attachment; the legacy
    // M4 pipelines declare neither, and keep their RGBA8 fallback.
    VkFormat rtFormat = ToVkFormat(desc.renderTargetFormat);
    const VkFormat depthVkFormat = ToVkFormat(desc.depthFormat);
    if (rtFormat == VK_FORMAT_UNDEFINED && depthVkFormat == VK_FORMAT_UNDEFINED) {
        rtFormat = VK_FORMAT_R8G8B8A8_UNORM;
    }

    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = desc.depthFormat != Format::Unknown ? VK_TRUE : VK_FALSE;
    ds.depthWriteEnable = desc.depthWrite ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;

    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    cba.blendEnable = VK_FALSE;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = rtFormat == VK_FORMAT_UNDEFINED ? 0u : 1u;
    cb.pAttachments = &cba;

    VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{};
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;

    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = desc.lighting ? kLightingPushConstantSize : kPushConstantSize;
    VkDescriptorSetLayout setLayout = desc.lighting ? GetLightingSetLayout() : VK_NULL_HANDLE;
    VkPipelineLayoutCreateInfo pl{};
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pcr;
    pl.setLayoutCount = desc.lighting ? 1u : 0u;
    pl.pSetLayouts = desc.lighting ? &setLayout : nullptr;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    if (vkCreatePipelineLayout(dev, &pl, nullptr, &layout) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, vsModule, nullptr);
        vkDestroyShaderModule(dev, fsModule, nullptr);
        return nullptr;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vsModule;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fsModule;
    stages[1].pName = "main";

    VkGraphicsPipelineCreateInfo gp{};
    gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gp.stageCount = 2;
    gp.pStages = stages;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vpc;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &dyn;
    gp.layout = layout;
    gp.renderPass = GetRenderPass(rtFormat, depthVkFormat);
    gp.subpass = 0;

    VkPipeline pipe = VK_NULL_HANDLE;
    VkResult pr = VK_ERROR_INITIALIZATION_FAILED;
    if (!VkCallGuarded([&] { pr = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &pipe); })) {
        // Driver segfaulted inside pipeline creation; leak the layout/modules
        // because its internal state is no longer trustworthy.
        return nullptr;
    }
    if (pr != VK_SUCCESS) {
        vkDestroyPipelineLayout(dev, layout, nullptr);
        vkDestroyShaderModule(dev, vsModule, nullptr);
        vkDestroyShaderModule(dev, fsModule, nullptr);
        return nullptr;
    }

    vkDestroyShaderModule(dev, vsModule, nullptr);
    vkDestroyShaderModule(dev, fsModule, nullptr);

    return std::make_shared<VulkanPipeline>(this, pipe, layout, desc);
}

#ifdef BS_RENDERER_WINDOWING
// ---------------------------------------------------------------- headless swapchain smoke (M13)
//
// Exercises the full windowing path without a display: a VkSurfaceKHR from
// VK_EXT_headless_surface, a real VkSwapchainKHR on it, one clear-color frame
// rendered, presented to the swapchain, and copied back through a buffer for
// golden-style verification. Runs entirely on Lavapipe in CI.

bool VulkanDevice::HeadlessSwapchainSmoke(u32 width, u32 height, std::vector<u8>* outRgba,
                                          std::string* outError) {
    auto fail = [&](const std::string& msg) {
        if (outError != nullptr) *outError = msg;
        return false;
    };
    if (m_surface == VK_NULL_HANDLE) {
        return fail("no headless surface (VK_EXT_headless_surface unavailable)");
    }

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    std::vector<VkImageView> views;
    VkBuffer readbackBuffer = VK_NULL_HANDLE;
    VkDeviceMemory readbackMemory = VK_NULL_HANDLE;
    VkSemaphore acquireSemaphore = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkResult acquireResult = VK_SUCCESS;
    u32 acquireIndex = 0;
    bool presented = false;

    // Destroy everything acquired so far; also runs on the CheckVk throw path.
    struct Guard {
        VulkanDevice* self;
        VkSwapchainKHR* swapchain;
        std::vector<VkImageView>* views;
        VkBuffer* buffer;
        VkDeviceMemory* memory;
        VkSemaphore* semaphore;
        VkFence* fence;
        bool* presented;
        ~Guard() {
            if (*presented) vkQueueWaitIdle(self->GetQueue());
            vkDeviceWaitIdle(self->GetVkDevice());
            if (*semaphore != VK_NULL_HANDLE) vkDestroySemaphore(self->GetVkDevice(), *semaphore, nullptr);
            if (*fence != VK_NULL_HANDLE) vkDestroyFence(self->GetVkDevice(), *fence, nullptr);
            if (*buffer != VK_NULL_HANDLE) vkDestroyBuffer(self->GetVkDevice(), *buffer, nullptr);
            if (*memory != VK_NULL_HANDLE) vkFreeMemory(self->GetVkDevice(), *memory, nullptr);
            for (VkImageView view : *views) vkDestroyImageView(self->GetVkDevice(), view, nullptr);
            if (*swapchain != VK_NULL_HANDLE) vkDestroySwapchainKHR(self->GetVkDevice(), *swapchain, nullptr);
        }
    } guard{this, &swapchain, &views, &readbackBuffer, &readbackMemory,
            &acquireSemaphore, &fence, &presented};

    VkSurfaceCapabilitiesKHR caps{};
    CheckVk("vkGetPhysicalDeviceSurfaceCapabilitiesKHR",
            vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_physical, m_surface, &caps));

    u32 formatCount = 0;
    CheckVk("vkGetPhysicalDeviceSurfaceFormatsKHR",
            vkGetPhysicalDeviceSurfaceFormatsKHR(m_physical, m_surface, &formatCount, nullptr));
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    CheckVk("vkGetPhysicalDeviceSurfaceFormatsKHR",
            vkGetPhysicalDeviceSurfaceFormatsKHR(m_physical, m_surface, &formatCount, formats.data()));
    if (formatCount == 0) return fail("surface reports no formats");
    VkSurfaceFormatKHR chosen = formats[0];
    for (const VkSurfaceFormatKHR& format : formats) {
        if (format.format == VK_FORMAT_B8G8R8A8_UNORM || format.format == VK_FORMAT_B8G8R8A8_SRGB) {
            chosen = format;
            break;
        }
    }

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == 0xFFFFFFFFu || extent.height == 0xFFFFFFFFu) {
        extent.width = std::max(caps.minImageExtent.width, std::min(width, caps.maxImageExtent.width));
        extent.height = std::max(caps.minImageExtent.height, std::min(height, caps.maxImageExtent.height));
    }
    u32 imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount) imageCount = caps.maxImageCount;

    VkSwapchainCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.surface = m_surface;
    sci.minImageCount = imageCount;
    sci.imageFormat = chosen.format;
    sci.imageColorSpace = chosen.colorSpace;
    sci.imageExtent = extent;
    sci.imageArrayLayers = 1;
    // TRANSFER_DST is required for vkCmdClearColorImage on the swapchain
    // images; without it llvmpipe drops the clear and readback is garbage.
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                     VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    sci.clipped = VK_TRUE;
    CheckVk("vkCreateSwapchainKHR", vkCreateSwapchainKHR(m_device, &sci, nullptr, &swapchain));

    u32 swapImageCount = 0;
    CheckVk("vkGetSwapchainImagesKHR", vkGetSwapchainImagesKHR(m_device, swapchain, &swapImageCount, nullptr));
    std::vector<VkImage> images(swapImageCount);
    CheckVk("vkGetSwapchainImagesKHR", vkGetSwapchainImagesKHR(m_device, swapchain, &swapImageCount, images.data()));

    views.resize(swapImageCount);
    for (u32 i = 0; i < swapImageCount; ++i) {
        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = images[i];
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = chosen.format;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        CheckVk("vkCreateImageView", vkCreateImageView(m_device, &vci, nullptr, &views[i]));
    }

    VkSemaphoreCreateInfo semi{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    CheckVk("vkCreateSemaphore", vkCreateSemaphore(m_device, &semi, nullptr, &acquireSemaphore));
    VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    CheckVk("vkCreateFence", vkCreateFence(m_device, &fenceInfo, nullptr, &fence));

    acquireResult = vkAcquireNextImageKHR(m_device, swapchain, UINT64_MAX, acquireSemaphore,
                                          VK_NULL_HANDLE, &acquireIndex);
    if (acquireResult != VK_SUCCESS && acquireResult != VK_TIMEOUT) {
        return fail("vkAcquireNextImageKHR failed: " + std::to_string(static_cast<int>(acquireResult)));
    }
    const bool acquired = acquireResult == VK_SUCCESS;
    const u32 index = acquired ? acquireIndex : 0u;

    // Host-visible readback buffer sized to the swapchain extent.
    const VkDeviceSize pixelBytes = 4;
    const VkDeviceSize bufferSize = static_cast<VkDeviceSize>(extent.width) * extent.height * pixelBytes;
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = bufferSize;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    CheckVk("vkCreateBuffer", vkCreateBuffer(m_device, &bci, nullptr, &readbackBuffer));
    VkMemoryRequirements memReq{};
    vkGetBufferMemoryRequirements(m_device, readbackBuffer, &memReq);
    AllocateMemory(this, memReq,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0,
                   readbackMemory);
    CheckVk("vkBindBufferMemory", vkBindBufferMemory(m_device, readbackBuffer, readbackMemory, 0));

    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = m_commandPool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    CheckVk("vkAllocateCommandBuffers", vkAllocateCommandBuffers(m_device, &cbai, &cmd));

    VkCommandBufferBeginInfo cbb{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                 VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
    CheckVk("vkBeginCommandBuffer", vkBeginCommandBuffer(cmd, &cbb));
    const VkImageSubresourceRange colorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

    // One command buffer, one submit: UNDEFINED -> TRANSFER_DST_OPTIMAL,
    // clear, -> TRANSFER_SRC_OPTIMAL, copy back to the host buffer, then
    // (acquire path) -> PRESENT_SRC_KHR. The readback MUST be recorded
    // before the present transition: llvmpipe returns undefined contents
    // when a presented swapchain image is copied after vkQueuePresentKHR,
    // and its readback path also crashes on a PRESENT_SRC image.
    VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.image = images[index];
    toDst.subresourceRange = colorRange;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                         0, nullptr, 0, nullptr, 1, &toDst);
    const float clearColor[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    vkCmdClearColorImage(cmd, images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         reinterpret_cast<const VkClearColorValue*>(clearColor), 1, &colorRange);
    VkImageMemoryBarrier toSrc{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toSrc.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toSrc.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSrc.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.image = images[index];
    toSrc.subresourceRange = colorRange;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                         0, nullptr, 0, nullptr, 1, &toSrc);
    VkBufferImageCopy copyRegion{};
    copyRegion.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copyRegion.imageExtent = {extent.width, extent.height, 1};
    vkCmdCopyImageToBuffer(cmd, images[index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           readbackBuffer, 1, &copyRegion);
    if (acquired) {
        // Demonstrate the full acquire->clear->present round-trip on one image.
        VkImageMemoryBarrier toPresent{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toPresent.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toPresent.dstAccessMask = 0;  // the presentation engine reads implicitly
        toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        toPresent.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toPresent.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toPresent.image = images[index];
        toPresent.subresourceRange = colorRange;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &toPresent);
    }
    CheckVk("vkEndCommandBuffer", vkEndCommandBuffer(cmd));

    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    const VkPipelineStageFlags waitStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (acquired) {
        submit.waitSemaphoreCount = 1;
        submit.pWaitSemaphores = &acquireSemaphore;
        // pWaitDstStageMask must have one entry per wait semaphore; a null
        // pointer segfaults llvmpipe inside vkQueueSubmit.
        submit.pWaitDstStageMask = &waitStageMask;
    }
    CheckVk("vkQueueSubmit", vkQueueSubmit(m_queue, 1, &submit, fence));
    CheckVk("vkWaitForFences", vkWaitForFences(m_device, 1, &fence, VK_TRUE, UINT64_MAX));

    void* mapped = nullptr;
    CheckVk("vkMapMemory", vkMapMemory(m_device, readbackMemory, 0, bufferSize, 0, &mapped));
    outRgba->assign(static_cast<const u8*>(mapped),
                    static_cast<const u8*>(mapped) + bufferSize);
    vkUnmapMemory(m_device, readbackMemory);

    if (acquired) {
        const u32 presentIndex = index;
        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.swapchainCount = 1;
        present.pSwapchains = &swapchain;
        present.pImageIndices = &presentIndex;
        const VkResult pr = vkQueuePresentKHR(m_queue, &present);
        if (pr != VK_SUCCESS) return fail("vkQueuePresentKHR failed: " + std::to_string(static_cast<int>(pr)));
        presented = true;
    }
    return true;
}
#endif // BS_RENDERER_WINDOWING

} // namespace

std::shared_ptr<IDevice> CreateVulkanDevice() {
    try {
        return std::make_shared<VulkanDevice>();
    } catch (const std::exception& e) {
        fprintf(stderr, "banal/renderer: VulkanDevice constructor failed: %s\n", e.what());
        return nullptr;
    } catch (...) {
        fprintf(stderr, "banal/renderer: VulkanDevice constructor failed (unknown exception)\n");
        return nullptr;
    }
}

VulkanHandles GetVulkanHandles(IDevice& device) {
    auto* vulkan = dynamic_cast<VulkanDevice*>(&device);
    if (vulkan == nullptr) return VulkanHandles{};
    return VulkanHandles{
        vulkan->GetInstance(),
        vulkan->GetPhysicalDevice(),
        vulkan->GetVkDevice(),
        vulkan->GetQueue(),
        vulkan->GetCommandPool(),
        vulkan->GetSurface(),
        vulkan->GetQueueFamily(),
    };
}

#ifdef BS_RENDERER_WINDOWING
bool RunHeadlessSwapchainSmoke(IDevice& device, u32 width, u32 height,
                               std::vector<u8>* outRgba, std::string* outError) {
    auto* vulkan = dynamic_cast<VulkanDevice*>(&device);
    if (vulkan == nullptr) {
        if (outError != nullptr) *outError = "device is not the Vulkan backend";
        return false;
    }
    try {
        return vulkan->HeadlessSwapchainSmoke(width, height, outRgba, outError);
    } catch (const std::exception& e) {
        if (outError != nullptr) *outError = e.what();
        return false;
    }
}
#endif

} // namespace banal::rhi

#endif // BS_RENDERER_HAS_VULKAN
