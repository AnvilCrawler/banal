#pragma once
// banal/rpc/commands/Helpers.hpp — shared helpers for the RPC command groups
// (spec 11). Parameter extraction and entity lookup are the same everywhere, so
// they live here instead of being re-typed per command.
#include <banal/rpc/BanalContext.hpp>
#include <banal/rpc/Command.hpp>

#include <banal/ecs/Components.hpp>
#include <banal/ecs/ComponentRegistry.hpp>
#include <banal/ecs/ECS.hpp>

#include <stdexcept>
#include <string>

namespace banal::rpc::cmd {

// Throw a JSON-RPC-style invalid-params error when a required key is missing or
// the wrong type. Commands catch nothing here; the RPC layer maps the exception
// to a JSON-RPC InvalidParams error.
inline const banal::Json& Require(const banal::Json& params, const std::string& key) {
    if (!params.isObject() || !params.contains(key)) {
        throw std::runtime_error("missing required parameter: " + key);
    }
    return params[key];
}

inline std::string RequireString(const banal::Json& params, const std::string& key) {
    const banal::Json& v = Require(params, key);
    if (!v.isString()) {
        throw std::runtime_error("parameter '" + key + "' must be a string");
    }
    return v.asString();
}

inline i64 RequireInt(const banal::Json& params, const std::string& key) {
    const banal::Json& v = Require(params, key);
    if (!v.isInt()) {
        throw std::runtime_error("parameter '" + key + "' must be an integer");
    }
    return v.asInt();
}

inline std::string GetString(const banal::Json& params, const std::string& key,
                             const std::string& def) {
    if (params.isObject() && params.contains(key) && params[key].isString()) {
        return params[key].asString();
    }
    return def;
}

// Entity names live in the Scene's Name component, not on the Entity handle.
// Returns "" for a dead/invalid entity.
inline std::string EntityName(const banal::ecs::Scene& scene, const banal::ecs::Entity& entity) {
    if (!entity.IsValid() || !scene.IsAlive(entity)) {
        return "";
    }
    if (const banal::ecs::Name* name = scene.GetComponent<banal::ecs::Name>(entity)) {
        return name->value;
    }
    return "";
}

// Sets an entity's Name component (non-const scene). Returns false if the
// entity is dead.
inline bool SetEntityName(banal::ecs::Scene& scene, const banal::ecs::Entity& entity,
                          const std::string& name) {
    if (!entity.IsValid() || !scene.IsAlive(entity)) {
        return false;
    }
    scene.GetComponent<banal::ecs::Name>(entity)->value = name;
    return true;
}

// RPC entity identifiers are 1-based: the raw EnTT identifier is opaque and the
// first live entity has id 0, but JSON callers use 0 as "missing"/"invalid".
// Commands therefore expose raw + 1 and map incoming positive ids back to raw.
inline i64 RpcEntityId(const banal::ecs::Entity& entity) {
    return entity.IsValid() ? static_cast<i64>(entity.GetId()) + 1 : -1;
}

inline banal::ecs::Entity EntityFromRpcId(i64 id) {
    if (id <= 0 || id > static_cast<i64>(0xFFFFFFFFu)) {
        return banal::ecs::Entity();
    }
    return banal::ecs::Entity(static_cast<u32>(id - 1));
}

// Look up an entity by id (integer) or name (string). Prefers id when both are
// present. Returns a valid entity or throws.
inline banal::ecs::Entity GetEntity(banal::ecs::Scene& scene, const banal::Json& params) {
    if (params.contains("id") && params["id"].isInt()) {
        const i64 rpcId = params["id"].asInt();
        const banal::ecs::Entity entity = EntityFromRpcId(rpcId);
        if (!entity.IsValid()) {
            throw std::runtime_error("entity not found: id=" + std::to_string(rpcId));
        }
        for (const banal::ecs::Entity& e : scene.GetEntities()) {
            if (e == entity) {
                return e;
            }
        }
        throw std::runtime_error("entity not found: id=" + std::to_string(rpcId));
    }
    if (params.contains("name") && params["name"].isString()) {
        const std::string name = params["name"].asString();
        for (const banal::ecs::Entity& e : scene.GetEntities()) {
            if (EntityName(scene, e) == name) {
                return e;
            }
        }
        throw std::runtime_error("entity not found: name=" + name);
    }
    throw std::runtime_error("entity lookup requires 'id' or 'name'");
}

// Serialize one entity to a Json object (id, name, components with values).
inline banal::Json EntityToJson(const banal::ecs::Scene& scene, const banal::ecs::Entity& entity) {
    banal::Json j;
    j.set("id", banal::Json(RpcEntityId(entity)));
    j.set("name", banal::Json(EntityName(scene, entity)));
    const auto& names = scene.GetComponentNames(entity);
    banal::Json components = banal::Json(std::vector<banal::Json>{});
    for (const std::string& name : names) {
        banal::Json comp = banal::Json(std::map<std::string, banal::Json>{});
        comp.set("name", banal::Json(name));
        comp.set("value", scene.SerializeComponent(entity, name));
        components.push_back(std::move(comp));
    }
    j.set("components", std::move(components));
    return j;
}

// The type-erased component registry (string-addressable component ops).
inline banal::ecs::ComponentRegistry& Components() {
    return banal::ecs::ComponentRegistry::Get();
}

// Wrap a command body so validation errors (thrown by the Require* helpers
// above) and subsystem errors (asset IO, missing files, ...) come back as
// normal Fail results instead of propagating out of the registry. The RPC
// layer still maps throws to InvalidParams for the older groups; the newer
// families use this so every failure is a plain ok=false result.
template<typename TFunc>
CommandResult Guard(TFunc&& body) {
    try {
        return body();
    } catch (const std::exception& e) {
        return CommandResult::Fail(e.what());
    }
}

} // namespace banal::rpc::cmd
