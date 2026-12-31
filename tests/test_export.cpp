// tests/test_export.cpp — milestone M10 acceptance.
// Builds a tiny project, exports it, verifies the cooked .pak, layout, manifest,
// deterministic ordering, and runs the packaged runtime through a real --pak
// smoke load.
#include "test_harness.hpp"

#include <banal/asset/PakPacker.hpp>
#include <banal/ecs/ECS.hpp>
#include <banal/export/Export.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace banal;
using namespace banal::export_;

#ifndef BANAL_EXPORT_TEST_PROJECT_DIR
#define BANAL_EXPORT_TEST_PROJECT_DIR "banal_export_project"
#endif
#ifndef BANAL_EXPORT_TEST_OUTPUT_DIR
#define BANAL_EXPORT_TEST_OUTPUT_DIR "banal_export_output"
#endif
#ifndef BANAL_RUNTIME_BINARY
#define BANAL_RUNTIME_BINARY ""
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

fs::path MakeProject(const fs::path& projectDir) {
    fs::remove_all(projectDir);
    fs::create_directories(projectDir / "Assets");
    WriteFile(projectDir / "Assets" / "data.txt", "hello");

    ecs::Scene scene("ExportSmoke");
    const ecs::Entity root = scene.CreateEntity("Root");
    scene.AddComponent<ecs::Camera>(root);
    const ecs::Entity child = scene.CreateEntity("Child");
    scene.SetParent(child, root);
    BS_CHECK(ecs::SceneSerializer::SaveToFile(scene, (projectDir / "Main.banalscene").string()));
    return projectDir;
}

bool FilesEqual(const fs::path& a, const fs::path& b) {
    std::ifstream left(a, std::ios::binary), right(b, std::ios::binary);
    return ReadFile(a) == ReadFile(b);
}

} // namespace

BS_TEST_CASE(export_builds_loadable_deterministic_pak_and_runtime_smoke) {
    const fs::path root{BANAL_EXPORT_TEST_PROJECT_DIR};
    const fs::path projectDir = root / "project";
    const fs::path outA = root / "out-a";
    const fs::path outB = root / "out-b";
    MakeProject(projectDir);

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = outA.generic_string();
    options.gameName = "ExportGame";
    options.runtimePath = BANAL_RUNTIME_BINARY;
    options.runSmokeTest = options.runtimePath.empty() ? false : true;

    const ExportResult a = ExportProject(options);
    if (!a.ok) std::cout << "export A message: " << a.message << "\n";
    BS_CHECK(a.ok);
    BS_CHECK(fs::exists(fs::path{a.pakPath}));
    BS_CHECK(fs::exists(fs::path{a.manifestPath}));
    BS_CHECK(fs::exists(fs::path{a.outputPath} / "run.sh"));
    if (!options.runtimePath.empty()) BS_CHECK(a.smokePassed);

    std::vector<std::string> names = a.pakEntries;
    BS_CHECK(std::find(names.begin(), names.end(), "Main.banalscene") != names.end());
    BS_CHECK(std::find(names.begin(), names.end(), "Assets/data.txt") != names.end());
    BS_CHECK(std::is_sorted(names.begin(), names.end()));

    const auto entries = PakPacker::Unpack(a.pakPath);
    bool found = false;
    for (const auto& entry : entries) {
        if (entry.name == "Assets/data.txt") {
            const std::string text(entry.data.begin(), entry.data.end());
            BS_CHECK(text == "hello");
            found = true;
        }
    }
    BS_CHECK(found);

    const std::string manifest = ReadFile(fs::path{a.manifestPath});
    BS_CHECK(manifest.find("banal.export") != std::string::npos);
    BS_CHECK(manifest.find("Main.banalscene") != std::string::npos);

    options.outputDir = outB.generic_string();
    options.runSmokeTest = false;
    const ExportResult b = ExportProject(options);
    if (!b.ok) std::cout << "export B message: " << b.message << "\n";
    BS_CHECK(b.ok);
    BS_CHECK(FilesEqual(fs::path{a.pakPath}, fs::path{b.pakPath}));
    BS_CHECK(FilesEqual(fs::path{a.manifestPath}, fs::path{b.manifestPath}));
}
