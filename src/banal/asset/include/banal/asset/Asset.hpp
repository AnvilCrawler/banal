#pragma once
// banal/asset/Asset.hpp — asset data containers and the base asset interface.
// Spec 04 (asset types). Minimal set for this milestone: Text, Json, Binary
// and a basic Prefab asset (propagation deferred to the prefab milestone).
#include <banal/asset/AssetHandle.hpp>
#include <banal/core/Json.hpp>
#include <string>
#include <vector>

namespace banal {

// Base for all loaded asset payloads. Type-erased behind AssetManager; the
// concrete subclass is recovered via Type() and a static_pointer_cast.
class Asset {
public:
    virtual ~Asset() = default;

    virtual const std::string& Type() const = 0;

    // Project-relative source path (set by the manager/importer).
    const std::string& Path() const { return m_path; }
    void SetPath(std::string path) { m_path = std::move(path); }

    // Source content hash used by the derived-data cache (FNV-1a over bytes).
    virtual std::vector<u8> RawBytes() const = 0;

protected:
    std::string m_path;
};

// Plain-text asset (.txt, .glsl, ...).
class TextAsset : public Asset {
public:
    static constexpr const char* kTypeName = "Text";
    const std::string& Type() const override { static const std::string t = kTypeName; return t; }
    std::vector<u8> RawBytes() const override {
        return std::vector<u8>(m_text.begin(), m_text.end());
    }
    std::string m_text;
};

// JSON asset (.json). Parsed once at load; dump() round-trips.
class JsonAsset : public Asset {
public:
    static constexpr const char* kTypeName = "Json";
    const std::string& Type() const override { static const std::string t = kTypeName; return t; }
    std::vector<u8> RawBytes() const override {
        const std::string dumped = m_json.dump();
        return std::vector<u8>(dumped.begin(), dumped.end());
    }
    Json m_json;
};

// Opaque binary asset (.bin, textures, meshes, ...).
class BinaryAsset : public Asset {
public:
    static constexpr const char* kTypeName = "Binary";
    const std::string& Type() const override { static const std::string t = kTypeName; return t; }
    std::vector<u8> RawBytes() const override { return m_data; }
    std::vector<u8> m_data;
};

// Basic prefab asset: a named JSON tree. Per-field override tracking and
// propagation land with the prefab milestone (spec 05); this is the storage
// type only.
class PrefabAsset : public Asset {
public:
    static constexpr const char* kTypeName = "Prefab";
    const std::string& Type() const override { static const std::string t = kTypeName; return t; }
    std::vector<u8> RawBytes() const override {
        const std::string dumped = m_root.dump();
        return std::vector<u8>(dumped.begin(), dumped.end());
    }
    std::string m_name;
    Json m_root; // object: { "name": ..., "components": [...] }
};

} // namespace banal