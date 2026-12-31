// banal/rhi/RendererWindow.hpp — window abstraction for Vulkan surface creation.
#ifndef BANAL_RENDERER_WINDOW_HPP
#define BANAL_RENDERER_WINDOW_HPP

#include <string>
#include <utility>
#include <banal/core/Base.hpp>

namespace banal::rhi {

struct IWindow {
    virtual ~IWindow() = default;
    virtual std::pair<u32, u32> GetSize() const = 0;
    virtual const std::string& GetTitle() const = 0;
    virtual void* GetPlatformSurfaceHandle() const = 0;
};

class NullWindow : public IWindow {
public:
    NullWindow(u32 width, u32 height, const std::string& title)
        : m_width(width), m_height(height), m_title(title) {}
    std::pair<u32, u32> GetSize() const override { return {m_width, m_height}; }
    const std::string& GetTitle() const override { return m_title; }
    void* GetPlatformSurfaceHandle() const override { return nullptr; }
private:
    u32 m_width;
    u32 m_height;
    std::string m_title;
};

} // namespace banal::rhi

#endif
