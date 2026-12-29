// banal/asset/src/PakPacker.cpp — .pak archive writer/reader (zstd optional).
#include <banal/asset/PakPacker.hpp>
#include <banal/core/Logging.hpp>
#include <cstring>
#include <fstream>
#include <stdexcept>

#ifdef BANAL_USE_ZSTD
#include <zstd.h>
#endif

namespace banal {

namespace {

void WriteU32(std::ofstream& file, u32 value) {
    file.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

u32 ReadU32(std::ifstream& file) {
    u32 value = 0;
    file.read(reinterpret_cast<char*>(&value), sizeof(value));
    if (!file)
        throw std::runtime_error("PakPacker: unexpected end of archive");
    return value;
}

void WriteU64(std::ofstream& file, u64 value) {
    file.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

u64 ReadU64(std::ifstream& file) {
    u64 value = 0;
    file.read(reinterpret_cast<char*>(&value), sizeof(value));
    if (!file)
        throw std::runtime_error("PakPacker: unexpected end of archive");
    return value;
}

#ifdef BANAL_USE_ZSTD
std::vector<u8> Compress(const std::vector<u8>& data) {
    const size_t bound = ZSTD_compressBound(data.size());
    std::vector<u8> out(bound);
    const size_t written = ZSTD_compress(out.data(), bound, data.data(), data.size(), 3);
    if (ZSTD_isError(written))
        throw std::runtime_error(std::string("PakPacker: zstd compression failed: ") +
                                 ZSTD_getErrorName(written));
    out.resize(written);
    return out;
}

std::vector<u8> Decompress(const std::vector<u8>& data, size_t expectedSize) {
    std::vector<u8> out(expectedSize);
    const size_t written =
        ZSTD_decompress(out.data(), expectedSize, data.data(), data.size());
    if (ZSTD_isError(written) || written != expectedSize)
        throw std::runtime_error(std::string("PakPacker: zstd decompression failed: ") +
                                 ZSTD_getErrorName(written));
    return out;
}
#endif

} // namespace

bool PakPacker::IsZstdEnabled() {
#ifdef BANAL_USE_ZSTD
    return true;
#else
    return false;
#endif
}

void PakPacker::Pack(const std::string& pakPath, const std::vector<PakEntry>& entries) {
    std::ofstream file(pakPath, std::ios::binary | std::ios::trunc);
    if (!file)
        throw std::runtime_error("PakPacker: cannot write '" + pakPath + "'");

    WriteU32(file, kMagic);
    WriteU32(file, kVersion);
    WriteU32(file, IsZstdEnabled() ? 1u : 0u);
    WriteU32(file, static_cast<u32>(entries.size()));

    for (const PakEntry& entry : entries) {
        if (entry.name.size() > 0xFFFFFFFF)
            throw std::runtime_error("PakPacker: entry name too long: " + entry.name);
        WriteU32(file, static_cast<u32>(entry.name.size()));
        file.write(entry.name.data(), static_cast<std::streamsize>(entry.name.size()));
        const u64 rawSize = entry.data.size();
#ifdef BANAL_USE_ZSTD
        const std::vector<u8> payload = rawSize > 0 ? Compress(entry.data) : entry.data;
#else
        const std::vector<u8>& payload = entry.data;
#endif
        WriteU64(file, rawSize);
        WriteU64(file, payload.size());
        if (!payload.empty())
            file.write(reinterpret_cast<const char*>(payload.data()),
                       static_cast<std::streamsize>(payload.size()));
    }
    file.close();
    if (!file)
        throw std::runtime_error("PakPacker: write failed for '" + pakPath + "'");
}

std::vector<PakEntry> PakPacker::Unpack(const std::string& pakPath) {
    std::ifstream file(pakPath, std::ios::binary);
    if (!file)
        throw std::runtime_error("PakPacker: cannot open '" + pakPath + "'");

    const u32 magic = ReadU32(file);
    if (magic != kMagic)
        throw std::runtime_error("PakPacker: bad magic in '" + pakPath + "'");
    const u32 version = ReadU32(file);
    if (version != kVersion)
        throw std::runtime_error("PakPacker: unsupported version " + std::to_string(version));
    const u32 compressed = ReadU32(file);
    const u32 count = ReadU32(file);

    std::vector<PakEntry> entries;
    entries.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        PakEntry entry;
        const u32 nameLen = ReadU32(file);
        std::string name(nameLen, '\0');
        file.read(name.data(), static_cast<std::streamsize>(nameLen));
        if (!file)
            throw std::runtime_error("PakPacker: truncated entry name");
        entry.name = std::move(name);
        const u64 rawSize = ReadU64(file);
        const u64 storedSize = ReadU64(file);
        std::vector<u8> stored(storedSize);
        if (storedSize > 0) {
            file.read(reinterpret_cast<char*>(stored.data()),
                      static_cast<std::streamsize>(storedSize));
            if (!file)
                throw std::runtime_error("PakPacker: truncated entry payload");
        }
#ifdef BANAL_USE_ZSTD
        if (compressed)
            entry.data = rawSize > 0 ? Decompress(stored, static_cast<size_t>(rawSize))
                                     : std::vector<u8>{};
        else
#else
        (void)compressed;
#endif
            entry.data = std::move(stored);
        entries.push_back(std::move(entry));
    }
    return entries;
}

} // namespace banal