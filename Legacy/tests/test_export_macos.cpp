// tests/test_export_macos.cpp — M10 macOS .app bundle packaging (headless).
//
// Verifies the deterministic .app layout produced on Linux: Contents/MacOS
// (executable + launcher), Contents/Resources (.bpak, runtime resources,
// manifest), Contents/Info.plist, Contents/PkgInfo, and the optional MoltenVK
// framework. No Mach-O validation and no macOS runtime launch are attempted;
// the executable and framework are injected as explicit test fixtures and the
// exporter is required to fail when a required component is missing.
#include "test_harness.hpp"

#include <banal/ecs/ECS.hpp>
#include <banal/export/Export.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;
using namespace banal;
using namespace banal::export_;

#ifndef BANAL_EXPORT_MACOS_TEST_DIR
#define BANAL_EXPORT_MACOS_TEST_DIR "banal_export_macos_test"
#endif

namespace {

void WriteFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

std::string ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

bool FilesEqual(const fs::path& a, const fs::path& b) {
    return ReadFile(a) == ReadFile(b);
}

fs::path MakeProject(const fs::path& projectDir) {
    fs::remove_all(projectDir);
    fs::create_directories(projectDir / "Assets");
    WriteFile(projectDir / "Assets" / "data.txt", "hello-macos");

    ecs::Scene scene("MacOSExport");
    const ecs::Entity root = scene.CreateEntity("Root");
    scene.AddComponent<ecs::Camera>(root);
    BS_CHECK(ecs::SceneSerializer::SaveToFile(scene, (projectDir / "Main.banalscene").string()));
    return projectDir;
}

// A real, runnable-on-Linux stand-in for the packaged Mach-O runtime.
void MakeFixtureRuntime(const fs::path& path) {
    WriteFile(path, "#!/bin/sh\nexit 0\n");
    std::error_code ec;
    fs::permissions(path,
                    fs::perms::owner_read | fs::perms::owner_write | fs::perms::owner_exec |
                    fs::perms::group_read | fs::perms::group_exec |
                    fs::perms::others_read | fs::perms::others_exec,
                    fs::perm_options::replace, ec);
}

// A structurally valid (but mock) MoltenVK.framework.
void MakeFixtureFramework(const fs::path& frameworkDir) {
    WriteFile(frameworkDir / "MoltenVK", "MOCK-MOLTENVK-DYLIB");
    WriteFile(frameworkDir / "Info.plist", "<?xml version=\"1.0\"?><plist version=\"1.0\"></plist>\n");
}

} // namespace

