#pragma once
// banal/asset/PakPacker.hpp — pack/unpack .pak archives for export.
// Spec 04 (zstd .pak for export). Format: magic "BPAK", version, entry count,
// then per entry: name length, name, uncompressed size, compressed size,
// payload. Payload is zstd-compressed when BANAL_USE_ZSTD is defined, else
// stored plain. One header flag records which mode the archive used.
#include <banal/core/Base.hpp>
#include <string>
#include <vector>

namespace banal {

struct PakEntry {
    std::string name;          // relative path inside the pak
    std::vector<u8> data;      // payload bytes
};

class PakPacker {
public:
    // Write all entries to pakPath. Throws std::runtime_error on IO error.
    static void Pack(const std::string& pakPath, const std::vector<PakEntry>& entries);

    // Read a pak back. Throws std::runtime_error on bad magic/version/IO.
    static std::vector<PakEntry> Unpack(const std::string& pakPath);

    // True when this build compresses paks with zstd.
    static bool IsZstdEnabled();

    static constexpr u32 kMagic = 0x4B415042; // "BPAK"
    static constexpr u32 kVersion = 1;
};

} // namespace banal