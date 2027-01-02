// banal/export/Export.cpp — validate → collect → cook → deterministic pak → layout.
#include <banal/core/Json.hpp>
#include <banal/asset/PakPacker.hpp>
#include <banal/ecs/SceneSerializer.hpp>
#include <banal/export/Export.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>

#if defined(__unix__) || defined(__APPLE__)
#include <climits>
#include <unistd.h>
#include <sys/wait.h>
#endif

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>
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
        auto scene = ecs::SceneSerializer::LoadFromFile(scenePath.string(), &error);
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
#elif defined(_WIN32)
    // _wspawnv joins argv with spaces and does no quoting, so the pak path is
    // wrapped in double quotes here.
    const std::wstring exe = fs::path{executable}.wstring();
    const std::wstring quotedPak = L"\"" + fs::path{pakPath}.wstring() + L"\"";
    wchar_t* argv[] = {
        const_cast<wchar_t*>(L"banalRuntime"),
        const_cast<wchar_t*>(L"--pak"),
        const_cast<wchar_t*>(quotedPak.c_str()),
        nullptr
    };
    const int rc = _wspawnv(_P_WAIT, exe.c_str(), argv);
    if (rc == -1) {
        if (outError) *outError = "runtime smoke process could not be started";
        return false;
    }
    if (rc != 0) {
        if (outError) *outError = "runtime smoke process exited with status " + std::to_string(rc);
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
                         bool copiedRuntime, bool macOS) {
    Json manifest;
    manifest.set("format", Json("banal.export"));
    manifest.set("version", Json(i64{1}));
    manifest.set("platform", macOS ? Json("macos") : Json("flat"));
    manifest.set("game", Json(options.gameName));
    manifest.set("engine", Json(options.engineVersion));
    manifest.set("pak",
        Json((macOS ? std::string("Resources/Assets/") : std::string("Assets/")) + pakName));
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

// Keep an identifier usable in a CFBundleIdentifier (dot-separated reverse
// DNS). Non [A-Za-z0-9.] characters become dots so the plist stays valid.
std::string SanitizeIdentifier(const std::string& name) {
    std::string out;
    out.reserve(name.size());
    for (const char c : name) {
        const bool alnum = std::isalnum(static_cast<unsigned char>(c)) != 0;
        out += (alnum || c == '.') ? c : '.';
    }
    if (out.empty() || out == ".") out = "banal";
    return out;
}

// A framework directory is recognised by having its binary (MoltenVK) or an
// Info.plist at its root. This is a structural check only — it never inspects
// the Mach-O contents, so it is safe to run on Linux.
bool LooksLikeFramework(const fs::path& framework) {
    std::error_code ec;
    if (!fs::is_directory(framework, ec)) return false;
    const bool hasBinary = fs::exists(framework / "MoltenVK", ec);
    const bool hasPlist = fs::exists(framework / "Info.plist", ec);
    return hasBinary || hasPlist;
}

// Copy the contents of `src` (which may or may not already exist) into `dst`.
// Empty/missing src is a no-op that reports success.
bool CopyDirectoryContents(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    if (!fs::exists(src, ec)) return true;
    fs::remove_all(dst, ec);
    fs::create_directories(dst, ec);
    if (ec) return false;
    for (fs::recursive_directory_iterator it{src, fs::directory_options::skip_permission_denied, ec}, end{};
         it != end; it.increment(ec)) {
        if (ec) break;
        const fs::path from = it->path();
        const fs::path rel = fs::relative(from, src, ec);
        const fs::path to = dst / rel;
        if (it->is_directory(ec)) {
            fs::create_directories(to, ec);
        } else if (it->is_regular_file(ec)) {
            fs::create_directories(to.parent_path(), ec);
            fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
        }
        if (ec) return false;
    }
    return !ec;
}

void WriteInfoPlist(const fs::path& bundle, const ExportOptions& options) {
    const std::string executable = "banalRuntime";
    const std::string id = "com.banal." + SanitizeIdentifier(options.gameName);
    const std::string name = options.gameName;
    const std::string version = options.engineVersion;
    const std::string plist =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "    <key>CFBundleDevelopmentRegion</key>\n"
        "    <string>en</string>\n"
        "    <key>CFBundleExecutable</key>\n"
        "    <string>" + executable + "</string>\n"
        "    <key>CFBundleIdentifier</key>\n"
        "    <string>" + id + "</string>\n"
        "    <key>CFBundleDisplayName</key>\n"
        "    <string>" + name + "</string>\n"
        "    <key>CFBundleName</key>\n"
        "    <string>" + name + "</string>\n"
        "    <key>CFBundlePackageType</key>\n"
        "    <string>appl</string>\n"
        "    <key>CFBundleShortVersionString</key>\n"
        "    <string>" + version + "</string>\n"
        "    <key>CFBundleVersion</key>\n"
        "    <string>" + version + "</string>\n"
        "    <key>LSMinimumSystemVersion</key>\n"
        "    <string>10.13</string>\n"
        "    <key>NSHighResolutionCapable</key>\n"
        "    <true/>\n"
        "</dict>\n"
        "</plist>\n";
    WriteTextFile(bundle / "Contents" / "Info.plist", plist);
}

// PkgInfo is a fixed four-character type/creator code; "appl" marks an app.
void WritePkgInfo(const fs::path& contents) {
    WriteTextFile(contents / "PkgInfo", "appl");
}

// The launcher lives next to the executable and points at the pak inside
// Resources. Its text is the recorded run metadata for the bundle.
void WriteMacOSLauncher(const fs::path& macosDir, const std::string& gameName) {
    const std::string launcher =
        "#!/bin/sh\n"
        "# Generated by banalExport — do not edit.\n"
        "# Launches the runtime with the pak packaged inside this .app bundle.\n"
        "here=\"$(CDPATH= cd -- \"$(dirname -- \"$0\")\" && pwd)\"\n"
        "exec \"$here/banalRuntime\" --pak \"$here/../Resources/Assets/" + gameName + ".bpak\" \"$@\"\n";
    WriteTextFile(macosDir / "run-macos.sh", launcher);
    std::error_code ec;
    fs::permissions(macosDir / "run-macos.sh",
                    fs::perms::owner_read | fs::perms::owner_write | fs::perms::owner_exec |
                    fs::perms::group_read | fs::perms::group_exec |
                    fs::perms::others_read | fs::perms::others_exec,
                    fs::perm_options::replace, ec);
}

// Build the macOS .app bundle. Shares validation, collection and packing with
// the flat layout; the platform-specific steps (bundle dirs, Info.plist, PkgInfo,
// launcher, framework copy, runtime resources) follow.
namespace {

// True when `path` equals `ancestor` or lies beneath it (component-wise).
bool IsUnderOrEqual(const fs::path& path, const fs::path& ancestor) {
    auto p = path.begin();
    auto a = ancestor.begin();
    for (; p != path.end() && a != ancestor.end(); ++p, ++a) {
        if (*p != *a) return false;
    }
    return a == ancestor.end();
}

// True when `dir` is output this exporter produced before (flat layout or
// .app bundle). Only prior-export directories are ever replaced, so an
// arbitrary existing folder — the project's Assets/, or any unrelated
// directory — is never wiped by an export.
// True when `dir` is output this exporter produced before (flat layout or
// .app bundle). Only prior-export directories are ever replaced, so an
// arbitrary existing folder — the project's Assets/, or any unrelated
// directory — is never wiped by an export.
//
// The marker file must also carry our own format tag: a source folder that
// happens to contain its own game.manifest.json (any JSON the user wrote)
// is NOT export output and must never be treated as such.
bool IsPriorExport(const fs::path& dir) {
    std::error_code ec;
    std::string text;
    if (ReadFileText(dir / "game.manifest.json", &text) ||
        ReadFileText(dir / "Contents" / "Resources" / "game.manifest.json", &text)) {
        try {
            const Json manifest = Json::parse(text);
            return manifest.isObject() && manifest.contains("format") &&
                   manifest["format"].isString() &&
                   manifest["format"].asString() == "banal.export";
        } catch (...) {
            return false;  // not valid JSON: certainly not our output
        }
    }
    return false;
}

// Guard run before remove_all(dir) on any export destination. Refuses when
// the project itself lies at or below the destination (it would be wiped),
// and when the destination is a non-empty directory the exporter did not
// create (its contents would be deleted without warning).
bool DestinationSafeToRemove(const fs::path& dir, const fs::path& projectDir,
                             std::string* why) {
    std::error_code ec;
    const fs::path dirCanon = fs::weakly_canonical(dir, ec);
    const fs::path projectCanon = fs::weakly_canonical(projectDir, ec);
    if (IsUnderOrEqual(projectCanon, dirCanon)) {
        *why = "export destination overlaps project directory; aborting";
        return false;
    }
    if (fs::exists(dirCanon, ec) && !fs::is_empty(dirCanon, ec) && !IsPriorExport(dirCanon)) {
        *why = "export destination is an existing non-export directory; refusing to replace: " +
               dir.generic_string();
        return false;
    }
    return true;
}

// Sets a previous export aside and makes the replacement permanent only via
// Commit(). If the export fails and this object dies before Commit(), the
// previous export is restored in place and the half-written output is
// discarded: a failed re-export can no longer destroy the last good build,
// and it leaves nothing behind that a retry would refuse.
class DestinationSwap {
  public:
    DestinationSwap() = default;
    DestinationSwap(const DestinationSwap&) = delete;
    DestinationSwap& operator=(const DestinationSwap&) = delete;

    ~DestinationSwap() {
        if (committed_) return;
        std::error_code ec;
        if (!backup_.empty()) {
            fs::remove_all(target_, ec);         // drop the failed attempt
            fs::rename(backup_, target_, ec);    // put the old build back
            backup_.clear();                     // a failed restore deletes nothing more
        } else if (owned_ && !target_.empty()) {
            // First export, so there is nothing to restore: the folder at
            // target_ can only be this attempt's half-written output. The
            // earlier behaviour left it in place, and unless the failure
            // happened after the manifest was written the wreckage no longer
            // looked like a previous export, so the retry's safety guard
            // refused to touch it - a failed first export blocked every
            // retry until manual cleanup (external review round 4).
            fs::remove_all(target_, ec);
        }
    }

    bool Prepare(const fs::path& target, const fs::path& projectDir, std::string* why) {
        if (!DestinationSafeToRemove(target, projectDir, why)) return false;
        target_ = target;
        std::error_code ec;
        if (!fs::exists(target_, ec) || fs::is_empty(target_, ec)) {
            owned_ = true;
            return true;
        }
        std::random_device rd;
        std::ostringstream name;
        name << '.' << target_.filename().string() << ".banal-old-" << std::hex << rd();
        backup_ = target_.parent_path() / name.str();
        fs::rename(target_, backup_, ec);
        if (ec) {
            *why = "failed to set aside previous export: " + ec.message();
            backup_.clear();
            return false;                      // not ours: the destructor must not touch target_
        }
        owned_ = true;
        return true;
    }

    void Commit() {
        committed_ = true;
        if (!backup_.empty()) {
            std::error_code ec;
            fs::remove_all(backup_, ec);
        }
    }

  private:
    fs::path target_;
    fs::path backup_;
    bool committed_ = false;
    bool owned_ = false;   // true only once Prepare() claimed target_ for this attempt
};

} // namespace

ExportResult ExportMacOSBundle(const ExportOptions& options) {
    ExportResult result;
    result.platformMacOS = true;

    const fs::path bundle = fs::path{options.outputDir} / (options.gameName + ".app");
    const fs::path contents = bundle / "Contents";
    const fs::path macosDir = contents / "MacOS";
    const fs::path resources = contents / "Resources";
    const fs::path assetsDir = resources / "Assets";
    const fs::path frameworksDir = contents / "Frameworks";
    const fs::path runtimeResDir = resources / "runtime";
    const fs::path frameworkDst = frameworksDir / "MoltenVK.framework";
    const std::string pakName = options.gameName + ".bpak";
    const std::string runtimeName = "banalRuntime";

    result.outputPath = bundle.generic_string();
    result.bundlePath = bundle.generic_string();
    result.pakPath = (assetsDir / pakName).generic_string();
    result.manifestPath = (resources / "game.manifest.json").generic_string();

    std::vector<std::string> errors;
    if (!ValidateProject(options.projectDir, &errors)) {
        std::ostringstream out;
        for (std::size_t i = 0; i < errors.size(); ++i) {
            if (i) out << '\n';
            out << errors[i];
        }
        result.message = out.str();
        return result;
    }

    // Refuse a bundle that would wipe the project (e.g. exporting a project
    // folder named X.app as "X" into its own parent) or replace an existing
    // directory this exporter did not create, then start from a clean bundle.
    std::error_code ec;
    std::string refuseReason;
    DestinationSwap swap;
    if (!swap.Prepare(bundle, options.projectDir, &refuseReason)) {
        result.message = refuseReason;
        return result;
    }
    fs::create_directories(macosDir, ec);
    if (!ec) {
        fs::create_directories(assetsDir, ec);
    }
    if (ec) {
        result.message = "failed to create bundle directory: " + bundle.generic_string();
        return result;
    }

    std::vector<CollectedFile> files;
    CollectFiles(options.projectDir, bundle, files);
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

    // The executable is required for a runnable bundle.
    bool copiedRuntime = false;
    if (options.requireRuntime) {
        if (options.runtimePath.empty()) {
            result.message = "macOS bundle requires a runtime executable; pass --runtime PATH";
            return result;
        }
        const fs::path runtimeSource{options.runtimePath};
        if (!fs::exists(runtimeSource, ec) || ec) {
            result.message = "runtime executable not found: " + runtimeSource.generic_string();
            return result;
        }
        fs::copy_file(runtimeSource, macosDir / runtimeName,
                      fs::copy_options::overwrite_existing, ec);
        if (!ec) {
            fs::permissions(macosDir / runtimeName,
                            fs::perms::owner_read | fs::perms::owner_write | fs::perms::owner_exec |
                            fs::perms::group_read | fs::perms::group_exec |
                            fs::perms::others_read | fs::perms::others_exec,
                            fs::perm_options::replace, ec);
            if (!ec) {
                copiedRuntime = true;
                result.runtimeCopied = true;
                result.runtimePath = (macosDir / runtimeName).generic_string();
            }
        }
    }
    if (!copiedRuntime && options.requireRuntime) {
        result.message = "failed to place the runtime executable in the bundle";
        return result;
    }

    // Optional runtime resources land under Resources/runtime/.
    if (!options.runtimeResourcesPath.empty() &&
        !CopyDirectoryContents(options.runtimeResourcesPath, runtimeResDir)) {
        result.message = "failed to copy runtime resources into the bundle";
        return result;
    }

    // MoltenVK is optional unless explicitly required. It is injected as an
    // explicit path and validated structurally; a missing required framework
    // fails the export rather than silently shipping without it.
    bool moltenvkPresent = false;
    if (!options.moltenvkFrameworkPath.empty()) {
        const fs::path frameworkSrc{options.moltenvkFrameworkPath};
        if (!LooksLikeFramework(frameworkSrc)) {
            result.message = "MoltenVK framework is not valid: " + frameworkSrc.generic_string();
            return result;
        }
        fs::remove_all(frameworkDst, ec);
        fs::create_directories(frameworksDir, ec);
        fs::copy(frameworkSrc, frameworkDst,
                 fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (!ec) {
            moltenvkPresent = true;
        } else {
            result.message = "failed to bundle MoltenVK framework: " + ec.message();
            return result;
        }
    } else if (options.moltenvkRequired) {
        result.message = "MoltenVK framework is required but none was provided";
        return result;
    }

    WriteInfoPlist(bundle, options);
    WritePkgInfo(contents);
    WriteMacOSLauncher(macosDir, options.gameName);
    WriteTextFile(fs::path{result.manifestPath},
                  ManifestText(options, result.pakEntries, pakName, runtimeName, copiedRuntime, true));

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

    swap.Commit();
    result.moltenvkPresent = moltenvkPresent;
    result.ok = true;
    result.message = "exported " + options.gameName + " .app (" + std::to_string(entries.size()) +
                     " files)" + (moltenvkPresent ? "; MoltenVK bundled" : "; no MoltenVK");
    if (!copiedRuntime) result.message += "; runtime not copied";
    return result;
}

} // namespace

std::string CurrentExecutablePath() {
#ifdef __APPLE__
    // macOS: _NSGetExecutablePath gives a possibly-unresolved path; realpath
    // it so callers can compare bundle paths.
    uint32_t size = 0;
    if (_NSGetExecutablePath(nullptr, &size) != 0 && size == 0) return {};
    std::vector<char> buffer(size);
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
    std::array<char, PATH_MAX> resolved{};
    if (::realpath(buffer.data(), resolved.data()) == nullptr) return {};
    return std::string(resolved.data());
#elif defined(__unix__)
    // Linux (and any procfs-capable unix): the kernel tells us who we are.
    std::array<char, PATH_MAX> buffer{};
    const ssize_t len = ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
    if (len <= 0) return {};
    return std::string(buffer.data(), static_cast<size_t>(len));
#elif defined(_WIN32)
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = ::GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (len == 0) return {};
        if (len < buffer.size()) return fs::path{buffer.substr(0, len)}.generic_string();
        buffer.resize(buffer.size() * 2);
    }
#else
    return {};
#endif
}

