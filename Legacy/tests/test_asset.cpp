// tests/test_asset.cpp — asset system tests (spec 04, milestone M2).
// Covers UUID handles, sidecar .meta, AssetManager load/save/cache,
// importers, derived-data cache and the pak packer.
#include "test_harness.hpp"
#include <banal/asset/Asset.hpp>
#include <banal/asset/AssetHandle.hpp>
#include <banal/asset/AssetManager.hpp>
#include <banal/asset/AssetMeta.hpp>
#include <banal/asset/DerivedDataCache.hpp>
#include <banal/asset/Importer.hpp>
#include <banal/asset/PakPacker.hpp>
#include <banal/asset/UUID.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>

namespace fs = std::filesystem;
using namespace banal;

namespace {

// Producer call counter for the derived-data cache test (must be at namespace
// scope so the producer lambda stays convertible to a function pointer).
int g_producerCalls = 0;

fs::path TestRoot() {
    fs::path root = fs::temp_directory_path() / "banal_asset_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "assets", ec);
    return root;
}

void WriteFile(const fs::path& path, const std::string& content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream file(path, std::ios::binary);
    file << content;
}

void RemoveTree(const fs::path& path) {
    std::error_code ec;
    fs::remove_all(path, ec);
}

std::string ReadFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(file)),
                       std::istreambuf_iterator<char>());
}

} // namespace

BS_TEST_CASE(uuid_roundtrip) {
    UUID a = UUID::CreateRandom();
    BS_CHECK(a.IsValid());
    const std::string str = a.ToString();
    BS_CHECK_EQ(str.size(), size_t(36));
    BS_CHECK_EQ(str[8], '-');
    BS_CHECK_EQ(str[13], '-');
    BS_CHECK_EQ(str[18], '-');
    BS_CHECK_EQ(str[23], '-');
    // RFC 4122 version 4 marker.
    BS_CHECK_EQ(str[14], '4');
    BS_CHECK(UUID::FromString(str) == a);
    // Without dashes too.
    std::string noDash;
    for (char c : str)
        if (c != '-') noDash += c;
    BS_CHECK(UUID::FromString(noDash) == a);
    BS_CHECK(!UUID().IsValid()); // null UUID is invalid
    // Uniqueness over a batch.
    std::set<UUID> seen;
    for (int i = 0; i < 1000; ++i)
        seen.insert(UUID::CreateRandom());
    BS_CHECK_EQ(seen.size(), size_t(1000));
    // Malformed input throws.
    bool threw = false;
    try { UUID::FromString("nope"); } catch (const std::exception&) { threw = true; }
    BS_CHECK(threw);
}

BS_TEST_CASE(asset_meta_json) {
    AssetMeta meta;
    meta.uuid = UUID::CreateRandom();
    meta.path = "models/hero.mesh";
    meta.type = "Binary";
    meta.deps = {"textures/hero.png", "textures/hero_n.png"};
    meta.version = 3;

    const Json json = meta.ToJson();
    BS_CHECK(json.isObject());
    BS_CHECK_EQ(json["uuid"].asString(), meta.uuid.ToString());
    BS_CHECK_EQ(json["path"].asString(), meta.path);
    BS_CHECK_EQ(json["type"].asString(), meta.type);
    BS_CHECK_EQ(json["version"].asInt(), i64(3));
    BS_CHECK_EQ(json["deps"].size(), size_t(2));

    const AssetMeta back = AssetMeta::FromJson(json);
    BS_CHECK(back.uuid == meta.uuid);
    BS_CHECK_EQ(back.path, meta.path);
    BS_CHECK_EQ(back.type, meta.type);
    BS_CHECK_EQ(back.version, 3);
    BS_CHECK_EQ(back.deps.size(), size_t(2));
    BS_CHECK_EQ(back.deps[0], meta.deps[0]);
    BS_CHECK_EQ(back.deps[1], meta.deps[1]);
}

BS_TEST_CASE(asset_meta_sidecar_file) {
    const fs::path root = TestRoot();
    const fs::path metaPath = root / "assets" / "note.txt.meta";
    // LoadOrCreate on a missing file mints a fresh UUID.
    AssetMeta created = AssetMeta::LoadOrCreate(metaPath.string());
    BS_CHECK(created.uuid.IsValid());
    BS_CHECK_EQ(created.version, 1);
    created.path = "assets/note.txt";
    created.type = "Text";
    created.Save(metaPath.string());

    // Reloading returns the same UUID and fields; the file is valid JSON.
    AssetMeta loaded = AssetMeta::LoadOrCreate(metaPath.string());
    BS_CHECK(loaded.uuid == created.uuid);
    BS_CHECK_EQ(loaded.path, created.path);
    BS_CHECK_EQ(loaded.type, "Text");
    const Json json = Json::parse(ReadFile(metaPath));
    BS_CHECK(json.isObject());
    BS_CHECK_EQ(json["uuid"].asString(), created.uuid.ToString());
    RemoveTree(root);
}

