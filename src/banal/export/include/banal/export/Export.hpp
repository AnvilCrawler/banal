#pragma once
// banal/export/Export.hpp — one-shot project export (spec 11, milestone M10).
//
// Pipeline: validate -> collect -> cook -> deterministic .pak -> platform layout
// -> manifest. The exported layout is intentionally small and inspectable:
//
//   <output>/<game>/
//     banalRuntime
//     Assets/<game>.bpak
//     game.manifest.json
//     run.sh / run.bat
//
// No timestamps are written into the manifest, so two exports of the same
// project and toolchain produce identical files.
#include <string>
#include <vector>

namespace banal::export_ {

struct ExportOptions {
    std::string projectDir;
    std::string outputDir;
    std::string gameName = "banalGame";
    std::string runtimePath;       // copied into the export; empty = do not copy
    std::string engineVersion = "0.0.1";
    bool runSmokeTest = true;
};

struct ExportResult {
    bool ok = false;
    std::string message;
    std::string outputPath;
    std::string pakPath;
    std::string manifestPath;
    std::string runtimePath;
    bool smokePassed = false;
    std::vector<std::string> pakEntries;
};

ExportResult ExportProject(const ExportOptions& options);

// Returns the runtime executable next to the running executable (Linux/macOS
// helper). Empty when detection fails.
std::string DefaultRuntimePath();

} // namespace banal::export_