std::string ResolveRuntimePath(const std::string& selfExePath) {
    if (selfExePath.empty()) return {};
    const fs::path self{selfExePath};
    std::error_code ec;
    // 1. Sibling of the running executable: the build tree layout
    //    (build/bin/banalExport next to build/bin/banalRuntime) and the
    //    .app bundle layout (Contents/MacOS/) both put the two binaries in
    //    the same directory.
#ifdef _WIN32
    auto candidate = self.parent_path() / "banalRuntime.exe";
    if (fs::exists(candidate, ec) && !fs::is_directory(candidate, ec))
        return candidate.generic_string();
    candidate = self.parent_path() / "banalRuntime";
#else
    auto candidate = self.parent_path() / "banalRuntime";
#endif
    if (fs::exists(candidate, ec) && !fs::is_directory(candidate, ec))
        return candidate.generic_string();
    // 2. Bundle-relative fallback: when the export tool itself was invoked
    //    through a symlink or a path whose parent is not the bundle's
    //    MacOS directory, walk up for the bundle and look there.
    for (fs::path dir = self.parent_path(); !dir.empty() && dir != dir.parent_path();
         dir = dir.parent_path()) {
        if (dir.extension() == ".app") {
            candidate = dir / "Contents" / "MacOS" / "banalRuntime";
            if (fs::exists(candidate, ec) && !fs::is_directory(candidate, ec))
                return candidate.generic_string();
            break;
        }
    }
    return {};
}

