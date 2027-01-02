#pragma once
// banal/ecs/FileUtil.hpp — the two file operations the scene and prefab loaders
// need. Inline and header-only so no extra source file is required, and small
// enough that the asset module (spec 04) can adopt or supersede it later
// without the ECS having invented its own error handling per call site.
#include <banal/core/Base.hpp>
#include <banal/core/Logging.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace banal::ecs::file {

// Reads a whole file. Returns false and leaves `outText` untouched if the file
// cannot be opened. Text is returned verbatim (no newline translation).
inline bool ReadAllText(const std::string& path, std::string& outText) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream.is_open()) {
        return false;
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    outText = buffer.str();
    return true;
}

// Writes a whole file, creating parent directories. Returns false on failure.
inline bool WriteAllText(const std::string& path, const std::string& text) {
    std::error_code ec;
    const std::filesystem::path target(path);
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec) {
            bs_warn("file::WriteAllText: could not create directory for '" + path + "': " + ec.message());
        }
    }
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream.is_open()) {
        bs_error("file::WriteAllText: could not open '" + path + "' for writing");
        return false;
    }
    stream << text;
    stream.flush();
    return stream.good();
}

inline bool Exists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec) && !ec;
}

} // namespace banal::ecs::file
