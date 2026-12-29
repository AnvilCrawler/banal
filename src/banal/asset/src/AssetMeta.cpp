// banal/asset/src/AssetMeta.cpp — sidecar .meta JSON load/save.
#include <banal/asset/AssetMeta.hpp>
#include <banal/core/Logging.hpp>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace banal {

Json AssetMeta::ToJson() const {
    Json json;
    json.set("uuid", uuid.ToString());
    json.set("path", path);
    json.set("type", type);
    json.set("version", static_cast<i64>(version));
    Json deps = Json(std::vector<Json>{});
    for (const std::string& dep : this->deps)
        deps.push_back(Json(dep));
    json.set("deps", deps);
    return json;
}

AssetMeta AssetMeta::FromJson(const Json& json) {
    AssetMeta meta;
    if (!json.contains("uuid") || !json["uuid"].isString())
        throw std::runtime_error("AssetMeta: missing 'uuid'");
    meta.uuid = UUID::FromString(json["uuid"].asString());
    if (json.contains("path") && json["path"].isString())
        meta.path = json["path"].asString();
    if (json.contains("type") && json["type"].isString())
        meta.type = json["type"].asString();
    if (json.contains("version") && json["version"].isInt())
        meta.version = static_cast<i32>(json["version"].asInt());
    if (json.contains("deps") && json["deps"].isArray()) {
        for (const Json& dep : json["deps"].asArray())
            if (dep.isString()) meta.deps.push_back(dep.asString());
    }
    return meta;
}

AssetMeta AssetMeta::LoadOrCreate(const std::string& metaPath) {
    std::ifstream file(metaPath);
    if (file) {
        std::stringstream buffer;
        buffer << file.rdbuf();
        file.close();
        Json json = Json::parse(buffer.str());
        AssetMeta meta = FromJson(json);
        if (meta.path.empty())
            throw std::runtime_error("AssetMeta: '" + metaPath + "' missing 'path'");
        return meta;
    }
    // First import: mint a UUID; the caller fills in path/type and saves.
    AssetMeta meta;
    meta.uuid = UUID::CreateRandom();
    meta.version = 1;
    return meta;
}

void AssetMeta::Save(const std::string& metaPath) const {
    std::ofstream file(metaPath, std::ios::trunc);
    if (!file)
        throw std::runtime_error("AssetMeta: cannot write '" + metaPath + "'");
    file << ToJson().dump();
    file.close();
    if (!file)
        throw std::runtime_error("AssetMeta: write failed for '" + metaPath + "'");
}

} // namespace banal