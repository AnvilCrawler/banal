// banal/rhi/RendererVulkan.cpp — real Vulkan backend for the renderer abstraction.
// Spec 06 (M4). Offscreen Vulkan device with shader compilation, graphics pipeline,
// mesh/material submission, and real draw execution through the public IDevice
// interface. Targets headless Lavapipe (llvmpipe) validation.
#include <banal/renderer/RendererDevice.hpp>
#include <banal/renderer/RendererContent.hpp>
#include <banal/renderer/ShaderCompiler.hpp>

#ifdef BS_RENDERER_HAS_VULKAN
#include <vulkan/vulkan.h>

#include <cmath>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace banal::rhi {
namespace {

// GLSL sources for the known test scene: a single shaded triangle. The fragment
// shader reads the material albedo from a push constant and shades with a fixed
// light direction. The null backend mirrors this exact math.
const char* kVertexShaderSource =
    "#version 450\n"
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec3 aNormal;\n"
    "layout(location = 0) out vec3 vNormal;\n"
    "void main() {\n"
    "    gl_Position = vec4(aPos, 1.0);\n"
    "    vNormal = aNormal;\n"
    "}\n";

const char* kFragmentShaderSource =
    "#version 450\n"
    "layout(location = 0) in vec3 vNormal;\n"
    "layout(push_constant) uniform PushMaterial { vec4 albedo; vec4 params; };\n"
    "layout(location = 0) out vec4 outColor;\n"
    "void main() {\n"
    "    vec3 n = normalize(vNormal);\n"
    "    vec3 lightDir = normalize(vec3(0.3, 0.4, 0.9));\n"
    "    float diff = clamp(dot(n, lightDir), 0.0, 1.0);\n"
    "    float light = 0.4 + 0.6 * diff;\n"
    "    outColor = vec4(albedo.rgb * light, albedo.a);\n"
    "}\n";

// Push-constant block size: albedo (vec4) + params (vec4) = 32 bytes.
constexpr u32 kPushConstantSize = 32;

VkFormat ToVkFormat(Format format) {
    switch (format) {
        case Format::RGBA8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
        case Format::BGRA8_UNORM: return VK_FORMAT_B8G8R8A8_UNORM;
        case Format::RG8_UNORM: return VK_FORMAT_R8G8_UNORM;
        case Format::R32_FLOAT: return VK_FORMAT_R32_SFLOAT;
        case Format::R8_UNORM: return VK_FORMAT_R8_UNORM;
        default: return VK_FORMAT_UNDEFINED;
    }
}

VkImageAspectFlags AspectFor(const ResourceDesc& desc) {
    return desc.format == Format::R32_FLOAT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

VkPrimitiveTopology ToVkTopology(PrimitiveTopology t) {
    switch (t) {
        case PrimitiveTopology::TriangleList: return VK_TOPOLOGY_TRIANGLE_LIST;
        case PrimitiveTopology::TriangleStrip: return VK_TOPOLOGY_TRIANGLE_STRIP;
        case PrimitiveTopology::PointList: return VK_TOPOLOGY_POINT_LIST;
        case PrimitiveTopology::LineList: return VK_TOPOLOGY_LINE_LIST;
        case PrimitiveTopology::LineStrip: return VK_TOPOLOGY_LINE_STRIP;
        default: return VK_TOPOLOGY_TRIANGLE_LIST;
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

// ---------------------------------------------------------------- VulkanBuffer

class VulkanBuffer final : public IBuffer {
public:
    VulkanBuffer(VulkanDevice* device, const void* data, u64 size);
    ~VulkanBuffer() override;

    u32 GetId() const override { return m_id; }
    const void* GetData() const override { return m_mapped; }
    u64 GetSize() const override { return m_size; }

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
    info.size = size;
    info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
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
    VulkanPipeline(VulkanDevice* device, VkGraphicsPipeline pipe, VkPipelineLayout layout, PipelineDesc desc);
    ~VulkanPipeline() override;

    const PipelineDesc& GetDesc() const override { return m_desc; }
    VkGraphicsPipeline GetPipe() const { return m_pipe; }
    VkPipelineLayout GetLayout() const { return m_layout; }
    const std::vector<u8>& MaterialBytes() const { return m_packedMaterial; }

private:
    VulkanDevice* m_device;
    VkGraphicsPipeline m_pipe = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    PipelineDesc m_desc;
    std::vector<u8> m_packedMaterial;
};

VulkanPipeline::VulkanPipeline(VulkanDevice* device, VkGraphicsPipeline pipe, VkPipelineLayout layout, PipelineDesc desc)
    : m_device(device), m_pipe(pipe), m_layout(layout), m_desc(std::move(desc)) {
    m_desc.material.packed = PackMaterialDescriptor(m_desc.material);
    m_packedMaterial = m_desc.material.packed;
}

VulkanPipeline::~VulkanPipeline() {
    if (m_device == nullptr || m_device->GetVkDevice() == VK_NULL_HANDLE) return;
    if (m_pipe != VK_NULL_HANDLE) vkDestroyGraphicsPipeline(m_device->GetVkDevice(), m_pipe, nullptr, nullptr);
    if (m_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(m_device->GetVkDevice(), m_layout, nullptr);
}

// ---------------------------------------------------------------- VulkanCommandBuffer

class VulkanCommandBuffer final : public ICommandBuffer {
public:
    explicit VulkanCommandBuffer(VulkanDevice* device);
    ~VulkanCommandBuffer() override;

    void Begin() override;
    void End() override;
    void Transition(IResource* resource, ResourceState, ResourceState target) override;
    void ClearRenderTarget(IResourceView* view, const Color& color) override;
    void ClearDepthStencil(IResourceView* view, f32 depth, u32 stencil) override;
    void SetViewport(f32 x, f32 y, f32 width, f32 height, f32 minDepth, f32 maxDepth) override;
    void SetScissor(i32 x, i32 y, u32 width, u32 height) override;

    void SetPipeline(IPipeline* pipeline) override;
    void BindVertexBuffer(u32 slot, IBuffer* buffer, u32 stride, u32 offset) override;
    void BindIndexBuffer(IBuffer* buffer, IndexFormat format, u32 offset) override;
    void SetPrimitiveTopology(PrimitiveTopology topology) override;

    void Draw(u32 vertexCount, u32 instanceCount) override;
    void DrawIndexed(u32 indexCount, u32 instanceCount) override;
    void Dispatch(u32 groupX, u32 groupY, u32 groupZ) override;

private:
    void EnsureRecording();
    void EnsureRenderPass();

    VulkanDevice* m_device;
    VkCommandBuffer m_cmd = VK_NULL_HANDLE;
    VkCommandPool m_cmdPool = VK_NULL_HANDLE;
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

    // Render-pass + readback bookkeeping.
    VulkanResource* m_currentColorAttachment = nullptr;
    std::vector<VulkanResource*> m_readbackTargets;
    VkRenderPass m_renderPass = VK_NULL_HANDLE;
    VkFramebuffer m_framebuffer = VK_NULL_HANDLE;
    VulkanResource* m_renderPassAttachment = nullptr;
    bool m_renderPassActive = false;
};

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
    if (m_bad) return;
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
    m_currentColorAttachment = nullptr;
    m_readbackTargets.clear();
    m_renderPass = VK_NULL_HANDLE;
    m_framebuffer = VK_NULL_HANDLE;
    m_renderPassAttachment = nullptr;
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
    VkScissorRect sc{{x, y}, {width, height}};
    vkCmdSetScissor(m_cmd, 0, 1, &sc);
    ++m_scissors;
}

void VulkanCommandBuffer::SetPipeline(IPipeline* pipeline) {
    m_pipeline = static_cast<VulkanPipeline*>(pipeline);
}

void VulkanCommandBuffer::BindVertexBuffer(u32 slot, IBuffer* buffer, u32 stride, u32 offset) {
    if (m_bad) return;
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;
    VulkanBuffer* vb = static_cast<VulkanBuffer*>(buffer);
    VkBuffer b = vb ? vb->buffer : VK_NULL_HANDLE;
    VkDeviceSize offs = offset;
    vkCmdBindVertexBuffers(m_cmd, slot, 1, &b, &offs);
    m_vertexBuffer = vb;
}

void VulkanCommandBuffer::BindIndexBuffer(IBuffer* buffer, IndexFormat format, u32 offset) {
    if (m_bad) return;
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;
    VulkanBuffer* ib = static_cast<VulkanBuffer*>(buffer);
    VkBuffer b = ib ? ib->buffer : VK_NULL_HANDLE;
    VkDeviceSize offs = offset;
    vkCmdBindIndexBuffers(m_cmd, 0, 1, &b, ToVkIndexType(format), &offs);
    m_indexBuffer = ib;
    m_indexFormat = format;
}

void VulkanCommandBuffer::SetPrimitiveTopology(PrimitiveTopology topology) {
    m_topology = topology;
}

void VulkanCommandBuffer::Draw(u32 vertexCount, u32 instanceCount) {
    if (m_bad || m_pipeline == nullptr || m_currentColorAttachment == nullptr) return;
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;
    EnsureRenderPass();
    vkCmdBindPipeline(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->GetPipe());
    if (m_vertexBuffer != nullptr) {
        VkBuffer vb = m_vertexBuffer->buffer;
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(m_cmd, 0, 1, &vb, &offset);
    }
    if (m_indexBuffer != nullptr && m_indexFormat != IndexFormat::None) {
        VkBuffer ib = m_indexBuffer->buffer;
        VkDeviceSize offset = 0;
        vkCmdBindIndexBuffers(m_cmd, 0, 1, &ib, ToVkIndexType(m_indexFormat), &offset);
    }
    const std::vector<u8>& mat = m_pipeline->MaterialBytes();
    vkCmdPushConstants(m_cmd, m_pipeline->GetLayout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, mat.size(), mat.data());
    vkCmdDraw(m_cmd, vertexCount, instanceCount, 0, 0);
    m_draws += instanceCount;
    ++m_drawCount;
}

void VulkanCommandBuffer::DrawIndexed(u32 indexCount, u32 instanceCount) {
    if (m_bad || m_pipeline == nullptr || m_currentColorAttachment == nullptr) return;
    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;
    EnsureRenderPass();
    vkCmdBindPipeline(m_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline->GetPipe());
    if (m_vertexBuffer != nullptr) {
        VkBuffer vb = m_vertexBuffer->buffer;
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(m_cmd, 0, 1, &vb, &offset);
    }
    if (m_indexBuffer != nullptr && m_indexFormat != IndexFormat::None) {
        VkBuffer ib = m_indexBuffer->buffer;
        VkDeviceSize offset = 0;
        vkCmdBindIndexBuffers(m_cmd, 0, 1, &ib, ToVkIndexType(m_indexFormat), &offset);
    }
    const std::vector<u8>& mat = m_pipeline->MaterialBytes();
    vkCmdPushConstants(m_cmd, m_pipeline->GetLayout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, mat.size(), mat.data());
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
    if (m_renderPassActive) return;
    VulkanResource* att = m_currentColorAttachment;
    VkFormat fmt = ToVkFormat(att->desc.format);
    VkRenderPass rp = m_device->GetRenderPass(fmt);
    if (m_renderPass != rp || m_renderPassAttachment != att) {
        if (m_renderPass != VK_NULL_HANDLE) vkDestroyRenderPass(m_device->GetVkDevice(), m_renderPass, nullptr);
        if (m_framebuffer != VK_NULL_HANDLE) vkDestroyFramebuffer(m_device->GetVkDevice(), m_framebuffer, nullptr);
        m_renderPass = rp;
        VkFramebufferCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = rp;
        fci.width = att->desc.width > 0 ? att->desc.width : 1u;
        fci.height = att->desc.height > 0 ? att->desc.height : 1u;
        fci.layers = att->GetArrayLayers();
        VkImageView views[1] = {att->GetView()};
        fci.viewCount = 1;
        fci.views = views;
        CheckVk("vkCreateFramebuffer", vkCreateFramebuffer(m_device->GetVkDevice(), &fci, nullptr, &m_framebuffer));
        m_renderPassAttachment = att;
    }
    VkRenderPassBeginInfo bbi{};
    bbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    bbi.renderPass = m_renderPass;
    bbi.framebuffer = m_framebuffer;
    bbi.renderArea.extent = {att->desc.width > 0 ? att->desc.width : 1u, att->desc.height > 0 ? att->desc.height : 1u};
    bbi.renderArea.offset = {0, 0};
    bbi.clearValueCount = 1;
    VkClearValue cv{};
    cv.color.floatValue[0] = 0.0f;
    cv.color.floatValue[1] = 0.0f;
    cv.color.floatValue[2] = 0.0f;
    cv.color.floatValue[3] = 1.0f;
    bbi.clearValues = &cv;
    vkBeginRenderPass(m_cmd, &bbi, VK_SUBPASS_CONTENTS_INLINE, VK_FLAGS_NONE);
    m_renderPassActive = true;
}

void VulkanCommandBuffer::ClearRenderTarget(IResourceView* view, const Color& color) {
    if (m_bad || view == nullptr) return;
    auto* vkView = dynamic_cast<VulkanResourceView*>(view);
    if (vkView == nullptr) return;
    auto* resource = dynamic_cast<VulkanResource*>(vkView->GetResource());
    if (resource == nullptr || resource->GetImage() == VK_NULL_HANDLE) return;

    EnsureRecording();
    if (m_cmd == VK_NULL_HANDLE) return;

    m_currentColorAttachment = resource;
    m_readbackTargets.push_back(resource);

    resource->TransitionTo(m_cmd, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0,
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    const VkImageLayout colorLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    resource->SetLayout(colorLayout);

    const ResourceDesc& desc = resource->GetDesc();
    const VkImageAspectFlags aspect = AspectFor(desc);
    const VkImageSubresourceRange range{aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    if (aspect == VK_IMAGE_ASPECT_COLOR_BIT) {
        const VkClearColorValue value{{color.r, color.g, color.b, color.a}};
        vkCmdClearColorImage(m_cmd, resource->GetImage(), colorLayout, &value, 1, &range);
    } else {
        const VkClearDepthStencilValue value{color.r, 0u};
        vkCmdClearDepthStencilImage(m_cmd, resource->GetImage(), colorLayout, &value, 1, &range);
    }
    // Leave the attachment in COLOR_ATTACHMENT_OPTIMAL so a subsequent draw can use it.
}

void VulkanCommandBuffer::ClearDepthStencil(IResourceView*, f32, u32) {
    // Depth/stencil is not used by the M4 test scene.
}

void VulkanCommandBuffer::End() {
    if (m_cmd == VK_NULL_HANDLE || m_bad) return;

    if (m_renderPassActive) {
        vkEndRenderPass(m_cmd);
        m_renderPassActive = false;
        if (m_renderPassAttachment != nullptr) {
            m_renderPassAttachment->SetLayout(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        }
    }

    // Copy readback targets to host-visible staging buffers.
    for (VulkanResource* att : m_readbackTargets) {
        if (att == nullptr || att->GetReadbackBuffer() == VK_NULL_HANDLE) continue;
        att->TransitionTo(m_cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        const ResourceDesc& d = att->GetDesc();
        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = 0;
        region.imageSubresource.arrayLayer = 0;
        region.imageExtent = {d.width > 0 ? d.width : 1u, d.height > 0 ? d.height : 1u, 1};
        vkCmdCopyImageToBuffer(m_cmd, att->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               att->GetReadbackBuffer(), 1, &region);
    }

    vkEndCommandBuffer(m_cmd);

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

// ---------------------------------------------------------------- VulkanDevice

class VulkanDevice final : public IDevice {
public:
    VulkanDevice();
    ~VulkanDevice() override;

    const char* GetName() const override { return "Vulkan (offscreen)"; }

    std::shared_ptr<IResource> CreateResource(const ResourceDesc& desc) override;
    std::shared_ptr<IResourceView> CreateView(const ResourceViewDesc& desc) override;
    std::shared_ptr<ICommandBuffer> CreateCommandBuffer() override;
    std::shared_ptr<IBuffer> CreateBuffer(const void* data, u64 size) override;
    std::shared_ptr<IPipeline> CreateGraphicsPipeline(const PipelineDesc& desc) override;

    VkRenderPass GetRenderPass(VkFormat format);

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
    std::unordered_map<VkFormat, VkRenderPass> m_renderPasses;
};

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
    info.imageType = VK_IMAGE_TYPE_2D;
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

VkRenderPass VulkanDevice::GetRenderPass(VkFormat format) {
    auto it = m_renderPasses.find(format);
    if (it != m_renderPasses.end()) return it->second;
    VkAttachmentDescription desc{};
    desc.format = format;
    desc.samples = VK_SAMPLE_COUNT_1_BIT;
    desc.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    desc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    desc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    desc.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    desc.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    desc.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkAttachmentReference ref{};
    ref.attachment = 0;
    ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.colorAttachments = &ref;
    VkSubpassDependency dep{};
    dep.srcSubpass = 0;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.srcAccessMask = 0;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
    VkRenderPassCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ci.attachmentCount = 1;
    ci.attachments = &desc;
    ci.subpassCount = 1;
    ci.subpasses = &sub;
    ci.dependencyCount = 1;
    ci.dependencies = &dep;
    VkRenderPass rp = VK_NULL_HANDLE;
    CheckVk("vkCreateRenderPass", vkCreateRenderPass(m_device, &ci, nullptr, &rp));
    m_renderPasses[format] = rp;
    return rp;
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
    for (auto& rp : m_renderPasses) {
        if (rp.first != VK_FORMAT_UNDEFINED) vkDestroyRenderPass(m_device, rp.second, nullptr);
    }
    m_renderPasses.clear();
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

    auto result = std::make_shared<VulkanResourceView>(desc.type, desc.resource, resource, view);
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

std::shared_ptr<IPipeline> VulkanDevice::CreateGraphicsPipeline(const PipelineDesc& desc) {
    VkDevice dev = m_device;

    // Compile shaders to SPIR-V if not already compiled.
    std::vector<u32> vsSpirv, fsSpirv;
    std::string err;
    if (desc.vertexShader != nullptr && desc.vertexShader->spirv.empty()) {
        std::optional<CompiledShader> cs = CompileGLSLToSPIRV(Shader::Stage::Vertex, desc.vertexShader->name, desc.vertexShader->source, &err);
        if (!cs) throw std::runtime_error("vertex shader compile failed: " + err);
        vsSpirv = cs->spirv;
    } else if (desc.vertexShader != nullptr) {
        vsSpirv = desc.vertexShader->spirv;
    }
    if (desc.fragmentShader != nullptr && desc.fragmentShader->spirv.empty()) {
        std::optional<CompiledShader> cs = CompileGLSLToSPIRV(Shader::Stage::Fragment, desc.fragmentShader->name, desc.fragmentShader->source, &err);
        if (!cs) throw std::runtime_error("fragment shader compile failed: " + err);
        fsSpirv = cs->spirv;
    } else if (desc.fragmentShader != nullptr) {
        fsSpirv = desc.fragmentShader->spirv;
    }

    VkShaderModule vsModule = CreateShaderModule(dev, vsSpirv);
    VkShaderModule fsModule = CreateShaderModule(dev, fsSpirv);

    VkVertexInputBindingDescription binding{};
    binding.slot = 0;
    binding.stride = sizeof(Vertex);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attr[3];
    attr[0].location = 0;
    attr[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    attr[0].offset = offsetof(Vertex, position);
    attr[0].inputSlot = 0;
    attr[1].location = 1;
    attr[1].format = VK_FORMAT_R32G32B32_SFLOAT;
    attr[1].offset = offsetof(Vertex, normal);
    attr[1].inputSlot = 0;
    attr[2].location = 2;
    attr[2].format = VK_FORMAT_R32G32_SFLOAT;
    attr[2].offset = offsetof(Vertex, uv);
    attr[2].inputSlot = 0;
    VkVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexAttributeDescriptionCount = 3;
    vi.vertexAttributeDescription = attr;
    vi.vertexBindingDescriptionCount = 1;
    vi.vertexBindingDescription = &binding;

    VkInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = ToVkTopology(desc.topology);

    VkViewport vp{0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f};
    VkScissorRect sc{{0, 0}, {1, 1}};
    VkPipelineViewportStateCreateInfo vs2{};
    vs2.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vs2.viewportCount = 1;
    vs2.pViewports = &vp;
    vs2.scissorCount = 1;
    vs2.pScissors = &sc;

    VkPipelineRasterizerStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZER_STATE_CREATE_INFO;
    rs.cullMode = desc.cullTriangle ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.lineWidth = 1.0f;

    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    cba.blendEnable = VK_FALSE;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.attachments = &cba;

    VkDepthStencilStateCreateInfo ds{};
    ds.depthWriteEnabled = desc.depthWrite;
    ds.depthTestEnable = desc.depthFormat != Format::Unknown;

    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = kPushConstantSize;
    VkPipelineLayoutCreateInfo pl{};
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.pushConstantRangeCount = 1;
    pl.pushConstantRanges = &pcr;
    pl.renderPass = GetRenderPass(ToVkFormat(desc.renderTargetFormat));

    VkPipelineShaderStageCreateInfo vsStage{};
    vsStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vsStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vsStage.module = vsModule;
    vsStage.pName = "main";
    VkPipelineShaderStageCreateInfo fsStage{};
    fsStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fsStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fsStage.module = fsModule;
    fsStage.pName = "main";

    VkGraphicsPipelineCreateInfo gp{};
    gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gp.stageCount = 2;
    gp.stages = &vsStage;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vs2;
    gp.pRasterizerState = &rs;
    gp.pColorBlendState = &cb;
    gp.pDepthStencilState = &ds;
    gp.pPipelineLayout = &pl;
    gp.renderPass = pl.renderPass;
    gp.subpass = 0;
    VkGraphicsPipeline pipe = VK_NULL_HANDLE;
    VkGraphicsPipelineCreateInfo gpi[1] = {gp};
    CheckVk("vkCreateGraphicsPipelines", vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, gpi, nullptr, &pipe));

    vkDestroyShaderModule(dev, vsModule, nullptr);
    vkDestroyShaderModule(dev, fsModule, nullptr);

    return std::make_shared<VulkanPipeline>(this, pipe, pl.layout, desc);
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
