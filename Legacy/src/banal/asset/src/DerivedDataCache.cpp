// banal/asset/src/DerivedDataCache.cpp — file-backed, hash-keyed derived cache.
#include <banal/asset/DerivedDataCache.hpp>
#include <banal/core/Logging.hpp>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace banal {
namespace fs = std::filesystem;

DerivedDataCache::DerivedDataCache(std::string rootDir)
    : m_rootDir(std::move(rootDir)) {
    std::error_code ec;
    fs::create_directories(fs::path(m_rootDir) / "Derived", ec);
}

std::string DerivedDataCache::Hash(const std::vector<u8>& data) {
    // FNV-1a 64-bit, hex encoded.
    u64 h = 1469598103934665603ULL;
    for (u8 b : data) {
        h ^= b;
        h *= 1099511628211ULL;
    }
    static const char* kHex = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 0; i < 16; ++i) {
        out[15 - i] = kHex[h & 0xF];
        h >>= 4;
    }
    return out;
}

std::string DerivedDataCache::EntryPath(const std::string& key) const {
    return (fs::path(m_rootDir) / "Derived" / (key + ".bin")).string();
}

bool DerivedDataCache::Has(const std::string& key) const {
    return fs::exists(EntryPath(key));
}

std::vector<u8> DerivedDataCache::Get(const std::string& key) const {
    std::ifstream file(EntryPath(key), std::ios::binary);
    if (!file)
        throw std::runtime_error("DerivedDataCache: no entry for key '" + key + "'");
    std::stringstream buffer;
    buffer << file.rdbuf();
    const std::string text = buffer.str();
    return std::vector<u8>(text.begin(), text.end());
}

void DerivedDataCache::Put(const std::string& key, const std::vector<u8>& data) {
    std::ofstream file(EntryPath(key), std::ios::binary | std::ios::trunc);
    if (!file)
        throw std::runtime_error("DerivedDataCache: cannot write entry '" + key + "'");
    if (!data.empty())
        file.write(reinterpret_cast<const char*>(data.data()),
                   static_cast<std::streamsize>(data.size()));
    file.close();
}

void DerivedDataCache::Remove(const std::string& key) {
    std::error_code ec;
    fs::remove(EntryPath(key), ec);
}

std::vector<u8> DerivedDataCache::GetOrCompute(
    const std::string& key,
    const std::vector<u8>& sourceBytes,
    std::vector<u8> (*producer)(const std::vector<u8>&)) {
    // Key includes the source hash so a changed source invalidates the entry.
    const std::string fullKey = key + "-" + Hash(sourceBytes);
    if (Has(fullKey))
        return Get(fullKey);
    std::vector<u8> derived = producer(sourceBytes);
    Put(fullKey, derived);
    return derived;
}

} // namespace banal