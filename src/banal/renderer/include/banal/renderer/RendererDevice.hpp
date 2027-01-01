#pragma once
// banal/rhi/RendererDevice.hpp — device factory interface (NVRHI IDevice).
// Spec 06 (M4). The device creates resources, views, command buffers, and (M4)
// vertex/index buffers + graphics pipelines. CreateNullDevice() returns the
// headless backend; a Vulkan backend implements the same interface and is selected
// behind BS_RENDERER_VULKAN.
#include <banal/renderer/RendererResource.hpp>
#include <banal/renderer/RendererCommandBuffer.hpp>
#include <banal/renderer/RendererContent.hpp>
#include <memory>

namespace banal::rhi {

class IDevice {
public:
    virtual ~IDevice() = default;

    virtual const char* GetName() const = 0;

    // Factories.
    virtual std::shared_ptr<IResource> CreateResource(const ResourceDesc& desc) = 0;
    virtual std::shared_ptr<IResourceView> CreateView(const ResourceViewDesc& desc) = 0;
    virtual std::shared_ptr<ICommandBuffer> CreateCommandBuffer() = 0;

    // M4: vertex/index buffers and graphics pipelines.
    virtual std::shared_ptr<IBuffer> CreateBuffer(const void* data, u64 size) = 0;
    virtual std::shared_ptr<IPipeline> CreateGraphicsPipeline(const PipelineDesc& desc) = 0;
};

// Headless backend: no Vulkan, no GPU. Resources are CPU buffers; clears fill the
// buffer so the framebuffer can be read back and golden-compared. Draws rasterize
// on CPU so the whole pipeline runs in ordinary CI.
std::shared_ptr<IDevice> CreateNullDevice();

// Real backend: compiled only when the renderer is configured with BS_RENDERER_VULKAN.
// It creates an offscreen VkDevice (no swapchain), compiles shaders to SPIR-V, builds
// a graphics pipeline, submits a real draw, and reads render targets back through a
// host-visible staging buffer.
#ifdef BS_RENDERER_HAS_VULKAN
std::shared_ptr<IDevice> CreateVulkanDevice();
#endif

// Raw Vulkan handles for external subsystems (e.g. the ImGui Vulkan backend).
// The VulkanDevice already created a working instance/physical-device/device/
// queue/surface for the headless swapchain smoke test; these expose the same
// objects so an external renderer can share them instead of building a second
// device. Returns a zeroed struct for any non-Vulkan device.
#ifdef BS_RENDERER_HAS_VULKAN
#include <vulkan/vulkan.h>

struct VulkanHandles {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;
};
VulkanHandles GetVulkanHandles(IDevice& device);
#endif

} // namespace banal::rhi
