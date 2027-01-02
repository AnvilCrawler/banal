#pragma once
// banal/asset/AssetManager.hpp — load/save assets by handle, cache by handle,
// sidecar .meta management, importer registry, derived-data cache.
// Spec 04 (managers). Single manager per project root for this milestone.
#include <banal/asset/Asset.hpp>
#include <banal/asset/AssetHandle.hpp>
#include <banal/asset/AssetMeta.hpp>
#include <banal/asset/DerivedDataCache.hpp>
#include <banal/asset/Importer.hpp>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <unordered_map>
#include <vector>

namespace banal {

class AssetManager {
public:
    // rootDir is the project asset root; .meta files live next to sources,
    // derived data under <rootDir>/Derived.
    explicit AssetManager(std::string rootDir);
    ~AssetManager();

    const std::string& RootDir() const { return m_rootDir; }

    // Importers. Register before first load; extensions are lowercase,
    // no dot. Unknown extensions fall back to the binary importer.
    void RegisterImporter(std::unique_ptr<Importer> importer);

    // Import (or re-import) the file at project-relative relPath. Creates or
    // updates the sidecar .meta, caches the payload, returns the handle.
    // Throws std::runtime_error on IO/import failure.
    AssetHandle ImportAsset(const std::string& relPath);

    // Load by handle: cache hit returns the cached asset; otherwise reads the
    // .meta, imports, and caches. Throws if the asset is missing or corrupt.
    Asset& Load(const AssetHandle& handle);

    // Typed access; throws std::runtime_error when the asset is not of type T.
    template<typename T>
    T& LoadAs(const AssetHandle& handle) {
        Asset& asset = Load(handle);
        T* typed = dynamic_cast<T*>(&asset);
        if (!typed)
            throw std::runtime_error("Asset at '" + asset.Path() + "' is not a " +
                                     std::string(typeid(T).name()));
        return *typed;
    }

    // Save an asset back to its source path and refresh the .meta. The
    // payload is whatever the asset currently holds.
    void Save(const AssetHandle& handle);

    // Drop the cached payload (meta and derived data stay).
    void Unload(const AssetHandle& handle);

    bool IsLoaded(const AssetHandle& handle) const;
    const AssetMeta& GetMeta(const AssetHandle& handle) const;
    AssetHandle FindByPath(const std::string& relPath) const;

    // Derived-data cache access (keyed by asset handle + tag).
    DerivedDataCache& DerivedCache() { return m_derivedCache; }
    std::vector<u8> GetDerivedData(const AssetHandle& handle, const std::string& tag,
                                   std::vector<u8> (*producer)(const std::vector<u8>&));

    // All known assets (scanned from .meta files under the root).
    std::vector<AssetHandle> ScanAll() const;

    // Resolve an absolute source path for a project-relative path.
    std::string Resolve(const std::string& relPath) const;

private:
    // Importer for an extension (lowercase, no dot); falls back to "bin".
    const Importer* FindImporter(const std::string& ext) const;

    std::string m_rootDir;
    std::map<std::string, std::unique_ptr<Importer>> m_importers; // extension -> importer
    mutable std::unordered_map<UUID, AssetMeta> m_metaByUuid;
    mutable std::unordered_map<std::string, UUID> m_uuidByPath;  // relPath -> uuid
    mutable std::unordered_map<UUID, std::shared_ptr<Asset>> m_cache; // handle -> payload
    DerivedDataCache m_derivedCache;
};

} // namespace banal