#pragma once
// banal/asset/Importer.hpp — importer interface: source file -> Asset.
// Spec 04 (importers). An importer claims an extension and produces the
// in-memory payload; AssetManager drives import + .meta creation.
#include <banal/asset/Asset.hpp>
#include <memory>
#include <string>

namespace banal {

class Importer {
public:
    virtual ~Importer() = default;

    // Extension this importer claims, lowercase without the dot ("json").
    virtual const std::string& Extension() const = 0;

    // Import the file at absPath. Throws std::runtime_error on failure.
    virtual std::unique_ptr<Asset> Import(const std::string& absPath) const = 0;
};

// Built-in importers.
std::unique_ptr<Importer> CreateTextImporter();   // .txt and friends
std::unique_ptr<Importer> CreateJsonImporter();   // .json
std::unique_ptr<Importer> CreateBinaryImporter(); // .bin (fallback for unknown)
std::unique_ptr<Importer> CreatePrefabImporter(); // .prefab

} // namespace banal