// banal/asset/src/Importers.cpp — built-in importers for text/json/binary/prefab.
#include <banal/asset/Importer.hpp>
#include <banal/core/Json.hpp>
#include <banal/core/Logging.hpp>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace banal {

namespace {

std::string ReadAllBytes(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("Importer: cannot open '" + path + "'");
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

std::string LowercaseExtension(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos)
        return {};
    std::string ext = path.substr(dot + 1);
    for (char& c : ext)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

class TextImporter : public Importer {
public:
    const std::string& Extension() const override { return m_ext; }
    std::unique_ptr<Asset> Import(const std::string& absPath) const override {
        auto asset = std::make_unique<TextAsset>();
        asset->m_text = ReadAllBytes(absPath);
        asset->SetPath(absPath);
        return asset;
    }
    std::string m_ext = "txt";
};

class JsonImporter : public Importer {
public:
    const std::string& Extension() const override { return m_ext; }
    std::unique_ptr<Asset> Import(const std::string& absPath) const override {
        auto asset = std::make_unique<JsonAsset>();
        const std::string text = ReadAllBytes(absPath);
        asset->m_json = Json::parse(text);
        asset->SetPath(absPath);
        return asset;
    }
    std::string m_ext = "json";
};

class BinaryImporter : public Importer {
public:
    const std::string& Extension() const override { return m_ext; }
    std::unique_ptr<Asset> Import(const std::string& absPath) const override {
        auto asset = std::make_unique<BinaryAsset>();
        const std::string text = ReadAllBytes(absPath);
        asset->m_data.assign(text.begin(), text.end());
        asset->SetPath(absPath);
        return asset;
    }
    std::string m_ext = "bin";
};

class PrefabImporter : public Importer {
public:
    const std::string& Extension() const override { return m_ext; }
    std::unique_ptr<Asset> Import(const std::string& absPath) const override {
        auto asset = std::make_unique<PrefabAsset>();
        const std::string text = ReadAllBytes(absPath);
        asset->m_root = Json::parse(text);
        if (asset->m_root.contains("name") && asset->m_root["name"].isString())
            asset->m_name = asset->m_root["name"].asString();
        asset->SetPath(absPath);
        return asset;
    }
    std::string m_ext = "prefab";
};

} // namespace

std::unique_ptr<Importer> CreateTextImporter() { return std::make_unique<TextImporter>(); }
std::unique_ptr<Importer> CreateJsonImporter() { return std::make_unique<JsonImporter>(); }
std::unique_ptr<Importer> CreateBinaryImporter() { return std::make_unique<BinaryImporter>(); }
std::unique_ptr<Importer> CreatePrefabImporter() { return std::make_unique<PrefabImporter>(); }

} // namespace banal