// banal/asset/src/AssetManager.cpp — load/save/cache orchestration.
#include <banal/asset/AssetManager.hpp>
#include <banal/core/Logging.hpp>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace banal {
namespace fs = std::filesystem;

AssetManager::AssetManager(std::string rootDir)
    : m_rootDir(std::move(rootDir)), m_derivedCache(m_rootDir) {
    std::error_code ec;
    fs::create_directories(m_rootDir, ec);
    // Default importers; callers may register more (or override by extension).
    RegisterImporter(CreateTextImporter());
    RegisterImporter(CreateJsonImporter());
    RegisterImporter(CreateBinaryImporter());
    RegisterImporter(CreatePrefabImporter());
}

AssetManager::~AssetManager() = default;

void AssetManager::RegisterImporter(std::unique_ptr<Importer> importer) {
    if (!importer)
        throw std::runtime_error("AssetManager: null importer");
    m_importers[importer->Extension()] = std::move(importer);
}

std::string AssetManager::Resolve(const std::string& relPath) const {
    return (fs::path(m_rootDir) / relPath).string();
}

const Importer* AssetManager::FindImporter(const std::string& ext) const {
    auto it = m_importers.find(ext);
    if (it != m_importers.end())
        return it->second.get();
    it = m_importers.find("bin");
    if (it != m_importers.end())
        return it->second.get();
    throw std::runtime_error("AssetManager: no importer registered for '" + ext + "'");
}

AssetHandle AssetManager::ImportAsset(const std::string& relPath) {
    const std::string absPath = Resolve(relPath);
    if (!fs::exists(absPath))
        throw std::runtime_error("AssetManager: asset not found: '" + relPath + "'");

    // Pick an importer by extension; fall back to binary.
    std::string extLower = fs::path(absPath).extension().string();
    if (!extLower.empty() && extLower[0] == '.')
        extLower = extLower.substr(1);
    for (char& c : extLower)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const Importer* importer = FindImporter(extLower);

    std::unique_ptr<Asset> asset = importer->Import(absPath);
    asset->SetPath(relPath);

    // Sidecar .meta: load or create, then refresh type/path and persist.
    const std::string metaPath = absPath + ".meta";
    AssetMeta meta = AssetMeta::LoadOrCreate(metaPath);
    meta.path = relPath;
    meta.type = asset->Type();
    meta.Save(metaPath);

    // Replace any prior cache entry for this path/uuid.
    auto existing = m_uuidByPath.find(relPath);
    if (existing != m_uuidByPath.end())
        m_metaByUuid.erase(existing->second);
    m_uuidByPath[relPath] = meta.uuid;
    m_metaByUuid[meta.uuid] = meta;
    m_cache[meta.uuid] = std::shared_ptr<Asset>(std::move(asset));

    bs_debug("AssetManager: imported '" + relPath + "' as " + meta.uuid.ToString());
    return AssetHandle(meta.uuid);
}

Asset& AssetManager::Load(const AssetHandle& handle) {
    auto cached = m_cache.find(handle.GetUUID());
    if (cached != m_cache.end())
        return *cached->second;

    auto metaIt = m_metaByUuid.find(handle.GetUUID());
    if (metaIt == m_metaByUuid.end())
        throw std::runtime_error("AssetManager: unknown asset handle " +
                                 handle.GetUUID().ToString());
    const AssetMeta& meta = metaIt->second;
    const std::string absPath = Resolve(meta.path);
    if (!fs::exists(absPath))
        throw std::runtime_error("AssetManager: asset file missing: '" + meta.path + "'");

    std::string extLower = fs::path(absPath).extension().string();
    if (!extLower.empty() && extLower[0] == '.')
        extLower = extLower.substr(1);
    for (char& c : extLower)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const Importer* importer = FindImporter(extLower);
    std::unique_ptr<Asset> asset = importer->Import(absPath);
    asset->SetPath(meta.path);
    m_cache[handle.GetUUID()] = std::shared_ptr<Asset>(std::move(asset));
    return *m_cache[handle.GetUUID()];
}

void AssetManager::Save(const AssetHandle& handle) {
    auto metaIt = m_metaByUuid.find(handle.GetUUID());
    if (metaIt == m_metaByUuid.end())
        throw std::runtime_error("AssetManager: cannot save unknown handle " +
                                 handle.GetUUID().ToString());
    const AssetMeta& meta = metaIt->second;
    const Asset& asset = Load(handle);

    const std::string absPath = Resolve(meta.path);
    std::ofstream file(absPath, std::ios::binary | std::ios::trunc);
    if (!file)
        throw std::runtime_error("AssetManager: cannot write '" + meta.path + "'");
    const std::vector<u8> bytes = asset.RawBytes();
    if (!bytes.empty())
        file.write(reinterpret_cast<const char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (!file)
        throw std::runtime_error("AssetManager: write failed for '" + meta.path + "'");

    // Refresh the sidecar meta (type may have changed; deps untouched here).
    AssetMeta updated = meta;
    updated.type = asset.Type();
    updated.Save(absPath + ".meta");
    m_metaByUuid[handle.GetUUID()] = updated;
    bs_debug("AssetManager: saved '" + meta.path + "'");
}

void AssetManager::Unload(const AssetHandle& handle) {
    m_cache.erase(handle.GetUUID());
}

bool AssetManager::IsLoaded(const AssetHandle& handle) const {
    return m_cache.find(handle.GetUUID()) != m_cache.end();
}

const AssetMeta& AssetManager::GetMeta(const AssetHandle& handle) const {
    auto it = m_metaByUuid.find(handle.GetUUID());
    if (it == m_metaByUuid.end())
        throw std::runtime_error("AssetManager: unknown handle " +
                                 handle.GetUUID().ToString());
    return it->second;
}

AssetHandle AssetManager::FindByPath(const std::string& relPath) const {
    auto it = m_uuidByPath.find(relPath);
    if (it == m_uuidByPath.end())
        return AssetHandle();
    return AssetHandle(it->second);
}

std::vector<u8> AssetManager::GetDerivedData(
    const AssetHandle& handle, const std::string& tag,
    std::vector<u8> (*producer)(const std::vector<u8>&)) {
    const Asset& asset = Load(handle);
    return m_derivedCache.GetOrCompute(tag, asset.RawBytes(), producer);
}

std::vector<AssetHandle> AssetManager::ScanAll() const {
    std::vector<AssetHandle> handles;
    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(m_rootDir, ec)) {
        if (!entry.is_regular_file())
            continue;
        const std::string path = entry.path().string();
        if (path.size() >= 5 && path.compare(path.size() - 5, 5, ".meta") == 0)
            continue;
        // Relative path from the root, forward slashes.
        std::string rel = fs::relative(entry.path(), m_rootDir, ec).generic_string();
        auto it = m_uuidByPath.find(rel);
        if (it == m_uuidByPath.end()) {
            // Not yet imported in this session: load its meta so the handle
            // is known (meta must exist; orphan sources are skipped).
            AssetMeta meta;
            try {
                meta = AssetMeta::LoadOrCreate(path + ".meta");
            } catch (const std::exception&) {
                continue;
            }
            if (!meta.uuid.IsValid())
                continue;
            m_uuidByPath[rel] = meta.uuid;
            m_metaByUuid[meta.uuid] = meta;
        }
        handles.emplace_back(m_uuidByPath.at(rel));
    }
    return handles;
}

} // namespace banal