BS_TEST_CASE(manager_import_load_cache) {
    const fs::path root = TestRoot();
    WriteFile(root / "assets" / "hello.txt", "hello world");
    WriteFile(root / "assets" / "data.json", R"({"a":1,"b":[2,3]})");
    WriteFile(root / "assets" / "blob.bin", std::string("\x00\x01\x02\x03", 4));
    WriteFile(root / "assets" / "hero.prefab",
              R"({"name":"Hero","components":[{"type":"Mesh"}]})");

    AssetManager manager(root.string());
    const AssetHandle text = manager.ImportAsset("assets/hello.txt");
    const AssetHandle json = manager.ImportAsset("assets/data.json");
    const AssetHandle binary = manager.ImportAsset("assets/blob.bin");
    const AssetHandle prefab = manager.ImportAsset("assets/hero.prefab");

    BS_CHECK(text.IsValid());
    BS_CHECK(json.IsValid());
    BS_CHECK(binary.IsValid());
    BS_CHECK(prefab.IsValid());
    BS_CHECK(text != json);

    // Sidecar .meta files exist with the right type.
    const Json textMeta = Json::parse(ReadFile(root / "assets" / "hello.txt.meta"));
    BS_CHECK_EQ(textMeta["type"].asString(), std::string("Text"));
    BS_CHECK_EQ(textMeta["uuid"].asString(), text.GetUUID().ToString());
    BS_CHECK_EQ(textMeta["path"].asString(), std::string("assets/hello.txt"));

    // Typed loads.
    const TextAsset& textAsset = manager.LoadAs<TextAsset>(text);
    BS_CHECK_EQ(textAsset.m_text, std::string("hello world"));
    const JsonAsset& jsonAsset = manager.LoadAs<JsonAsset>(json);
    BS_CHECK_EQ(jsonAsset.m_json["a"].asInt(), i64(1));
    BS_CHECK_EQ(jsonAsset.m_json["b"].size(), size_t(2));
    const BinaryAsset& binaryAsset = manager.LoadAs<BinaryAsset>(binary);
    BS_CHECK_EQ(binaryAsset.m_data.size(), size_t(4));
    BS_CHECK_EQ(binaryAsset.m_data[3], u8(3));
    const PrefabAsset& prefabAsset = manager.LoadAs<PrefabAsset>(prefab);
    BS_CHECK_EQ(prefabAsset.m_name, std::string("Hero"));
    BS_CHECK_EQ(prefabAsset.m_root["components"].size(), size_t(1));

    // Wrong type throws.
    bool threw = false;
    try { manager.LoadAs<JsonAsset>(text); } catch (const std::exception&) { threw = true; }
    BS_CHECK(threw);

    // Cache: second load returns the identical object; IsLoaded is true.
    BS_CHECK(manager.IsLoaded(text));
    BS_CHECK(&manager.Load(text) == &manager.LoadAs<TextAsset>(text));
    manager.Unload(text);
    BS_CHECK(!manager.IsLoaded(text));
    const Asset& reload = manager.Load(text);
    BS_CHECK_EQ(reload.Type(), std::string("Text"));

    // FindByPath and unknown handles.
    BS_CHECK(manager.FindByPath("assets/hello.txt") == text);
    BS_CHECK(!manager.FindByPath("assets/missing.txt").IsValid());
    threw = false;
    try { manager.Load(AssetHandle()); } catch (const std::exception&) { threw = true; }
    BS_CHECK(threw);

    RemoveTree(root);
}

BS_TEST_CASE(manager_save_roundtrip) {
    const fs::path root = TestRoot();
    WriteFile(root / "assets" / "note.txt", "first");
    AssetManager manager(root.string());
    const AssetHandle handle = manager.ImportAsset("assets/note.txt");
    BS_CHECK_EQ(manager.LoadAs<TextAsset>(handle).m_text, std::string("first"));

    // Mutate the cached payload and save.
    manager.LoadAs<TextAsset>(handle).m_text = "second";
    manager.Save(handle);
    BS_CHECK_EQ(ReadFile(root / "assets" / "note.txt"), std::string("second"));

    // A fresh manager (cold cache) loads the saved content and keeps the
    // same UUID via the sidecar .meta.
    AssetManager fresh(root.string());
    const AssetHandle again = fresh.ImportAsset("assets/note.txt");
    BS_CHECK(again == handle);
    BS_CHECK_EQ(fresh.LoadAs<TextAsset>(again).m_text, std::string("second"));

    RemoveTree(root);
}

