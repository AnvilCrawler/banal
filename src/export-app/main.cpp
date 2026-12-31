// src/export-app/main.cpp — one-command export CLI (milestone M10).
//
//   banalExport --project DIR --out DIR [--game NAME] [--runtime PATH]
//               [--engine-version VERSION] [--no-runtime] [--no-smoke]
//               [--macos] [--moltenvk PATH] [--moltenvk-required]
//               [--runtime-resources PATH]
#include <banal/export/Export.hpp>

#include <iostream>
#include <string>
#include <vector>

using namespace banal::export_;

namespace {

void Usage() {
    std::cout <<
        "usage: banalExport --project DIR --out DIR [options]\n"
        "  --game NAME             exported game directory name (default: banalGame)\n"
        "  --runtime PATH          runtime executable to copy (default: auto-detect)\n"
        "  --no-runtime            do not copy a runtime executable\n"
        "  --engine-version VER    engine version recorded in manifest (default: 0.0.1)\n"
        "  --no-smoke              do not launch the copied runtime as a smoke test\n"
        "  --macos                 produce a macOS .app bundle instead of the flat layout\n"
        "  --moltenvk PATH         MoltenVK.framework to bundle under Frameworks/\n"
        "  --moltenvk-required     fail if --moltenvk is not a valid framework\n"
        "  --runtime-resources DIR runtime resources copied to Resources/runtime/\n";
}

std::string NextValue(int argc, char** argv, int& i, const char* flag) {
    if (i + 1 >= argc) {
        std::cerr << "error: missing value for " << flag << "\n";
        std::exit(2);
    }
    return argv[++i];
}

} // namespace

int main(int argc, char** argv) {
    ExportOptions options;
    bool copyRuntime = true;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--project") options.projectDir = NextValue(argc, argv, i, "--project");
        else if (arg == "--out") options.outputDir = NextValue(argc, argv, i, "--out");
        else if (arg == "--game") options.gameName = NextValue(argc, argv, i, "--game");
        else if (arg == "--runtime") options.runtimePath = NextValue(argc, argv, i, "--runtime");
        else if (arg == "--engine-version") options.engineVersion = NextValue(argc, argv, i, "--engine-version");
        else if (arg == "--no-runtime") copyRuntime = false;
        else if (arg == "--no-smoke") options.runSmokeTest = false;
        else if (arg == "--macos") options.platform = Platform::MacOS;
        else if (arg == "--moltenvk-required") options.moltenvkRequired = true;
        else if (arg == "--moltenvk") options.moltenvkFrameworkPath = NextValue(argc, argv, i, "--moltenvk");
        else if (arg == "--runtime-resources") options.runtimeResourcesPath = NextValue(argc, argv, i, "--runtime-resources");
        else if (arg == "-h" || arg == "--help") { Usage(); return 0; }
        else {
            std::cerr << "error: unknown argument: " << arg << "\n";
            Usage();
            return 2;
        }
    }

    if (options.projectDir.empty() || options.outputDir.empty()) {
        std::cerr << "error: --project and --out are required\n";
        Usage();
        return 2;
    }

    if (!copyRuntime) {
        options.runtimePath.clear();
        options.requireRuntime = false;
        options.runSmokeTest = false;
    }

    // macOS bundles target macOS, so they are not smoke-tested on Linux (the
    // packaged runtime is a Mach-O we cannot launch here). The bundle layout is
    // still fully produced and verified.
    if (options.platform == Platform::MacOS) {
        options.runSmokeTest = false;
    }

    if (options.runtimePath.empty() && copyRuntime) {
        options.runtimePath = DefaultRuntimePath();
        if (options.runtimePath.empty()) {
            std::cerr << "error: could not auto-detect banalRuntime; pass --runtime PATH or --no-runtime\n";
            return 2;
        }
    }
    if (!copyRuntime) {
        options.runtimePath.clear();
        options.runSmokeTest = false;
    }

    const ExportResult result = ExportProject(options);
    if (!result.ok) {
        std::cerr << "error: " << result.message << "\n";
        return 1;
    }
    std::cout << result.message << "\n";
    return 0;
}
