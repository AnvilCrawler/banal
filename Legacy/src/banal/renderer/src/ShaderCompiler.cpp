// banal/rhi/ShaderCompiler.cpp — GLSL -> SPIR-V via glslangValidator / glslc.
#include <banal/renderer/ShaderCompiler.hpp>
#include <banal/renderer/RendererContent.hpp>

#include <banal/core/Asserts.hpp>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace banal::rhi {
namespace {

// Stage -> GLSL source-file extension and glslangValidator `-S` argument.
const char* StageExtension(Shader::Stage stage) {
    switch (stage) {
        case Shader::Stage::Vertex:   return ".vert";
        case Shader::Stage::Fragment: return ".frag";
        case Shader::Stage::Compute:  return ".comp";
    }
    return ".glsl";
}

int CurrentPid() {
#ifdef _WIN32
    return ::_getpid();
#else
    return ::getpid();
#endif
}

// Run a shell command, capturing combined stdout+stderr and the exit code.
bool RunCapture(const std::string& cmd, std::string* outLog) {
    // Redirect stderr into stdout so compiler diagnostics are captured.
    std::string wrapped = cmd + " 2>&1";
#ifdef _WIN32
    // cmd.exe strips the outer quotes of a command that starts with a quote,
    // so the whole command needs one extra pair of double quotes.
    wrapped = "\"" + wrapped + "\"";
    FILE* pipe = _popen(wrapped.c_str(), "r");
#else
    FILE* pipe = popen(wrapped.c_str(), "r");
#endif
    if (pipe == nullptr) return false;
    char buffer[512];
    std::ostringstream ss;
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), pipe)) > 0) {
        ss.write(buffer, static_cast<std::streamsize>(n));
    }
#ifdef _WIN32
    int status = _pclose(pipe);
#else
    int status = pclose(pipe);
#endif
    if (outLog) *outLog = ss.str();
    // pclose returns the exit status; a zero exit code means success.
    return status == 0;
}

std::string TempPath(const std::string& suffix) {
    static unsigned counter = 0;
    ++counter;
    const std::filesystem::path dir = std::filesystem::temp_directory_path();
    return (dir / ("banal_shader_" + std::to_string(CurrentPid()) + "_" +
                   std::to_string(counter) + suffix))
        .generic_string();
}

// Compile with glslangValidator: -V (SPIR-V) -o <out> <in>. The stage is taken
// from the temporary source file's extension (.vert/.frag/.comp), which
// StageExtension() sets above. The -S <stage> flag is intentionally omitted:
// modern glslang (16.x) lists it in --help but rejects it on the command line,
// so relying on the extension is the form that compiles across SDK versions.
bool CompileWithGlslang(const std::string& inGlsl, const std::string& outSpv,
                        Shader::Stage /*stage*/, std::string* outLog) {
    std::string cmd = "glslangValidator -V -o \"" + outSpv + "\" \"" + inGlsl + "\"";
    return RunCapture(cmd, outLog);
}

// Compile with glslc (AMD shader compiler): infer stage from extension.
bool CompileWithGlslc(const std::string& inGlsl, const std::string& outSpv,
                      std::string* outLog) {
    std::string cmd = "glslc --target-env=vulkan1.0 -o \"" + outSpv + "\" \"" + inGlsl + "\"";
    return RunCapture(cmd, outLog);
}

bool ReadBinary(const std::string& path, std::vector<u32>* words) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) return false;
    std::streamsize size = f.tellg();
    f.seekg(0, std::ios::beg);
    words->resize(static_cast<std::size_t>(size) / 4u);
    if (!words->empty()) {
        f.read(reinterpret_cast<char*>(words->data()), size);
    }
    return static_cast<std::size_t>(f.gcount()) == words->size() * 4u;
}

} // namespace

const char* DetectSPIRVCompiler() {
    // Prefer an SDK-provided compiler, then anything on PATH.
    const char* sdk = std::getenv("VULKAN_SDK");
    if (sdk != nullptr) {
        std::string cmd = std::string("\"") + sdk + "/bin/glslangValidator\" --version";
        std::string log;
        if (RunCapture(cmd, &log)) return "glslangValidator";
    }
    std::string log;
    if (RunCapture("glslc --help", &log)) return "glslc";
    if (RunCapture("glslangValidator --version", &log)) return "glslangValidator";
    return nullptr;
}

std::optional<CompiledShader> CompileGLSLToSPIRV(Shader::Stage stage, const std::string& name,
                                                 const std::string& glslSource, std::string* outError) {
    const char* exe = DetectSPIRVCompiler();
    if (exe == nullptr) {
        if (outError) *outError = "no SPIR-V compiler found (looked for glslc / glslangValidator "
                                  "under $VULKAN_SDK/bin and on $PATH)";
        return std::nullopt;
    }

    const std::string inGlsl = TempPath(std::string(".") + StageExtension(stage));
    const std::string outSpv = TempPath(".spv");
    {
        std::ofstream f(inGlsl, std::ios::binary);
        if (!f.is_open()) {
            if (outError) *outError = "cannot write temporary GLSL source";
            return std::nullopt;
        }
        f.write(glslSource.data(), static_cast<std::streamsize>(glslSource.size()));
    }

    std::string log;
    const bool ok = std::string(exe) == "glslc"
                        ? CompileWithGlslc(inGlsl, outSpv, &log)
                        : CompileWithGlslang(inGlsl, outSpv, stage, &log);

    std::vector<u32> words;
    if (!ok || !ReadBinary(outSpv, &words)) {
        if (outError) {
            *outError = std::string("shader compile failed (") + exe + "): " + log;
            if (log.empty()) *outError += " (no output)";
        }
        std::remove(inGlsl.c_str());
        std::remove(outSpv.c_str());
        return std::nullopt;
    }

    std::remove(inGlsl.c_str());
    std::remove(outSpv.c_str());

    if (words.empty() || (words[0] != 0x07230203u)) {  // SPIR-V magic number
        if (outError) *outError = "compiled module is not valid SPIR-V (bad magic)";
        return std::nullopt;
    }

    CompiledShader cs;
    cs.name = name;
    cs.stage = stage;
    cs.spirv = std::move(words);
    cs.source = glslSource;
    return cs;
}

bool Shader::Compile(std::string* outError) {
    if (source.empty()) {
        if (outError) *outError = "shader '" + name + "' has no GLSL source";
        return false;
    }
    std::optional<CompiledShader> cs =
        CompileGLSLToSPIRV(stage, name, source, outError);
    if (!cs) {
        spirv.clear();
        return false;
    }
    spirv = cs->spirv;
    return true;
}

} // namespace banal::rhi