BS_TEST_CASE(manager_scan_all) {
    const fs::path root = TestRoot();
    WriteFile(root / "assets" / "a.txt", "a");
    WriteFile(root / "assets" / "sub" / "b.json", "{}");
    AssetManager manager(root.string());
    manager.ImportAsset("assets/a.txt");
    const AssetHandle scannedB = manager.ImportAsset("assets/sub/b.json");

    const std::vector<AssetHandle> all = manager.ScanAll();
    BS_CHECK_EQ(all.size(), size_t(2));
    bool foundB = false;
    for (const AssetHandle& h : all)
        if (h == scannedB) foundB = true;
    BS_CHECK(foundB);

    // Scan also picks up assets imported by a previous session (meta exists,
    // cache cold).
    AssetManager fresh(root.string());
    const std::vector<AssetHandle> freshScan = fresh.ScanAll();
    BS_CHECK_EQ(freshScan.size(), size_t(2));
    bool foundA = false;
    for (const AssetHandle& h : freshScan) {
        if (fresh.GetMeta(h).path == "assets/a.txt") {
            foundA = true;
            BS_CHECK_EQ(fresh.LoadAs<TextAsset>(h).m_text, std::string("a"));
        }
    }
    BS_CHECK(foundA);

    RemoveTree(root);
}

BS_TEST_CASE(derived_data_cache) {
    const fs::path root = TestRoot();
    WriteFile(root / "assets" / "mesh.txt", "triangle data");
    AssetManager manager(root.string());
    const AssetHandle handle = manager.ImportAsset("assets/mesh.txt");

    g_producerCalls = 0;
    auto producer = [](const std::vector<u8>& source) {
        ++g_producerCalls;
        std::vector<u8> out;
        out.push_back(static_cast<u8>(source.size()));
        return out;
    };

    const std::vector<u8> first = manager.GetDerivedData(handle, "vertices", producer);
    BS_CHECK_EQ(g_producerCalls, 1);
    BS_CHECK_EQ(first.size(), size_t(1));
    BS_CHECK_EQ(first[0], u8(13)); // "triangle data" is 13 bytes

    // Second call is a cache hit: producer not invoked, same result.
    const std::vector<u8> second = manager.GetDerivedData(handle, "vertices", producer);
    BS_CHECK_EQ(g_producerCalls, 1);
    BS_CHECK(first == second);

    // Changing the source invalidates the entry (hash-keyed).
    WriteFile(root / "assets" / "mesh.txt", "much bigger triangle data");
    manager.Unload(handle);
    const std::vector<u8> third = manager.GetDerivedData(handle, "vertices", producer);
    BS_CHECK_EQ(g_producerCalls, 2);
    BS_CHECK_EQ(third[0], u8(25)); // "much bigger triangle data" is 25 bytes

    // Cache files live under <root>/Derived.
    BS_CHECK(fs::exists(root / "Derived"));
    RemoveTree(root);
}

BS_TEST_CASE(pak_roundtrip) {
    const fs::path root = TestRoot();
    const std::vector<PakEntry> entries = {
        {"assets/hello.txt", std::vector<u8>('h', 1000)}, // compressible
        {"assets/data.json", std::vector<u8>{'{', '"', 'a', '"', '}', '\n'}},
        {"assets/empty.bin", {}},
        {"assets/binary.bin", std::vector<u8>(256, 0xAB)},
    };
    const std::string pakPath = (root / "game.pak").string();
    PakPacker::Pack(pakPath, entries);
    BS_CHECK(fs::exists(pakPath));

    const std::vector<PakEntry> out = PakPacker::Unpack(pakPath);
    BS_CHECK_EQ(out.size(), entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        BS_CHECK_EQ(out[i].name, entries[i].name);
        BS_CHECK(out[i].data == entries[i].data);
    }

    // Corrupt magic is rejected.
    WriteFile(root / "bad.pak", "XXXX");
    bool threw = false;
    try { PakPacker::Unpack((root / "bad.pak").string()); }
    catch (const std::exception&) { threw = true; }
    BS_CHECK(threw);

    RemoveTree(root);
}

BS_TEST_CASE(custom_importer) {
    const fs::path root = TestRoot();
    WriteFile(root / "assets" / "level.map", "raw map bytes");
    AssetManager manager(root.string());
    // A custom importer for .map wins over the binary fallback.
    class MapImporter : public Importer {
    public:
        const std::string& Extension() const override { return m_ext; }
        std::unique_ptr<Asset> Import(const std::string& absPath) const override {
            auto asset = std::make_unique<TextAsset>();
            std::ifstream file(absPath);
            std::getline(file, asset->m_text);
            asset->SetPath(absPath);
            return asset;
        }
        std::string m_ext = "map";
    };
    manager.RegisterImporter(std::make_unique<MapImporter>());
    const AssetHandle handle = manager.ImportAsset("assets/level.map");
    const AssetMeta& meta = manager.GetMeta(handle);
    BS_CHECK_EQ(meta.type, std::string("Text"));
    BS_CHECK_EQ(manager.LoadAs<TextAsset>(handle).m_text, std::string("raw map bytes"));
    RemoveTree(root);
}