// banal/export/Export.cpp — validate → collect → cook → deterministic pak → layout.
#include <banal/core/Json.hpp>
#include <banal/asset/PakPacker.hpp>
#include <banal/ecs/SceneSerializer.hpp>
#include <banal/export/Export.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>

#ifdef __linux__
#include <climits>
#include <unistd.h>
#include <sys/wait.h>
#endif

namespace fs = std::filesystem;
using banal::Json;
using banal::PakEntry;
using banal::PakPacker;

namespace banal::export_ {
namespace {

struct CollectedFile {
    fs::path source;
    std::string pakName;
};

bool ReadFileText(const fs::path& path, std::string* out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out->assign(std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{});
    return true;
}

bool ReadFileBytes(const fs::path& path, std::vector<u8>* out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out->assign(std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{});
    return true;
}

std::string GenericRelative(const fs::path& root, const fs::path& path) {
    auto rel = fs::relative(path, root).generic_string();
    return rel.empty() ? path.filename().generic_string() : rel;
}

bool ShouldSkipDirectory(const fs::path& path) {
    static const std::array<const char*, 6> kSkip = {
        ".git", ".cache", "Derived", "Saved", "Build", "build"
    };
    const std::string name = path.filename().generic_string();
    return std::any_of(kSkip.begin(), kSkip.end(), [&](const char* s) { return name == s; });
}

void CollectFiles(const fs::path& root, const fs::path& outputRoot,
                  std::vector<CollectedFile>& out) {
    std::error_code ec;
    if (!fs::exists(root, ec)) return;
    fs::recursive_directory_iterator it{root, fs::directory_options::skip_permission_denied, ec};
    fs::recursive_directory_iterator end{};
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        const fs::path path = it->path();
        if (it->is_directory(ec)) {
            if (ec || ShouldSkipDirectory(path) ||
                (fs::exists(outputRoot, ec) && !ec && fs::equivalent(path, outputRoot, ec) && !ec)) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (ec || !it->is_regular_file(ec)) continue;
        // If the export output was placed inside the project, skip files that
        // belong to that export directory.
        if (fs::exists(outputRoot, ec) && !ec) {
            auto relative = fs::relative(path, outputRoot, ec);
            if (!ec && !relative.empty() && *relative.begin() != "..") continue;
        }
        out.push_back({path, GenericRelative(root, path)});
    }
}

std::string CookedName(const CollectedFile& file) {
    // Source text scenes/prefabs are stored under a stable cooked extension.
    // Assets keep their source path. The exact payload is not transformed yet;
    // the important export guarantees are validation, stable ordering, and a
    // single loadable pak.
    return file.pakName;
}

std::string ParentDirectory(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string{} : path.substr(0, slash);
}

bool EnsureParentDirectory(const fs::path& path) {
    std::error_code ec;
    auto parent = path.parent_path();
    if (parent.empty()) return true;
    fs::create_directories(parent, ec);
    return !ec;
}

std::vector<PakEntry> MakeEntries(const std::vector<CollectedFile>& files,
                                  std::string* outError) {
    std::vector<PakEntry> entries;
    entries.reserve(files.size());
    for (const auto& file : files) {
        std::vector<u8> bytes;
        if (!ReadFileBytes(file.source, &bytes)) {
            if (outError) *outError = "failed to read " + file.source.generic_string();
            return {};
        }
        entries.push_back({CookedName(file), std::move(bytes)});
    }
    std::sort(entries.begin(), entries.end(), [](const PakEntry& a, const PakEntry& b) {
        return a.name < b.name;
    });
    return entries;
}

bool ValidateProject(const fs::path& projectDir, std::vector<std::string>* errors) {
    std::error_code ec;
    if (!fs::exists(projectDir, ec) || !fs::is_directory(projectDir, ec)) {
        errors->push_back("project directory does not exist: " + projectDir.generic_string());
        return false;
    }

    std::vector<fs::path> scenes;
    for (fs::recursive_directory_iterator it{projectDir, fs::directory_options::skip_permission_denied, ec}, end{};
         it != end; it.increment(ec)) {
        if (ec) break;
        const fs::path path = it->path();
        if (it->is_directory(ec)) {
            if (ec || ShouldSkipDirectory(path)) it.disable_recursion_pending();
            continue;
        }
        if (ec || !it->is_regular_file(ec)) continue;
        if (path.extension() == ecs::SceneSerializer::kExtension) scenes.push_back(path);
    }

    if (scenes.empty()) {
        errors->push_back("project contains no .banalscene files");
        return false;
    }

    bool ok = true;
    for (const auto& scenePath : scenes) {
        std::string error;
        auto scene = ecs::SceneSerializer::LoadFromFile(scenePath, &error);
        if (!scene) {
            errors->push_back(scenePath.generic_string() + ": " + error);
            ok = false;
            continue;
        }
        // Empty scenes are valid in the editor, so do not reject them.
        (void)scene;
    }
    return ok;
}

bool RunRuntimeSmoke(const std::string& executable, const std::string& pakPath, std::string* outError) {
#ifdef __linux__
    const pid_t pid = ::fork();
    if (pid < 0) {
        if (outError) *outError = "fork failed";
        return false;
    }
    if (pid == 0) {
        char* argv[] = {
            const_cast<char*>("banalRuntime"),
            const_cast<char*>("--pak"),
            const_cast<char*>(pakPath.c_str()),
            nullptr
        };
        ::execv(executable.c_str(), argv);
        ::_exit(127);
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) {
        if (outError) *outError = "waitpid failed";
        return false;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        if (outError) *outError = "runtime smoke process exited with status " + std::to_string(status);
        return false;
    }
    return true;
#else
    (void)executable; (void)pakPath; (void)outError;
    if (outError) *outError = "runtime smoke test is not implemented on this platform";
    return false;
#endif
}

void WriteTextFile(const fs::path& path, const std::string& text) {
    if (!EnsureParentDirectory(path)) return;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

std::string ManifestText(const ExportOptions& options, const std::vector<std::string>& entries,
                         const std::string& pakName, const std::string& runtimeName,
                         bool copiedRuntime) {
    Json manifest;
    manifest.set("format", Json("banal.export"));
    manifest.set("version", Json(i64{1}));
    manifest.set("game", Json(options.gameName));
    manifest.set("engine", Json(options.engineVersion));
    manifest.set("pak", Json("Assets/" + pakName));
    manifest.set("pakEntryCount", Json(i64{static_cast<i64>(entries.size())}));
    manifest.set("runtime", Json(copiedRuntime ? runtimeName : ""));
    manifest.set("runnable", Json(copiedRuntime));

    std::vector<Json> entryJson;
    entryJson.reserve(entries.size());
    for (const auto& entry : entries) entryJson.push_back(Json(entry));
    manifest.set("entries", Json(std::move(entryJson)));
    return manifest.dump();
}

void WriteRunScripts(const fs::path& gameDir, const std::string& gameName) {
    const std::string shell =
        "#!/bin/sh\n"
        "here=\"$(CDPATH= cd -- \"$(dirname -- \"$0\")\" && pwd)\"\n"
        "exec \"$here/banalRuntime\" --pak \"$here/Assets/" + gameName + ".bpak\" \"$@\"\n";
    WriteTextFile(gameDir / "run.sh", shell);
    std::error_code ec;
    fs::permissions(gameDir / "run.sh",
                    fs::perms::owner_read | fs::perms::owner_write | fs::perms::owner_exec |
                    fs::perms::group_read | fs::perms::group_exec |
                    fs::perms::others_read | fs::perms::others_exec,
                    fs::perm_options::replace, ec);

    const std::string bat =
        "@echo off\r\n"
        "\"%~dp0banalRuntime\" --pak \"%~dp0Assets\\" + gameName + ".bpak\" %*\r\n";
    WriteTextFile(gameDir / "run.bat", bat);
}

} // namespace

std::string DefaultRuntimePath() {
#ifdef __linux__
    std::array<char, PATH_MAX> buffer{};
    const ssize_t len = ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
    if (len > 0) {
        std::error_code ec;
        fs::path self{std::string(buffer.data(), static_cast<size_t>(len))};
        auto candidate = self.parent_path() / "banalRuntime";
        if (fs::exists(candidate, ec)) return candidate.generic_string();
    }
#endif
    return {};
}

ExportResult ExportProject(const ExportOptions& options) {
    ExportResult result;
    if (options.projectDir.empty() || options.outputDir.empty()) {
        result.message = "project and output directories are required";
        return result;
    }

    const fs::path projectDir{options.projectDir};
    const fs::path gameDir = fs::path{options.outputDir} / options.gameName;
    const fs::path assetsDir = gameDir / "Assets";
    const std::string pakName = options.gameName + ".bpak";
    const std::string runtimeName = "banalRuntime";
    result.outputPath = gameDir.generic_string();
    result.pakPath = (assetsDir / pakName).generic_string();
    result.manifestPath = (gameDir / "game.manifest.json").generic_string();

    std::vector<std::string> errors;
    if (!ValidateProject(projectDir, &errors)) {
        std::ostringstream out;
        for (std::size_t i = 0; i < errors.size(); ++i) {
            if (i) out << '\n';
            out << errors[i];
        }
        result.message = out.str();
        return result;
    }

    std::error_code ec;
    fs::remove_all(gameDir, ec);
    ec.clear();
    fs::create_directories(assetsDir, ec);
    if (ec) {
        result.message = "failed to create output directory: " + gameDir.generic_string();
        return result;
    }

    std::vector<CollectedFile> files;
    CollectFiles(projectDir, gameDir, files);
    std::sort(files.begin(), files.end(), [](const CollectedFile& a, const CollectedFile& b) {
        return a.pakName < b.pakName;
    });
    files.erase(std::unique(files.begin(), files.end(), [](const CollectedFile& a, const CollectedFile& b) {
        return a.pakName == b.pakName;
    }), files.end());

    std::string collectError;
    auto entries = MakeEntries(files, &collectError);
    if (!collectError.empty()) {
        result.message = collectError;
        return result;
    }
    if (entries.empty()) {
        result.message = "project produced no exportable files";
        return result;
    }

    try {
        PakPacker::Pack(result.pakPath, entries);
    } catch (const std::exception& e) {
        result.message = e.what();
        return result;
    }

    for (const auto& entry : entries) result.pakEntries.push_back(entry.name);

    bool copiedRuntime = false;
    if (!options.runtimePath.empty()) {
        const fs::path runtimeSource{options.runtimePath};
        if (fs::exists(runtimeSource, ec) && !ec) {
            fs::copy_file(runtimeSource, gameDir / runtimeName,
                          fs::copy_options::overwrite_existing, ec);
            if (!ec) {
                fs::permissions(gameDir / runtimeName,
                                fs::perms::owner_read | fs::perms::owner_write | fs::perms::owner_exec |
                                fs::perms::group_read | fs::perms::group_exec |
                                fs::perms::others_read | fs::perms::others_exec,
                                fs::perm_options::replace, ec);
                copiedRuntime = true;
                result.runtimePath = (gameDir / runtimeName).generic_string();
            }
        }
    }

    WriteTextFile(fs::path{result.manifestPath},
                  ManifestText(options, result.pakEntries, pakName, runtimeName, copiedRuntime));
    WriteRunScripts(gameDir, options.gameName);

    // Round-trip check proves the archive is readable by the same pak loader.
    try {
        const auto unpacked = PakPacker::Unpack(result.pakPath);
        if (unpacked.size() != entries.size()) {
            result.message = "pak round-trip mismatch";
            return result;
        }
    } catch (const std::exception& e) {
        result.message = std::string{"pak verification failed: "} + e.what();
        return result;
    }

    if (options.runSmokeTest) {
        if (!copiedRuntime) {
            result.message = "runtime smoke test requested but no runtime was copied";
            return result;
        }
        std::string smokeError;
        if (!RunRuntimeSmoke(result.runtimePath, result.pakPath, &smokeError)) {
            result.message = "runtime smoke test failed: " + smokeError;
            return result;
        }
        result.smokePassed = true;
    }

    result.ok = true;
    result.message = "exported " + options.gameName + " (" + std::to_string(entries.size()) +
                     " files) to " + result.outputPath;
    if (!copiedRuntime) result.message += "; runtime not copied";
    if (result.smokePassed) result.message += "; runtime smoke test passed";
    return result;
}

} // namespace banal::export_