BS_TEST_CASE(macOS_bundle_layout_and_metadata) {
    const fs::path root{BANAL_EXPORT_MACOS_TEST_DIR};
    const fs::path projectDir = root / "project";
    const fs::path outA = root / "out-a";
    const fs::path outB = root / "out-b";
    MakeProject(projectDir);

    const fs::path runtimeFixture = root / "banalRuntime.fixture";
    MakeFixtureRuntime(runtimeFixture);
    const fs::path frameworkFixture = root / "MoltenVK.framework";
    MakeFixtureFramework(frameworkFixture);

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = outA.generic_string();
    options.gameName = "ExportGame";
    options.platform = Platform::MacOS;
    options.runtimePath = runtimeFixture.generic_string();
    options.moltenvkFrameworkPath = frameworkFixture.generic_string();
    options.runSmokeTest = false;

    const ExportResult a = ExportProject(options);
    if (!a.ok) std::cout << "export A message: " << a.message << "\n";
    BS_CHECK(a.ok);
    BS_CHECK(a.platformMacOS);
    BS_CHECK(a.runtimeCopied);
    BS_CHECK(a.moltenvkPresent);

    const fs::path bundle = fs::path{a.outputPath};
    const fs::path contents = bundle / "Contents";
    BS_CHECK(fs::exists(contents));
    BS_CHECK(fs::is_directory(bundle));

    // Info.plist: present, well-formed enough to contain the required keys.
    const std::string plist = ReadFile(contents / "Info.plist");
    BS_CHECK(plist.find("<plist version=\"1.0\">") != std::string::npos);
    BS_CHECK(plist.find("<key>CFBundleExecutable</key>") != std::string::npos);
    BS_CHECK(plist.find("<string>banalRuntime</string>") != std::string::npos);
    BS_CHECK(plist.find("<key>CFBundleIdentifier</key>") != std::string::npos);
    BS_CHECK(plist.find("com.banal.ExportGame") != std::string::npos);
    BS_CHECK(plist.find("<key>CFBundlePackageType</key>") != std::string::npos);
    BS_CHECK(plist.find("<string>appl</string>") != std::string::npos);

    // PkgInfo is the fixed four-character "appl" code.
    BS_CHECK(fs::exists(contents / "PkgInfo"));
    BS_CHECK(ReadFile(contents / "PkgInfo") == "appl");

    // Executable + launcher under Contents/MacOS.
    const fs::path macos = contents / "MacOS";
    BS_CHECK(fs::exists(macos / "banalRuntime"));
    const std::string launcher = ReadFile(macos / "run-macos.sh");
    BS_CHECK(launcher.find("exec") != std::string::npos);
    BS_CHECK(launcher.find("banalRuntime") != std::string::npos);
    BS_CHECK(launcher.find("Resources/Assets/ExportGame.bpak") != std::string::npos);

    // .bpak under Resources/Assets, manifest under Resources.
    const fs::path assets = contents / "Resources" / "Assets";
    BS_CHECK(fs::exists(assets / "ExportGame.bpak"));
    const std::string manifest = ReadFile(contents / "Resources" / "game.manifest.json");
    BS_CHECK(manifest.find("banal.export") != std::string::npos);
    BS_CHECK(manifest.find("\"platform\":\"macos\"") != std::string::npos);
    BS_CHECK(manifest.find("Resources/Assets/ExportGame.bpak") != std::string::npos);

    // MoltenVK framework bundled under Frameworks/.
    BS_CHECK(fs::exists(contents / "Frameworks" / "MoltenVK.framework" / "MoltenVK"));

    // Deterministic ordering of pak entries.
    BS_CHECK(std::is_sorted(a.pakEntries.begin(), a.pakEntries.end()));

    // Determinism: a second export of the same inputs is byte-identical.
    options.outputDir = outB.generic_string();
    const ExportResult b = ExportProject(options);
    BS_CHECK(b.ok);
    BS_CHECK(FilesEqual(contents / "Info.plist", fs::path{b.outputPath} / "Contents" / "Info.plist"));
    BS_CHECK(FilesEqual(contents / "PkgInfo", fs::path{b.outputPath} / "Contents" / "PkgInfo"));
    BS_CHECK(FilesEqual(fs::path{a.pakPath}, fs::path{b.pakPath}));
}

BS_TEST_CASE(macOS_moltenvk_required_missing_fails) {
    const fs::path root{BANAL_EXPORT_MACOS_TEST_DIR};
    const fs::path projectDir = root / "project-req";
    MakeProject(projectDir);
    std::error_code ec;
    fs::remove_all(root / "out-req", ec);  // fresh output: prior partial runs are not banal's to reuse

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = (root / "out-req").generic_string();
    options.gameName = "ExportGame";
    options.platform = Platform::MacOS;
    options.runtimePath = (root / "banalRuntime.fixture").generic_string();
    MakeFixtureRuntime(options.runtimePath);
    options.moltenvkRequired = true;  // no framework provided
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(!result.ok);
    BS_CHECK(result.message.find("MoltenVK") != std::string::npos);
    BS_CHECK(!fs::exists(fs::path{result.outputPath} / "Contents" / "Info.plist"));
}

BS_TEST_CASE(macOS_requires_runtime) {
    const fs::path root{BANAL_EXPORT_MACOS_TEST_DIR};
    const fs::path projectDir = root / "project-rt";
    MakeProject(projectDir);
    std::error_code ec;
    fs::remove_all(root / "out-rt", ec);

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = (root / "out-rt").generic_string();
    options.gameName = "ExportGame";
    options.platform = Platform::MacOS;
    // No runtimePath and requireRuntime defaults to true.
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(!result.ok);
    BS_CHECK(result.message.find("runtime") != std::string::npos);
}

BS_TEST_CASE(macOS_invalid_framework_fails) {
    const fs::path root{BANAL_EXPORT_MACOS_TEST_DIR};
    const fs::path projectDir = root / "project-fw";
    MakeProject(projectDir);
    std::error_code ec;
    fs::remove_all(root / "out-fw", ec);

    const fs::path notFramework = root / "not-a-framework";
    fs::create_directories(notFramework);  // exists, but no MoltenVK binary/plist

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = (root / "out-fw").generic_string();
    options.gameName = "ExportGame";
    options.platform = Platform::MacOS;
    options.runtimePath = (root / "banalRuntime.fixture").generic_string();
    MakeFixtureRuntime(options.runtimePath);
    options.moltenvkFrameworkPath = notFramework.generic_string();  // invalid
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(!result.ok);
    BS_CHECK(result.message.find("MoltenVK") != std::string::npos);
}

