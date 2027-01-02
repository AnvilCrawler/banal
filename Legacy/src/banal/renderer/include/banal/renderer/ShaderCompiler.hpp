// banal/rhi/ShaderCompiler.hpp — GLSL -> SPIR-V compilation (spec 06, M4).
// The renderer compiles vertex/fragment GLSL to SPIR-V at runtime by shelling out
// to a SPIR-V compiler from the Vulkan SDK (glslangValidator or glslc). No SPIR-V
// blobs are checked into the repo: the source is the asset, the compiler is found
// from VULKAN_SDK / PATH. This is backend-agnostic — both the null and Vulkan
// backends consume the same CompiledShader SPIR-V bytes.
#include <banal/renderer/RendererContent.hpp>
#include <optional>
#include <string>
#include <vector>

namespace banal::rhi {

// A shader compiled to SPIR-V. `spirv` holds the SPIR-V module as 32-bit words;
// `source` keeps the GLSL for diagnostics. Backend-agnostic payload.
struct CompiledShader {
    std::string name;
    Shader::Stage stage;
    std::vector<u32> spirv;  // SPIR-V words (little-endian)
    std::string source;
};

// Find a SPIR-V compiler. Checks $VULKAN_SDK/bin then $PATH for glslc /
// glslangValidator. Returns the executable name, or nullptr if none is found.
const char* DetectSPIRVCompiler();

// Compile GLSL source to SPIR-V. Returns nullopt on failure and, if outError is
// non-null, fills it with a diagnostic (compiler not found / compile error).
std::optional<CompiledShader> CompileGLSLToSPIRV(
    Shader::Stage stage, const std::string& name, const std::string& glslSource,
    std::string* outError = nullptr);

} // namespace banal::rhi
