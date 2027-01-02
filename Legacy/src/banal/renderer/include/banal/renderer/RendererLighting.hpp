#pragma once
// banal/rhi/RendererLighting.hpp — M12 full lighting stack (spec 06).
//
// The lighting milestone extends the fixed pass list behind the existing passes:
// a directional-light shadow depth pass (PCF-sampled by the main pass), a
// forward+-style multi-light PBR main pass (Cook-Torrance BRDF, point +
// directional lights through a storage light buffer), a half-res-free GTAO pass,
// and an HDR composite pass (analytic-sky IBL split-sum approximation, GTAO
// ambient occlusion, ACES tonemap + simple bloom). All shaders stay on the
// runtime GLSL -> SPIR-V compile path; nothing here links against Vulkan.
//
// The lighting pass list is opt-in: RendererConfig::lighting selects it in
// Renderer::RenderScene, so the default three-pass list (and every existing
// golden) is untouched.
#include <banal/core/Base.hpp>
#include <banal/renderer/RendererPass.hpp>
#include <string>
#include <vector>

namespace banal::rhi {

// ---------------------------------------------------------------- lights

enum class LightType {
    Directional = 0,
    Point = 1,
};

// A scene light. Directional lights shine along `direction` (from the light
// toward the scene); point lights radiate from `position` within `range`.
struct Light {
    LightType type = LightType::Directional;
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 direction{0.0f, 0.0f, -1.0f};
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    f32 intensity = 1.0f;
    f32 range = 0.0f;  // point lights only; 0 disables attenuation
};

// The SSBO layout the PBR fragment shader reads (16-byte header, then one
// 48-byte record per light):
//   offset 0  : u32 count, u32 pad0, u32 pad1, u32 pad2
//   offset 16 : per light — posType (xyz = position/direction, w = type),
//               dirIntensity (xyz = direction, w = intensity),
//               colorRange (rgb = color, w = range).
constexpr u32 kLightHeaderBytes = 16;
constexpr u32 kLightRecordBytes = 48;
// The scene uniform block and shader hold exactly this many light records;
// PackLightBuffer clamps longer lists to the first kMaxLights (the shader
// only ever shades with these), so buffer sizes can never be exceeded.
constexpr u32 kMaxLights = 8;

// Pack lights into the light-buffer byte layout above.
std::vector<u8> PackLightBuffer(const std::vector<Light>& lights);

// ---------------------------------------------------------------- matrices

// Column-major 4x4 matrix (matches the GLSL mat4 layout pushed as push
// constants). Small enough to live in the renderer without pulling in a math
// library.
struct Mat4 {
    f32 m[16] = {};

    static Mat4 Identity();
    static Mat4 Ortho(f32 left, f32 right, f32 bottom, f32 top, f32 nearZ, f32 farZ);
    static Mat4 LookAt(const Vec3& eye, const Vec3& center, const Vec3& up);
    Mat4 Multiply(const Mat4& o) const;
    Vec4 TransformPoint(const Vec4& p) const;
};

// Build the shadow light's view-projection matrix: an orthographic projection
// centred on the origin covering `orthoSize`, placed `farZ` back along the sun
// direction. Deterministic — the golden scenes depend on it.
Mat4 MakeLightViewProj(const Vec3& sunDirection, f32 orthoSize, f32 nearZ, f32 farZ);

// The per-frame uniform block every lighting pass binds at descriptor binding
// 1 (std430). It carries the light records in the layout above, plus the two
// projections and the camera frame parameters the depth-based passes need:
//   offset   0 : light header + records (PackLightBuffer)
//   offset 400 : mat4 uViewProj       (world -> clip, camera)
//   offset 464 : mat4 uLightViewProj  (world -> clip, sun)
//   offset 528 : vec4 uCamera         (ortho half size, near, far, texel size)
//   offset 544 : vec4 uViewDir        (world-space direction towards camera)
constexpr u32 kSceneBufferBytes = 1024;
constexpr u32 kSceneViewProjOffset = 400;
constexpr u32 kSceneLightViewProjOffset = 464;
constexpr u32 kSceneCameraOffset = 528;
constexpr u32 kSceneViewDirOffset = 544;

std::vector<u8> PackSceneBuffer(const std::vector<Light>& lights, const Mat4& viewProj,
                                const Mat4& lightViewProj, const Vec4& camera,
                                const Vec4& viewDir);


// ------------------------------------------------------------- camera / sun
// The lighting stack renders with one fixed camera — an orthographic
// axonometric frame, so goldens stay deterministic — and frames the sun with a
// fixed orthographic shadow volume. The renderer builds both from these; the
// golden tests measure the rendered image with them too.
constexpr Vec3 kLightingSunDirection{0.45f, -1.0f, 0.30f};
constexpr f32 kLightingSunOrthoSize = 6.0f;
constexpr f32 kLightingSunNear = 2.0f;
constexpr f32 kLightingSunFar = 12.0f;

constexpr Vec3 kLightingCameraEye{3.6f, 3.4f, 5.2f};
constexpr Vec3 kLightingCameraCenter{0.0f, 0.45f, 0.0f};
constexpr f32 kLightingCameraOrthoSize = 3.4f;
constexpr f32 kLightingCameraNear = 0.5f;
constexpr f32 kLightingCameraFar = 40.0f;

// Camera view-projection built from the constants above (world -> clip).
Mat4 MakeCameraViewProj();

// ---------------------------------------------------------------- pass list

// The fixed pass names the lighting stack appends behind the default three
// passes (DepthNormalPrepass, ForwardPlus, PostHDR).
extern const char* const kShadowDepthPassName;    // "ShadowDepth"
extern const char* const kLightingMainPassName;   // "LightingMain"
extern const char* const kGTAOPassName;           // "GTAO"
extern const char* const kCompositeHDRPassName;   // "CompositeHDR"

// The full lighting pass list: the default three passes followed by the four
// M12 passes. Views are null here; the renderer/test binds concrete targets
// per frame exactly like the default list.
const PassList& GetLightingPassList();

// ---------------------------------------------------------------- shaders

// GLSL sources for the M12 passes. They are assets: compiled to SPIR-V at
// runtime by the ShaderCompiler like every other shader in the engine.
//
// Push-constant layouts (all pipelines use a 96-byte range; the material
// descriptor stays at offset 0, per-pass parameters live at offset 32):
//   PBR fragment        : albedo vec4 @0, (metallic, roughness, ao, pad) @16
//   GTAO fragment       : pass params (radius texels, strength) @32
//   composite fragment  : pass params (bloom strength, exposure) @32
// Matrices are NOT push constants: they come from the scene block below.
std::string SceneBlockGLSL();
std::string ShadowDepthVertexGLSL();
const char* ShadowDepthFragmentGLSL();
std::string LightingMainVertexGLSL();
std::string LightingMainFragmentGLSL();
const char* GTAOVertexGLSL();
std::string GTAOFragmentGLSL();
const char* CompositeVertexGLSL();
const char* CompositeFragmentGLSL();

// Every shader of the lighting stack, named and sourced, ready to compile.
struct LightingShaders {
    Shader shadowVertex;
    Shader shadowFragment;
    Shader mainVertex;
    Shader mainFragment;
    Shader gtaoVertex;
    Shader gtaoFragment;
    Shader compositeVertex;
    Shader compositeFragment;
};

// Build the LightingShaders set (sources filled; compile with Shader::Compile).
LightingShaders MakeLightingShaders();

} // namespace banal::rhi