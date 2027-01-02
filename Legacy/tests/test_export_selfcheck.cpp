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
// ---------------------------------------------------------------------------
// Destination guards: export must never delete files it did not create.
// ---------------------------------------------------------------------------
namespace {
std::size_t CountFiles(const fs::path& dir) {
    std::error_code ec;
    if (!fs::exists(dir, ec)) return 0;
    std::size_t n = 0;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it->is_regular_file(ec)) ++n;
    }
    return n;
}
} // namespace

// --out MyGame --game Assets: pointing the output onto the project's own
// Assets/ folder must be refused; the assets survive.
BS_TEST_CASE(export_onto_source_folder_is_refused) {
    const fs::path root = fs::temp_directory_path() / "banal_export_guard_assets";
    const fs::path projectDir = root / "MyGame";
    MakeProject(projectDir);
    const std::size_t before = CountFiles(projectDir);

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    // gameDir = outputDir / gameName == projectDir / Assets
    options.outputDir = projectDir.generic_string();
    options.gameName = "Assets";
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(!result.ok);
    BS_CHECK(CountFiles(projectDir) >= before);
    fs::remove_all(root);
}

// Exporting onto any existing unrelated folder must refuse, not delete.
BS_TEST_CASE(export_onto_foreign_folder_is_refused) {
    const fs::path root = fs::temp_directory_path() / "banal_export_guard_foreign";
    const fs::path projectDir = root / "MyGame";
    MakeProject(projectDir);
    const fs::path foreign = root / "holiday_photos";
    WriteFile(foreign / "beach.txt", "sand");
    WriteFile(foreign / "sub" / "sunset.txt", "sun");
    const std::size_t foreignBefore = CountFiles(foreign);

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = root.generic_string();
    options.gameName = "holiday_photos";
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(!result.ok);
    BS_CHECK_EQ(CountFiles(foreign), foreignBefore);
    fs::remove_all(root);
}

// macOS: a project folder named X.app exported as "X" into its own parent
// would make the bundle path equal the project path. Must refuse intact.
BS_TEST_CASE(mac_export_onto_app_named_project_is_refused) {
    const fs::path root = fs::temp_directory_path() / "banal_export_guard_appbundle";
    const fs::path projectDir = root / "MyGame.app";
    MakeProject(projectDir);
    const std::size_t before = CountFiles(projectDir);

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = root.generic_string();
    options.gameName = "MyGame";
    options.platform = Platform::MacOS;
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(!result.ok);
    BS_CHECK_EQ(CountFiles(projectDir), before);
    fs::remove_all(root);
}

// A legitimate re-export over prior export output must still work.
BS_TEST_CASE(export_over_prior_export_still_succeeds) {
    const fs::path root = fs::temp_directory_path() / "banal_export_guard_reexport";
    const fs::path projectDir = root / "MyGame";
    MakeProject(projectDir);

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = (root / "out").generic_string();
    options.gameName = "ExportGame";
    options.runSmokeTest = false;

    const ExportResult first = ExportProject(options);
    BS_CHECK(first.ok);
    const ExportResult second = ExportProject(options);
    BS_CHECK(second.ok);
    BS_CHECK(fs::exists(root / "out" / "ExportGame" / "game.manifest.json"));
    fs::remove_all(root);
}

// A failed re-export must leave the previous good build exactly as it was,
// and the retry that fixes the cause must succeed without any manual
// cleanup. (External review round 3: a wrong --runtime path wiped the old
// .app, and the wreckage then made the retry refuse to run.)
BS_TEST_CASE(failed_reexport_preserves_previous_build) {
    const fs::path root{BANAL_EXPORT_TEST_PROJECT_DIR};
    const fs::path projectDir = root / "project";
    MakeProject(projectDir);
    const fs::path outDir = root / "out";
    const fs::path runtime = root / "fake-runtime";
    WriteFile(runtime, "#!/bin/sh\nexit 0\n");

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = outDir.generic_string();
    options.gameName = "ExportGame";
    options.platform = Platform::MacOS;
    options.runtimePath = runtime.generic_string();

    const ExportResult first = ExportProject(options);
    BS_CHECK(first.ok);
    const fs::path bundle = outDir / "ExportGame.app";
    const fs::path manifest = bundle / "Contents" / "Resources" / "game.manifest.json";
    BS_CHECK(fs::exists(manifest));
    const std::string manifestText = ReadFile(manifest);

    // Re-export with a broken runtime path: fails late, after the pak was
    // already written into the destination.
    options.runtimePath = (root / "does-not-exist").generic_string();
    const ExportResult second = ExportProject(options);
    BS_CHECK(!second.ok);
    BS_CHECK(second.message.find("runtime executable not found") != std::string::npos);

    // The old build survived untouched...
    BS_CHECK(fs::exists(manifest));
    BS_CHECK(ReadFile(manifest) == manifestText);
    BS_CHECK(fs::exists(bundle / "Contents" / "MacOS" / "banalRuntime"));
    // ...no backup directories were left behind...
    int strays = 0;
    for (auto& entry : fs::directory_iterator(outDir)) {
        if (entry.path().filename().string().find(".banal-old-") != std::string::npos) ++strays;
    }
    BS_CHECK_EQ(strays, 0);

    // ...and the retry that fixes the cause succeeds on its own.
    options.runtimePath = runtime.generic_string();
    const ExportResult third = ExportProject(options);
    BS_CHECK(third.ok);
    // Only this case's own destination: root also holds artifacts other ctest
    // entries (export_runtime_smoke) read after this binary finishes.
    fs::remove_all(outDir);
}

