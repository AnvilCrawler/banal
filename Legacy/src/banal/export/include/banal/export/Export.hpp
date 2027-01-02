#pragma once
// banal/export/Export.hpp — one-shot project export (spec 11, milestone M10).
//
// Pipeline: validate -> collect -> cook -> deterministic .pak -> platform layout
// -> manifest. The exported layout is intentionally small and inspectable:
//
//   Flat (Linux/Windows):
//     <output>/<game>/
//       banalRuntime
//       Assets/<game>.bpak
//       game.manifest.json
//       run.sh / run.bat
//
//   macOS (.app bundle):
//     <output>/<game>.app/Contents/
//       Info.plist   PkgInfo
//       MacOS/banalRuntime            MacOS/run-macos.sh (launcher)
//       Frameworks/MoltenVK.framework/ (optional; bundled when a path is injected)
//       Resources/Assets/<game>.bpak
//       Resources/runtime/            (optional runtime resources)
//       Resources/game.manifest.json
//
// No timestamps are written into the manifest or Info.plist, so two exports of
// the same project and toolchain produce identical files. The macOS layout is
// produced and verified headlessly on Linux: no Mach-O validation and no macOS
// runtime launch are attempted, and required components (executable, optional
// MoltenVK) are injected as explicit paths and reported rather than omitted.
#include <string>
#include <vector>

namespace banal::export_ {

// Target platform for the exported layout.
enum class Platform {
    Flat,  // <output>/<game>/ with run.sh/run.bat (Linux/Windows helper layout)
    MacOS, // <output>/<game>.app bundle (Contents/MacOS, Resources, Frameworks)
};

struct ExportOptions {
    std::string projectDir;
    std::string outputDir;
    std::string gameName = "banalGame";
    std::string runtimePath;       // copied into the export; empty = do not copy
    std::string engineVersion = "0.0.1";
    bool runSmokeTest = true;
    Platform platform = Platform::Flat;

    // macOS bundle options (only consulted when platform == Platform::MacOS).
    // Paths are explicit and injected by the caller (editor or CI fixture); the
    // exporter never reaches for a macOS SDK or the network.
    std::string moltenvkFrameworkPath;   // path to a MoltenVK.framework to bundle
    bool moltenvkRequired = false;       // when true, a valid framework must exist
    std::string runtimeResourcesPath;    // optional dir copied to Resources/runtime/
    bool requireRuntime = true;          // a macOS bundle needs an executable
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

    // Platform/layout metadata.
    bool platformMacOS = false;
    std::string bundlePath;              // .app bundle path (macOS) or game dir (flat)
    bool runtimeCopied = false;          // an executable was placed in the layout
    bool moltenvkPresent = false;        // a MoltenVK.framework was bundled
};

ExportResult ExportProject(const ExportOptions& options);

// Returns the runtime executable next to the running executable. Composed of
// the two steps below; empty when detection fails.
std::string DefaultRuntimePath();

// Absolute path of the running executable, or empty on platforms without a
// reliable self-path query (/proc/self/exe on Linux, _NSGetExecutablePath +
// realpath on macOS).
std::string CurrentExecutablePath();

// Pure path logic for DefaultRuntimePath: given the executable's own path,
// find the "banalRuntime" sibling (build tree and .app bundle layouts both
// keep the two binaries in one directory), falling back to the bundle's
// Contents/MacOS/ directory. Split out so tests can feed it any platform's
// path layout.
std::string ResolveRuntimePath(const std::string& selfExePath);

} // namespace banal::export_