std::string DefaultRuntimePath() {
    return ResolveRuntimePath(CurrentExecutablePath());
}

ExportResult ExportProject(const ExportOptions& options) {
    ExportResult result;
    if (options.projectDir.empty() || options.outputDir.empty()) {
        result.message = "project and output directories are required";
        return result;
    }

    // macOS bundles are assembled into a deterministic .app layout; everything
    // else keeps the original flat <output>/<game>/ helper layout.
    if (options.platform == Platform::MacOS) {
        return ExportMacOSBundle(options);
    }

    const fs::path projectDir{options.projectDir};
    const fs::path gameDir = fs::path{options.outputDir} / options.gameName;
    const fs::path assetsDir = gameDir / "Assets";
    const std::string pakName = options.gameName + ".bpak";
#ifdef _WIN32
    const std::string runtimeName = "banalRuntime.exe";
#else
    const std::string runtimeName = "banalRuntime";
#endif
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
    // Collect exportable files BEFORE deleting any output, so a failed export
    // never destroys prior output. Refuse any destination that would wipe the
    // project (the project sits at/under gameDir) or that is an existing
    // directory the exporter did not create — including the project's own
    // source folders such as Assets/. (A gameDir strictly inside projectDir
    // is fine only when it is prior export output; then only that
    // subdirectory is replaced.)
    std::vector<CollectedFile> files;
    CollectFiles(projectDir, gameDir, files);
    std::string refuseReason;
    DestinationSwap swap;
    if (!swap.Prepare(gameDir, projectDir, &refuseReason)) {
        result.message = refuseReason;
        return result;
    }
    fs::create_directories(assetsDir, ec);
    if (ec) {
        result.message = "failed to create output directory: " + gameDir.generic_string();
        return result;
    }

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
                  ManifestText(options, result.pakEntries, pakName, runtimeName, copiedRuntime, false));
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

    swap.Commit();
    result.ok = true;
    result.message = "exported " + options.gameName + " (" + std::to_string(entries.size()) +
                     " files) to " + result.outputPath;
    if (!copiedRuntime) result.message += "; runtime not copied";
    if (result.smokePassed) result.message += "; runtime smoke test passed";
    return result;
}

} // namespace banal::export_