BS_TEST_CASE(macOS_runtime_resources_placement) {
    const fs::path root{BANAL_EXPORT_MACOS_TEST_DIR};
    const fs::path projectDir = root / "project-res";
    MakeProject(projectDir);

    const fs::path runtimeFixture = root / "banalRuntime.fixture";
    MakeFixtureRuntime(runtimeFixture);
    const fs::path runtimeResSrc = root / "runtime-res-src";
    WriteFile(runtimeResSrc / "config.ini", "quality=high\n");

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = (root / "out-res").generic_string();
    options.gameName = "ExportGame";
    options.platform = Platform::MacOS;
    options.runtimePath = runtimeFixture.generic_string();
    options.runtimeResourcesPath = runtimeResSrc.generic_string();
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    if (!result.ok) std::cout << "export message: " << result.message << "\n";
    BS_CHECK(result.ok);

    const fs::path bundle = fs::path{result.outputPath};
    const fs::path runtimeRes = bundle / "Contents" / "Resources" / "runtime";
    BS_CHECK(fs::exists(runtimeRes / "config.ini"));
    BS_CHECK(ReadFile(runtimeRes / "config.ini") == "quality=high\n");
}

// M15 defect: automatic runtime detection was Linux-only (/proc/self/exe), so
// a macOS banalExport run could not find its runtime without --runtime.
// Detection is now CurrentExecutablePath() (platform query) + pure
// ResolveRuntimePath() logic; the path layouts of both platforms are exercised
// here on any OS, and the platform query itself is smoke-tested.
BS_TEST_CASE(macOS_runtime_path_resolution_is_cross_platform) {
    const fs::path base = fs::temp_directory_path() / "banal_runtime_path_test";
    fs::remove_all(base);

    // Build-tree layout: banalExport next to banalRuntime.
    const fs::path bin = base / "build" / "bin";
    WriteFile(bin / "banalExport", "export-tool");
    WriteFile(bin / "banalRuntime", "runtime");
    const std::string resolved = ResolveRuntimePath((bin / "banalExport").generic_string());
    BS_CHECK(resolved == (bin / "banalRuntime").generic_string());

    // .app bundle layout: same-directory sibling inside Contents/MacOS.
    const fs::path macos = base / "MacGame.app" / "Contents" / "MacOS";
    WriteFile(macos / "banalExport", "export-tool");
    WriteFile(macos / "banalRuntime", "runtime");
    BS_CHECK(ResolveRuntimePath((macos / "banalExport").generic_string()) ==
             (macos / "banalRuntime").generic_string());

    // Bundle-relative fallback: invoked from a path with no sibling runtime
    // (symlinked launcher), still finds Contents/MacOS/banalRuntime.
    const fs::path helpers = base / "MacGame.app" / "Contents" / "Helpers";
    WriteFile(helpers / "banalExport", "symlinked-launcher");
    BS_CHECK(ResolveRuntimePath((helpers / "banalExport").generic_string()) ==
             (macos / "banalRuntime").generic_string());

    // Nothing next to the tool and no enclosing bundle -> empty (the CLI then
    // reports the actionable --runtime / --no-runtime error).
    const fs::path lonely = base / "nowhere" / "banalExport";
    WriteFile(lonely, "export-tool");
    BS_CHECK(ResolveRuntimePath(lonely.generic_string()).empty());
    BS_CHECK(ResolveRuntimePath("").empty());

#if defined(__linux__) || defined(__APPLE__)
    // The platform self-path query must work on Linux and macOS (the two
    // supported CI platforms) and return an absolute path.
    const std::string self = CurrentExecutablePath();
    BS_CHECK(!self.empty());
    // doctest forbids && inside a CHECK: split the two conditions.
    if (!self.empty()) BS_CHECK(self.front() == '/');
#endif

    // End-to-end guard for the macOS-CI failure mode: DefaultRuntimePath() is
    // DefaultRuntimePath-based on the platform query, never #ifdef __linux__
    // early-return: on this OS it either finds a sibling runtime or returns
    // empty — both are valid, but the call itself must compile and run on
    // every platform.
    const std::string detected = DefaultRuntimePath();
    (void)detected;

    fs::remove_all(base);
}
