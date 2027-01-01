#pragma once
// banal/rhi/RendererBase.hpp — rendering backend-agnostic primitives.
// Spec 06 (Renderer: NVRHI-style abstraction over Vulkan). These types mirror the
// small surface of NVRHI the engine needs: resource formats, view kinds, resource
// states and the descriptors that describe them. Everything here is header-only so
// the backend layer (RendererNull) and the renderer both see one definition.
#include <banal/core/Base.hpp>

namespace banal::rhi {

// Pixel formats. Only the handful the scaffold touches; a real backend maps each
// to a Vulkan format. Byte width drives the null backend's CPU readback buffer.
enum class Format {
    Unknown = 0,
    RGBA8_UNORM,   // colour render target / screenshot
    BGRA8_UNORM,   // screenshot (DXGI order)
    RG8_UNORM,     // depth-normal prepass
    R32_FLOAT,     // depth / shadow map (written as a colour attachment)
    R8_UNORM,      // single-channel (emission / AO)
    RGBA16F,       // HDR colour target (M12 lighting stack)
    D32_FLOAT,     // depth attachment / shadow map (real D32S depth aspect)
};

inline u32 FormatBytesPerPixel(Format f) {
    switch (f) {
        case Format::RGBA8_UNORM:
        case Format::BGRA8_UNORM:
        case Format::R32_FLOAT:
            return 4;
        case Format::RG8_UNORM:
            return 2;
        case Format::R8_UNORM:
            return 1;
        case Format::RGBA16F:
            return 8;
        case Format::D32_FLOAT:
            return 4;
        default:
            return 0;
    }
}

inline const char* FormatName(Format f) {
    switch (f) {
        case Format::RGBA8_UNORM: return "RGBA8_UNORM";
        case Format::BGRA8_UNORM: return "BGRA8_UNORM";
        case Format::RG8_UNORM:   return "RG8_UNORM";
        case Format::R32_FLOAT:   return "R32_FLOAT";
        case Format::R8_UNORM:    return "R8_UNORM";
        case Format::RGBA16F:     return "RGBA16F";
        case Format::D32_FLOAT:   return "D32_FLOAT";
        default:                  return "Unknown";
    }
}

enum class ResourceViewType {
    ShaderResource,   // SRV
    UnorderedAccess,  // UAV
    RenderTarget,     // RTV
    DepthStencil,     // DSV
};

inline const char* ViewTypeName(ResourceViewType t) {
    switch (t) {
        case ResourceViewType::ShaderResource: return "SRV";
        case ResourceViewType::UnorderedAccess: return "UAV";
        case ResourceViewType::RenderTarget: return "RTV";
        case ResourceViewType::DepthStencil: return "DSV";
    }
    return "?";
}

enum class ResourceType {
    Buffer,
    Texture,
};

// Pipeline resource states tracked by the backend for barrier validation.
enum class ResourceState {
    General,
    RenderTarget,
    DepthWrite,
    ShaderRead,
    ComputeRead,
    ComputeWrite,
    CopySource,
    CopyDest,
};

inline const char* StateName(ResourceState s) {
    switch (s) {
        case ResourceState::General:       return "General";
        case ResourceState::RenderTarget:  return "RenderTarget";
        case ResourceState::DepthWrite:    return "DepthWrite";
        case ResourceState::ShaderRead:    return "ShaderRead";
        case ResourceState::ComputeRead:   return "ComputeRead";
        case ResourceState::ComputeWrite:  return "ComputeWrite";
        case ResourceState::CopySource:    return "CopySource";
        case ResourceState::CopyDest:      return "CopyDest";
    }
    return "?";
}

using ResourceId = u32;
constexpr ResourceId kInvalidResourceId = 0xFFFFFFFFu;

struct ResourceDesc {
    ResourceType type = ResourceType::Texture;
    Format format = Format::Unknown;
    u32 width = 0;
    u32 height = 1;
    u32 depth = 1;
    u32 mipCount = 1;
    u32 arraySize = 1;
    u32 sampleCount = 1;
    u64 bufferSize = 0;   // valid when type == Buffer
    bool cpuAccessible = false;  // null backend keeps a CPU-visible copy
};

struct ResourceViewDesc {
    ResourceViewType type = ResourceViewType::ShaderResource;
    Format format = Format::Unknown;
    ResourceId resource = kInvalidResourceId;
    u32 mipFirst = 0;
    u32 mipLast = 0;
    u32 arrayFirst = 0;
    u32 arrayLast = 0;
};

} // namespace banal::rhi