// A destination folder whose game.manifest.json is NOT ours (a user's own
// file that merely shares the name) is not prior export output: the export
// must refuse and leave the folder alone. (External review round 3: such a
// folder was detected as a prior export and wiped.)
BS_TEST_CASE(foreign_manifest_folder_is_never_wiped) {
    const fs::path root{BANAL_EXPORT_TEST_PROJECT_DIR};
    const fs::path projectDir = root / "project";
    MakeProject(projectDir);
    const fs::path outDir = root / "out";
    const fs::path dest = outDir / "ExportGame";
    WriteFile(dest / "game.manifest.json", "{\"hello\":\"world\"}\n");
    WriteFile(dest / "keep-me.txt", "precious user data");

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = outDir.generic_string();
    options.gameName = "ExportGame";
    options.runSmokeTest = false;

    const ExportResult result = ExportProject(options);
    BS_CHECK(!result.ok);
    BS_CHECK(result.message.find("refusing") != std::string::npos);
    BS_CHECK(ReadFile(dest / "game.manifest.json") == "{\"hello\":\"world\"}\n");
    BS_CHECK(ReadFile(dest / "keep-me.txt") == "precious user data");
    // Only this case's own destination: root also holds artifacts other ctest
    // entries (export_runtime_smoke) read after this binary finishes.
    fs::remove_all(outDir);
}


BS_TEST_CASE(failed_first_export_leaves_nothing_behind) {
    const fs::path root{BANAL_EXPORT_TEST_PROJECT_DIR};
    const fs::path projectDir = root / "project";
    MakeProject(projectDir);
    const fs::path outDir = root / "out-first-fail";
    fs::remove_all(outDir);

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = outDir.generic_string();
    options.gameName = "ExportGame";
    options.platform = Platform::MacOS;
    options.runtimePath = (root / "does-not-exist").generic_string();

    // First export into a virgin destination, failing late (after the pak and
    // bundle skeleton were written).
    const ExportResult first = ExportProject(options);
    BS_CHECK(!first.ok);
    const fs::path bundle = outDir / "ExportGame.app";
    // The half-written attempt must be gone entirely: an earlier behaviour
    // left it in place, and the retry's safety guard then refused to replace
    // wreckage that no longer looked like an export (external review r4).
    std::error_code ec;
    BS_CHECK(!fs::exists(bundle, ec));
    if (fs::exists(outDir, ec)) {
        for (auto& entry : fs::directory_iterator(outDir)) {
            BS_CHECK(entry.path().filename().string().find("ExportGame") == std::string::npos);
        }
    }

    // The retry with a good runtime succeeds with no manual cleanup.
    const fs::path runtime = root / "fake-runtime";
    WriteFile(runtime, "#!/bin/sh\nexit 0\n");
    options.runtimePath = runtime.generic_string();
    const ExportResult second = ExportProject(options);
    BS_CHECK(second.ok);
    BS_CHECK(fs::exists(bundle / "Contents" / "Resources" / "game.manifest.json"));
    fs::remove_all(outDir);
}

// A previous export that cannot be moved aside must survive the failed
// re-export: the destructor may only delete a destination it owns.
BS_TEST_CASE(unmovable_previous_build_is_kept) {
    const fs::path root{BANAL_EXPORT_TEST_PROJECT_DIR};
    const fs::path projectDir = root / "project";
    MakeProject(projectDir);
    const fs::path outDir = root / "out-unmovable";
    fs::remove_all(outDir);

    ExportOptions options;
    options.projectDir = projectDir.generic_string();
    options.outputDir = outDir.generic_string();
    options.gameName = "ExportGame";
    options.runSmokeTest = false;

    const ExportResult first = ExportProject(options);
    BS_CHECK(first.ok);
    const fs::path manifest = outDir / "ExportGame" / "game.manifest.json";
    const std::string text = ReadFile(manifest);
    BS_CHECK(!text.empty());

    std::error_code ec;
    fs::permissions(outDir, fs::perms::owner_read | fs::perms::owner_exec,
                    fs::perm_options::replace, ec);
    const ExportResult second = ExportProject(options);
    fs::permissions(outDir, fs::perms::owner_all, fs::perm_options::replace, ec);

    // As root or on Windows the rename may still succeed; then there is
    // nothing to check here.
    if (!second.ok) {
        BS_CHECK(ReadFile(manifest) == text);
    }
    fs::remove_all(outDir);
}
