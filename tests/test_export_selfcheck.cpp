// tests/test_export_selfcheck.cpp — regression tests for export bugs.
#include "test_harness.hpp"

#include <banal/export/Export.hpp>
#include <banal/ecs/ECS.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace banal;
using namespace banal::export_;

#ifndef BANAL_EXPORT_TEST_PROJECT_DIR
#define BANAL_EXPORT_TEST_PROJECT_DIR "banal_export_selfcheck_project"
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
    ecs::Scene scene("ExportSelfcheck");
    const ecs::Entity root = scene.CreateEntity("Root");
    scene.AddComponent<ecs::Camera>(root);
    const ecs::Entity child = scene.CreateEntity("Child");
    scene.SetParent(child, root);
    BS_CHECK(ecs::SceneSerializer::SaveToFile(scene, (projectDir / "Main.banalscene").string()));
    return projectDir;
}

} // namespace

// Export into the project itself (gameDir == projectDir) must error and leave
// the project unchanged.
BS_TEST_CASE(export_into_project_errors_and_preserves_tree) {
    const fs::path root{BANAL_EXPORT_TEST_PROJECT_DIR};
    const fs::path projectDir = root / "project";
    MakeProject(projectDir);

    // Snapshot the project tree.
    std::vector<std::string> before;
    for (auto& entry : fs::recursive_directory_iterator(projectDir)) {
        before.push_back(entry.path().string());
    }

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    // gameDir = outputDir / gameName == projectDir.
    options.outputDir = projectDir.parent_path().generic_string();
    options.gameName = projectDir.filename().string();
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(!result.ok);
    BS_CHECK(result.message.find("overlaps") != std::string::npos);

    // Verify project tree unchanged.
    std::vector<std::string> after;
    for (auto& entry : fs::recursive_directory_iterator(projectDir)) {
        after.push_back(entry.path().string());
    }
    BS_CHECK(before == after);
}

// A gameDir strictly inside the project (build-output style) still works.
BS_TEST_CASE(export_inside_project_subdir_works) {
    const fs::path root{BANAL_EXPORT_TEST_PROJECT_DIR};
    const fs::path projectDir = root / "project";
    MakeProject(projectDir);

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = (projectDir / "build").generic_string();
    options.gameName = "ExportGame";
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(result.ok);
    BS_CHECK(fs::exists(fs::path{result.pakPath}));
}

// A normal export still works.
BS_TEST_CASE(export_normal_works) {
    const fs::path root{BANAL_EXPORT_TEST_PROJECT_DIR};
    const fs::path projectDir = root / "project";
    MakeProject(projectDir);
    const fs::path outDir = root / "out";

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = outDir.generic_string();
    options.gameName = "ExportGame";
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(result.ok);
    BS_CHECK(fs::exists(fs::path{result.pakPath}));
}

// run.bat is a plain-ASCII CRLF batch file that calls the runtime with the .bpak.
BS_TEST_CASE(run_bat_is_ascii_crlf) {
    const fs::path root{BANAL_EXPORT_TEST_PROJECT_DIR};
    const fs::path projectDir = root / "project";
    MakeProject(projectDir);
    const fs::path outDir = root / "out";

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = outDir.generic_string();
    options.gameName = "ExportGame";
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(result.ok);

    const fs::path batPath = fs::path{result.outputPath} / "run.bat";
    BS_CHECK(fs::exists(batPath));
    const std::string bat = ReadFile(batPath);
    // Exact bytes: the game name is interpolated, not emitted literally.
    const std::string expected =
        "@echo off\r\n"
        "\"%~dp0banalRuntime\" --pak \"%~dp0Assets\\ExportGame.bpak\" %*\r\n";
    BS_CHECK(bat == expected);
    // Strictly plain ASCII.
    for (char c : bat) {
        BS_CHECK(static_cast<unsigned char>(c) < 128);
    }
    // CRLF line endings throughout: every '\n' is preceded by a '\r'.
    BS_CHECK(bat.find("\r\n") != std::string::npos);
    for (std::size_t i = 0; i < bat.size(); ++i) {
        if (bat[i] == '\n') {
            const bool precededByCr = (i > 0) && (bat[i - 1] == '\r');
            BS_CHECK(precededByCr);
        }
    }
}