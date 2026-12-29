#pragma once
// banal/asset/AssetMeta.hpp — sidecar .meta metadata for one asset.
// Spec 04: every asset file has a sibling "<name>.meta" JSON holding uuid,
// path, type, deps and version. JSON-serializable via banal::Json.
#include <banal/asset/UUID.hpp>
#include <banal/core/Json.hpp>
#include <string>
#include <vector>

namespace banal {

struct AssetMeta {
    UUID uuid;                          // stable identity, survives renames
    std::string path;                   // project-relative path of the source file
    std::string type;                   // e.g. "Text", "Json", "Binary", "Prefab"
    std::vector<std::string> deps;      // referenced asset paths (dependencies)
    i32 version = 1;                    // meta schema version for migrations

    Json ToJson() const;
    static AssetMeta FromJson(const Json& json);

    // Read/write the sidecar file "<path>.meta". Creates the UUID if the
    // file does not exist yet (first import). Throws on IO/parse errors.
    static AssetMeta LoadOrCreate(const std::string& metaPath);
    void Save(const std::string& metaPath) const;
};

} // namespace banal