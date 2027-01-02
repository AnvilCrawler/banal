#pragma once
// banal/asset/DerivedDataCache.hpp — hash-keyed cache of imported/derived data.
// Spec 04 (derived-data cache). Entries are keyed by a content hash of the
// source; a stale entry is replaced when the source hash changes. Backed by
// files under <root>/Derived/ so the cache survives process restarts.
#include <banal/core/Base.hpp>
#include <string>
#include <vector>

namespace banal {

class DerivedDataCache {
public:
    explicit DerivedDataCache(std::string rootDir);

    // FNV-1a hash of the given bytes, hex-encoded.
    static std::string Hash(const std::vector<u8>& data);

    // Return cached derived bytes for key, computing via producer on miss.
    // The producer result is written to disk; subsequent calls are free.
    std::vector<u8> GetOrCompute(const std::string& key,
                                 const std::vector<u8>& sourceBytes,
                                 std::vector<u8> (*producer)(const std::vector<u8>&));

    // Direct accessors (no producer).
    bool Has(const std::string& key) const;
    std::vector<u8> Get(const std::string& key) const;
    void Put(const std::string& key, const std::vector<u8>& data);
    void Remove(const std::string& key);

    const std::string& RootDir() const { return m_rootDir; }

private:
    std::string EntryPath(const std::string& key) const;
    std::string m_rootDir;
};

} // namespace banal