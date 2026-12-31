#pragma once
// banal/rhi/RendererDevice.hpp — device factory interface (NVRHI IDevice).
// Spec 06. The device creates resources, views and command buffers. CreateNullDevice()
// returns the headless backend; a Vulkan backend would implement the same interface.
#include <banal/renderer/RendererResource.hpp>
#include <banal/renderer/RendererCommandBuffer.hpp>
#include <memory>

namespace banal::rhi {

class IDevice {
public:
    virtual ~IDevice() = default;
    virtual const char* GetName() const = 0;

    virtual std::shared_ptr<IResource> CreateResource(const ResourceDesc& desc) = 0;
    virtual std::shared_ptr<IResourceView> CreateView(const ResourceViewDesc& desc) = 0;
    virtual std::shared_ptr<ICommandBuffer> CreateCommandBuffer() = 0;
};

// Headless backend: no Vulkan, no GPU. Resources are CPU buffers; clears fill the
// buffer so the framebuffer can be read back and golden-compared.
std::shared_ptr<IDevice> CreateNullDevice();

// Real backend: compiled only when the renderer is configured with BS_RENDERER_VULKAN.
// It creates an offscreen VkDevice (no swapchain) and reads render targets back through
// a host-visible staging buffer.
#ifdef BS_RENDERER_HAS_VULKAN
std::shared_ptr<IDevice> CreateVulkanDevice();
#endif

} // namespace banal::rhi
