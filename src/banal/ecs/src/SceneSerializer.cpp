// banal/ecs/src/SceneSerializer.cpp — .banalscene save/load (spec 05).
#include <banal/ecs/SceneSerializer.hpp>

#include <banal/ecs/FileUtil.hpp>
#include <banal/ecs/Scene.hpp>

#include <utility>

namespace banal::ecs {
namespace {

std::string ErrorOr(std::string* outError, const std::string& message) {
    if (outError != nullptr) {
        *outError = message;
    }
    return message;
}

// The settings block is plain reflection: the same registry that drives the
// inspector and RPC writes the scene's ambient colour and gravity (spec 03).
Json SerializeSettings(const SceneSettings& settings) {
    const TypeReflection* reflection = ReflectionRegistry::Get().Find("SceneSettings");
    if (reflection == nullptr) {
        bs_error("SceneSerializer: SceneSettings is not reflected");
        return Json(std::map<std::string, Json>{});
    }
    return Serialize(&settings, *reflection);
}

void DeserializeSettings(Scene& scene, const Json& json) {
    if (!json.isObject()) {
        return;
    }
    const TypeReflection* reflection = ReflectionRegistry::Get().Find("SceneSettings");
    if (reflection == nullptr) {
        bs_error("SceneSerializer: SceneSettings is not reflected");
        return;
    }
    SceneSettings& settings = scene.GetSettings();
    DeserializeInto(&settings, *reflection, json);
}

Json OverrideToJson(const PrefabOverrideRecord& record) {
    Json json(std::map<std::string, Json>{});
    json.set("instanceId", Json(record.instanceId));
    json.set("path", Json(record.path));
    json.set("component", Json(record.component));
    json.set("field", Json(record.field));
    json.set("value", record.value);
    return json;
}

PrefabOverrideRecord OverrideFromJson(const Json& json) {
    PrefabOverrideRecord record;
    if (json["instanceId"].isString()) {
        record.instanceId = json["instanceId"].asString();
    }
    if (json["path"].isString()) {
        record.path = json["path"].asString();
    }
    if (json["component"].isString()) {
        record.component = json["component"].asString();
    }
    if (json["field"].isString()) {
        record.field = json["field"].asString();
    }
    record.value = json["value"];
    return record;
}

} // namespace

// ---------------------------------------------------------------------------
// node format (shared with the prefab asset)
// ---------------------------------------------------------------------------

Json SceneSerializer::BuildNode(const Scene& scene, Entity entity) {
    Json node(std::map<std::string, Json>{});

    Json components(std::map<std::string, Json>{});
    // GetComponentNames returns registry (alphabetical) order and Json::dump
    // sorts object keys, so the file does not depend on storage order.
    for (const std::string& componentName : scene.GetComponentNames(entity)) {
        const Json values = scene.SerializeComponent(entity, componentName);
        if (values.isObject()) {
            components.set(componentName, values);
        }
    }
    node.set("components", components);

    Json children(std::vector<Json>{});
    for (const Entity child : scene.GetChildren(entity)) {
        children.push_back(BuildNode(scene, child));
    }
    node.set("children", children);

    return node;
}

Entity SceneSerializer::ApplyNode(Scene& scene, const Json& node, Entity parent,
                                  std::string* outError) {
    if (!node.isObject()) {
        ErrorOr(outError, "scene node is not an object");
        return Entity();
    }

    std::string name;
    const Json components = node["components"];
    const bool hasName = components.isObject() && components["Name"].isObject() &&
                         components["Name"]["value"].isString();
    if (hasName) {
        name = components["Name"]["value"].asString();
    }

    const Entity entity = scene.CreateEntity(name);
    if (!entity.IsValid()) {
        ErrorOr(outError, "failed to create an entity while loading");
        return Entity();
    }

    if (components.isObject()) {
        // Object iteration is sorted by component name: the same component is
        // always attached at the same point, and PrefabInstance — which sorts
        // near the end — is simply attached like any other component.
        for (const auto& [componentName, values] : components.asObject()) {
            if (!values.isObject()) {
                ErrorOr(outError, "component '" + componentName + "' is not an object");
                scene.DestroyEntityImmediate(entity);
                return Entity();
            }
            if (!scene.AddComponentFromJson(entity, componentName, values)) {
                // Unknown or stale component names are a warning, not a failure:
                // a scene saved by a newer build still loads its other entities.
                bs_warn("SceneSerializer: skipping unknown component '" + componentName + "'");
            }
        }
    }

    if (parent.IsValid()) {
        scene.SetParent(entity, parent);
    }

    // An instance is re-registered from its own tag so that override revert and
    // propagation work on a loaded scene exactly as on a freshly instantiated
    // one. Only the subtree root is registered (the tag is on every node).
    if (scene.HasComponentByName(entity, "PrefabInstance")) {
        const std::string instanceId = scene.GetPrefabInstanceId(entity);
        const bool parentSameInstance =
            parent.IsValid() && scene.GetPrefabInstanceId(parent) == instanceId;
        if (!instanceId.empty() && !parentSameInstance) {
            const Json tag = components["PrefabInstance"];
            scene.RegisterPrefabInstance(instanceId,
                                         tag["assetPath"].isString() ? tag["assetPath"].asString()
                                                                     : std::string(),
                                         tag["assetUuid"].isString() ? tag["assetUuid"].asString()
                                                                     : std::string(),
                                         entity);
        }
    }

    const Json children = node["children"];
    if (children.isArray()) {
        for (const Json& child : children.asArray()) {
            if (ApplyNode(scene, child, entity, outError) == Entity()) {
                const std::string message =
                    outError != nullptr ? *outError : std::string("child node failed");
                ErrorOr(outError, "while loading '" + name + "': " + message);
                scene.DestroyEntityImmediate(entity);
                return Entity();
            }
        }
    }

    return entity;
}

// ---------------------------------------------------------------------------
// format gate and migration
// ---------------------------------------------------------------------------

bool SceneSerializer::ValidateDocument(const Json& document, std::string* outError) {
    if (!document.isObject()) {
        ErrorOr(outError, "scene file is not a JSON object");
        return false;
    }
    if (!document["format"].isString() || document["format"].asString() != kFormat) {
        ErrorOr(outError, std::string("not a ") + kFormat + " file");
        return false;
    }
    if (!document["version"].isInt()) {
        ErrorOr(outError, "scene file has no integer 'version'");
        return false;
    }
    const i32 version = static_cast<i32>(document["version"].asInt());
    if (version > kCurrentVersion) {
        ErrorOr(outError, "scene file version " + std::to_string(version) +
                              " is newer than this build supports (" +
                              std::to_string(kCurrentVersion) + ")");
        return false;
    }
    if (!document["entities"].isArray()) {
        ErrorOr(outError, "scene file has no 'entities' array");
        return false;
    }
    return true;
}

bool SceneSerializer::UpgradeDocument(Json& document, std::string* outError) {
    if (!document.isObject()) {
        ErrorOr(outError, "scene file is not a JSON object");
        return false;
    }
    // v1 is the first published version, so the only migration path today is a
    // pre-versioned prototype document: it had the same keys, no format header.
    if (!document.contains("version") && document["entities"].isArray()) {
        document.set("format", Json(std::string(kFormat)));
        document.set("version", Json(static_cast<i64>(kCurrentVersion)));
        bs_info("SceneSerializer: migrated an unversioned scene to v1");
    }
    (void)outError;
    return ValidateDocument(document, outError);
}

// ---------------------------------------------------------------------------
// save / load
// ---------------------------------------------------------------------------

std::string SceneSerializer::SaveToString(const Scene& scene) {
    Json document(std::map<std::string, Json>{});
    document.set("format", Json(std::string(kFormat)));
    document.set("version", Json(static_cast<i64>(kCurrentVersion)));
    document.set("settings", SerializeSettings(scene.GetSettings()));
    document.set("name", Json(scene.GetName()));

    // Roots in canonical order, children in insertion order: the file order is
    // the order entities are created in on load, hence the update order.
    Json entities(std::vector<Json>{});
    for (const Entity root : scene.GetRoots()) {
        entities.push_back(BuildNode(scene, root));
    }
    document.set("entities", entities);

    Json prefabs(std::map<std::string, Json>{});
    Json dirty(std::vector<Json>{});
    for (const std::string& source : scene.GetDirtyPrefabSources()) {
        dirty.push_back(Json(source));
    }
    prefabs.set("dirtySources", dirty);

    Json overrides(std::vector<Json>{});
    for (const PrefabOverrideRecord& record : scene.GetPrefabOverrideRecords()) {
        overrides.push_back(OverrideToJson(record));
    }
    prefabs.set("overrides", overrides);
    document.set("prefabs", prefabs);

    return document.dump();
}

bool SceneSerializer::SaveToFile(const Scene& scene, const std::string& path,
                                 std::string* outError) {
    if (!file::WriteAllText(path, SaveToString(scene))) {
        ErrorOr(outError, "could not write '" + path + "'");
        return false;
    }
    return true;
}

Ref<Scene> SceneSerializer::LoadFromString(const std::string& text, std::string* outError) {
    Json document(nullptr);
    try {
        document = Json::parse(text);
    } catch (const std::exception& error) {
        ErrorOr(outError, std::string("scene file is not valid JSON: ") + error.what());
        return nullptr;
    }
    if (!UpgradeDocument(document, outError)) {
        return nullptr;
    }

    auto scene = Ref<Scene>::Create(std::string("Scene"));

    // Entities first: creation order is the file order, which is what makes the
    // loaded scene iterate and save identically to the one that wrote it.
    for (const Json& node : document["entities"].asArray()) {
        if (ApplyNode(*scene, node, Entity(), outError) == Entity()) {
            const std::string message =
                outError != nullptr && !outError->empty() ? *outError : std::string("entity failed");
            ErrorOr(outError, "entity load failed: " + message);
            return nullptr;
        }
    }

    DeserializeSettings(*scene, document["settings"]);
    if (document.contains("name")) {
        scene->SetName(document["name"].asString());
    } else if (scene->GetSettings().name.empty()) {
        scene->SetName("Scene");
    } else {
        scene->SetName(scene->GetSettings().name);
    }

    const Json prefabs = document["prefabs"];
    if (prefabs.isObject()) {
        const Json overrides = prefabs["overrides"];
        if (overrides.isArray()) {
            std::vector<PrefabOverrideRecord> records;
            records.reserve(overrides.size());
            for (const Json& entry : overrides.asArray()) {
                records.push_back(OverrideFromJson(entry));
            }
            scene->SetPrefabOverrideRecords(records);
        }
        const Json dirty = prefabs["dirtySources"];
        if (dirty.isArray()) {
            std::vector<std::string> sources;
            sources.reserve(dirty.size());
            for (const Json& entry : dirty.asArray()) {
                if (entry.isString()) {
                    sources.push_back(entry.asString());
                }
            }
            // A scene that was saved with propagation pending stays pending:
            // the editor propagates on the next update, not during load.
            scene->SetDirtyPrefabSources(sources);
        }
    }

    return scene;
}

Ref<Scene> SceneSerializer::LoadFromFile(const std::string& path, std::string* outError) {
    std::string text;
    if (!file::ReadAllText(path, text)) {
        ErrorOr(outError, "could not read '" + path + "'");
        return nullptr;
    }
    Ref<Scene> scene = LoadFromString(text, outError);
    if (scene != nullptr && outError != nullptr) {
        outError->clear();
    }
    return scene;
}

Ref<Scene> SceneSerializer::Clone(const Scene& scene) {
    std::string error;
    Ref<Scene> copy = LoadFromString(SaveToString(scene), &error);
    if (copy == nullptr) {
        bs_error("SceneSerializer::Clone failed: " + error);
    }
    return copy;
}

} // namespace banal::ecs
