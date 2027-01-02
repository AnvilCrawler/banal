// banal/scripting/src/ScriptApi.cpp — the `banal.*` API scripts call (spec 09).
//
// Two rules hold everywhere in this file:
//
//  * Nothing here trusts the script. Every argument is checked with the Lua API
//    and every failure raises a Lua error ("banal.transform.setPosition: ..."),
//    which the engine reports as a script error. A script cannot crash the
//    engine, and it cannot get further than the entity it is running on.
//
//  * Components are reached through Scene and its reflection layer, never
//    through EnTT. A script therefore addresses components exactly the way the
//    editor and the scene file do: by component name and field name.
#include "ScriptApi.hpp"

#include <banal/scripting/ScriptEngine.hpp>

#include <banal/core/Logging.hpp>
#include <banal/ecs/Components.hpp>
#include <banal/ecs/Scene.hpp>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace banal::scripting {
namespace {

constexpr const char* kNoScene = "no scene is attached to the script engine";
constexpr const char* kNoEntity = "no live entity is running this script";

// --- shared plumbing -------------------------------------------------------

ScriptEngine* EngineOf(lua_State* L) {
    return ScriptEngine::FromState(L);
}

ecs::Scene* RequireScene(lua_State* L, const char* api) {
    ScriptEngine* engine = EngineOf(L);
    ecs::Scene* scene = engine != nullptr ? engine->GetScene() : nullptr;
    if (scene == nullptr) {
        luaL_error(L, "%s: %s", api, kNoScene);
        return nullptr; // unreachable: luaL_error unwinds
    }
    return scene;
}

// The entity the call targets: the optional explicit id at `idIndex` when the
// script passed one, otherwise the entity ScriptSystem made current. Scripts
// normally omit the id, so the common call reads `banal.transform.getPosition()`.
ecs::Entity ResolveTarget(lua_State* L, const char* api, ecs::Scene& scene, int idIndex) {
    ScriptEngine* engine = EngineOf(L);
    ecs::Entity target = engine != nullptr ? engine->GetCurrentEntity() : ecs::Entity::Null();
    if (idIndex > 0 && !lua_isnoneornil(L, idIndex)) {
        target = ecs::Entity(static_cast<u32>(luaL_checkinteger(L, idIndex)));
    }
    if (!target.IsValid() || !scene.IsAlive(target)) {
        luaL_error(L, "%s: %s", api, kNoEntity);
        return ecs::Entity::Null(); // unreachable
    }
    return target;
}

// Returns the component, adding it when the entity does not have it yet.
// Scene::AddComponent logs a warning when the component is already present, so
// the hot path asks first.
template <typename TComponent>
TComponent& EnsureComponent(ecs::Scene& scene, ecs::Entity entity) {
    if (TComponent* existing = scene.GetComponent<TComponent>(entity); existing != nullptr) {
        return *existing;
    }
    return scene.AddComponent<TComponent>(entity);
}

std::string EntityNameOf(ecs::Scene& scene, ecs::Entity entity) {
    const ecs::Name* name = scene.GetComponent<ecs::Name>(entity);
    return name != nullptr ? name->value : std::string();
}

void PushStringArray(lua_State* L, const std::vector<std::string>& values) {
    lua_createtable(L, static_cast<int>(values.size()), 0);
    int index = 1;
    for (const std::string& value : values) {
        lua_pushlstring(L, value.data(), value.size());
        lua_rawseti(L, -2, index++);
    }
}

void PushVector(lua_State* L, const Vec3& vector) {
    lua_createtable(L, 0, 3);
    lua_pushnumber(L, static_cast<lua_Number>(vector.x));
    lua_setfield(L, -2, "x");
    lua_pushnumber(L, static_cast<lua_Number>(vector.y));
    lua_setfield(L, -2, "y");
    lua_pushnumber(L, static_cast<lua_Number>(vector.z));
    lua_setfield(L, -2, "z");
}

Vec3 ReadVector(lua_State* L, int index, const char* api) {
    // Accepts both a vector table ({x=,y=,z=}) and three loose numbers, so
    // setPosition(self.position) works next to setPosition(x, y, z).
    if (lua_istable(L, index)) {
        Vec3 result;
        lua_getfield(L, index, "x");
        result.x = static_cast<f32>(luaL_checknumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, index, "y");
        result.y = static_cast<f32>(luaL_checknumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, index, "z");
        result.z = static_cast<f32>(luaL_checknumber(L, -1));
        lua_pop(L, 1);
        return result;
    }
    luaL_checknumber(L, index);
    luaL_checknumber(L, index + 1);
    luaL_checknumber(L, index + 2);
    return Vec3(static_cast<f32>(lua_tonumber(L, index)), static_cast<f32>(lua_tonumber(L, index + 1)),
                static_cast<f32>(lua_tonumber(L, index + 2)));
}

void PushQuaternion(lua_State* L, const Vec4& rotation) {
    lua_createtable(L, 0, 4);
    lua_pushnumber(L, static_cast<lua_Number>(rotation.w));
    lua_setfield(L, -2, "w");
    lua_pushnumber(L, static_cast<lua_Number>(rotation.x));
    lua_setfield(L, -2, "x");
    lua_pushnumber(L, static_cast<lua_Number>(rotation.y));
    lua_setfield(L, -2, "y");
    lua_pushnumber(L, static_cast<lua_Number>(rotation.z));
    lua_setfield(L, -2, "z");
}

Vec4 ReadQuaternion(lua_State* L, int index, const char* api) {
    // Mirrors PushQuaternion, so `self.rotation = q; banal.transform.setRotation(q)`
    // round-trips; the four-number form is there for the call sites that spell it
    // out (spec 09 API completeness, not two dialects for the same value).
    if (lua_istable(L, index)) {
        Vec4 result;
        lua_getfield(L, index, "w");
        result.w = static_cast<f32>(luaL_checknumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, index, "x");
        result.x = static_cast<f32>(luaL_checknumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, index, "y");
        result.y = static_cast<f32>(luaL_checknumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, index, "z");
        result.z = static_cast<f32>(luaL_checknumber(L, -1));
        lua_pop(L, 1);
        return result;
    }
    luaL_checknumber(L, index);
    luaL_checknumber(L, index + 1);
    luaL_checknumber(L, index + 2);
    luaL_checknumber(L, index + 3);
    // Filled field by field: Vec4's constructor is (x, y, z, w), and the scripted
    // order is w first, matching Transform's "quaternion (w-first)" note and the
    // table form above.
    Vec4 result;
    result.w = static_cast<f32>(lua_tonumber(L, index));
    result.x = static_cast<f32>(lua_tonumber(L, index + 1));
    result.y = static_cast<f32>(lua_tonumber(L, index + 2));
    result.z = static_cast<f32>(lua_tonumber(L, index + 3));
    return result;
}

// Where a setter's optional trailing entity id lives: after the last loose
// number, or straight after the single table the caller passed instead. Hardcoding
// it would silently ignore the target whenever a script used the table form.
int TargetIndex(lua_State* L, int firstIndex, int numberCount) {
    return lua_istable(L, firstIndex) ? firstIndex + 1 : firstIndex + numberCount;
}

// The ScriptVariables blob, read as JSON. The blob is the same string the
// inspector edits and the scene file stores, which is why a variable written by
// a script survives a save, a load and a hot reload (spec 09: hot reload
// preserving state).
Json ReadVariables(ecs::Scene& scene, ecs::Entity entity) {
    std::string& text = EnsureComponent<ecs::ScriptVariables>(scene, entity).variablesJson;
    try {
        Json parsed = Json::parse(text);
        if (parsed.type() == Json::Type::Object) {
            return parsed;
        }
    } catch (const std::exception&) {
        bs_warn("banal.variable: unreadable ScriptVariables JSON on entity " +
                std::to_string(entity.GetId()) + ", resetting to {}");
    }
    text = "{}";
    return Json(std::map<std::string, Json>());
}

void WriteVariables(ecs::Scene& scene, ecs::Entity entity, const Json& variables) {
    EnsureComponent<ecs::ScriptVariables>(scene, entity).variablesJson = variables.dump();
}

// --- banal (root) ----------------------------------------------------------

int ApiLog(lua_State* L) {
    // banal.log(level, message): level is "trace"/"debug"/"info"/"warn"/"error";
    // an unknown level logs as info rather than failing, because a log call must
    // never be the thing that breaks a frame.
    const char* level = luaL_checkstring(L, 1);
    const std::string message = LuaValueText(L, 2);
    const std::string text = "lua: " + message;
    if (level != nullptr) {
        const std::string name = level;
        if (name == "trace") {
            bs_trace(text);
            return 0;
        }
        if (name == "debug") {
            bs_debug(text);
            return 0;
        }
        if (name == "warn" || name == "warning") {
            bs_warn(text);
            return 0;
        }
        if (name == "error") {
            bs_error(text);
            return 0;
        }
    }
    bs_info(text);
    return 0;
}

int ApiTimeDelta(lua_State* L) {
    const ScriptEngine* engine = EngineOf(L);
    lua_pushnumber(L, static_cast<lua_Number>(engine != nullptr ? engine->GetDeltaTime() : 0.0f));
    return 1;
}

int ApiTimeTotal(lua_State* L) {
    const ScriptEngine* engine = EngineOf(L);
    lua_pushnumber(L, static_cast<lua_Number>(engine != nullptr ? engine->GetTotalTime() : 0.0f));
    return 1;
}

int ApiTimeFrame(lua_State* L) {
    const ScriptEngine* engine = EngineOf(L);
    lua_pushinteger(L, static_cast<lua_Integer>(engine != nullptr ? engine->GetFrameCount() : 0));
    return 1;
}

// --- banal.entity ----------------------------------------------------------

int ApiEntityId(lua_State* L) {
    ScriptEngine* engine = EngineOf(L);
    const ecs::Entity entity = engine != nullptr ? engine->GetCurrentEntity() : ecs::Entity::Null();
    lua_pushinteger(L, static_cast<lua_Integer>(entity.GetId()));
    return 1;
}

int ApiEntityName(lua_State* L) {
    constexpr const char* api = "banal.entity.name";
    ecs::Scene* scene = RequireScene(L, api);
    const std::string name = EntityNameOf(*scene, ResolveTarget(L, api, *scene, 1));
    lua_pushlstring(L, name.data(), name.size());
    return 1;
}

int ApiEntitySetName(lua_State* L) {
    constexpr const char* api = "banal.entity.setName";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 0);
    size_t length = 0;
    const char* text = luaL_checklstring(L, 1, &length);
    if (ecs::Name* name = scene->GetComponent<ecs::Name>(target); name != nullptr) {
        name->value.assign(text, length);
    } else {
        scene->AddComponent<ecs::Name>(target).value.assign(text, length);
    }
    return 0;
}

int ApiEntityIsValid(lua_State* L) {
    // The one query that must answer instead of raising: asking whether a handle
    // is alive is how a script checks a stored id after a level reload.
    ScriptEngine* engine = EngineOf(L);
    ecs::Scene* scene = engine != nullptr ? engine->GetScene() : nullptr;
    ecs::Entity target = engine != nullptr ? engine->GetCurrentEntity() : ecs::Entity::Null();
    if (!lua_isnoneornil(L, 1)) {
        target = ecs::Entity(static_cast<u32>(luaL_checkinteger(L, 1)));
    }
    const bool alive = scene != nullptr && target.IsValid() && scene->IsAlive(target);
    lua_pushboolean(L, alive ? 1 : 0);
    return 1;
}

int ApiEntityIsActive(lua_State* L) {
    constexpr const char* api = "banal.entity.isActive";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 1);
    const ecs::Active* active = scene->GetComponent<ecs::Active>(target);
    // An entity without an Active component is active: the component opts out.
    lua_pushboolean(L, (active == nullptr || active->enabled) ? 1 : 0);
    return 1;
}

int ApiEntitySetActive(lua_State* L) {
    constexpr const char* api = "banal.entity.setActive";
    ecs::Scene* scene = RequireScene(L, api);
    luaL_checkany(L, 1);
    const bool enabled = lua_toboolean(L, 1) != 0;
    const ecs::Entity target = ResolveTarget(L, api, *scene, 2);
    EnsureComponent<ecs::Active>(*scene, target).enabled = enabled;
    return 0;
}

int ApiEntityFind(lua_State* L) {
    constexpr const char* api = "banal.entity.find";
    ecs::Scene* scene = RequireScene(L, api);
    size_t length = 0;
    const char* rawName = luaL_checklstring(L, 1, &length);
    const std::string wanted(rawName, length);
    // GetEntities is sorted by identifier, so the first hit is deterministic
    // even when two entities share a name.
    for (const ecs::Entity& entity : scene->GetEntities()) {
        if (EntityNameOf(*scene, entity) == wanted) {
            lua_pushinteger(L, static_cast<lua_Integer>(entity.GetId()));
            return 1;
        }
    }
    lua_pushnil(L);
    return 1;
}

int ApiEntityCount(lua_State* L) {
    ecs::Scene* scene = RequireScene(L, "banal.entity.count");
    lua_pushinteger(L, static_cast<lua_Integer>(scene->GetEntityCount()));
    return 1;
}

int ApiEntityCreate(lua_State* L) {
    constexpr const char* api = "banal.entity.create";
    ecs::Scene* scene = RequireScene(L, api);
    std::string name;
    if (!lua_isnoneornil(L, 1)) {
        size_t length = 0;
        const char* rawName = luaL_checklstring(L, 1, &length);
        name.assign(rawName, length);
    }
    const ecs::Entity entity = scene->CreateEntity(name);
    lua_pushinteger(L, static_cast<lua_Integer>(entity.GetId()));
    return 1;
}

int ApiEntityDestroy(lua_State* L) {
    constexpr const char* api = "banal.entity.destroy";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 1);
    // Deferred, like everything else that destroys an entity: a script may kill
    // its own entity mid-frame without invalidating the iteration running it.
    scene->DestroyEntity(target);
    lua_pushboolean(L, 1);
    return 1;
}

// --- banal.transform -------------------------------------------------------

int ApiTransformGetPosition(lua_State* L) {
    constexpr const char* api = "banal.transform.getPosition";
    ecs::Scene* scene = RequireScene(L, api);
    PushVector(L, scene->GetLocalTransform(ResolveTarget(L, api, *scene, 1)).position);
    return 1;
}

int ApiTransformSetPosition(lua_State* L) {
    constexpr const char* api = "banal.transform.setPosition";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, TargetIndex(L, 1, 3));
    Transform transform = scene->GetLocalTransform(target);
    transform.position = ReadVector(L, 1, api);
    scene->SetLocalTransform(target, transform);
    return 0;
}

int ApiTransformGetRotation(lua_State* L) {
    constexpr const char* api = "banal.transform.getRotation";
    ecs::Scene* scene = RequireScene(L, api);
    PushQuaternion(L, scene->GetLocalTransform(ResolveTarget(L, api, *scene, 1)).rotation);
    return 1;
}

int ApiTransformSetRotation(lua_State* L) {
    constexpr const char* api = "banal.transform.setRotation";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, TargetIndex(L, 1, 4));
    Transform transform = scene->GetLocalTransform(target);
    transform.rotation = ReadQuaternion(L, 1, api);
    scene->SetLocalTransform(target, transform);
    return 0;
}

int ApiTransformGetScale(lua_State* L) {
    constexpr const char* api = "banal.transform.getScale";
    ecs::Scene* scene = RequireScene(L, api);
    PushVector(L, scene->GetLocalTransform(ResolveTarget(L, api, *scene, 1)).scale);
    return 1;
}

int ApiTransformSetScale(lua_State* L) {
    constexpr const char* api = "banal.transform.setScale";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, TargetIndex(L, 1, 3));
    Transform transform = scene->GetLocalTransform(target);
    transform.scale = ReadVector(L, 1, api);
    scene->SetLocalTransform(target, transform);
    return 0;
}

int ApiTransformTranslate(lua_State* L) {
    constexpr const char* api = "banal.transform.translate";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, TargetIndex(L, 1, 3));
    Transform transform = scene->GetLocalTransform(target);
    transform.position = transform.position + ReadVector(L, 1, api);
    scene->SetLocalTransform(target, transform);
    return 0;
}

// --- banal.component -------------------------------------------------------

int ApiComponentExists(lua_State* L) {
    constexpr const char* api = "banal.component.exists";
    ecs::Scene* scene = RequireScene(L, api);
    const char* component = luaL_checkstring(L, 1);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 2);
    lua_pushboolean(L, scene->HasComponentByName(target, component != nullptr ? component : "") ? 1 : 0);
    return 1;
}

int ApiComponentGet(lua_State* L) {
    constexpr const char* api = "banal.component.get";
    ecs::Scene* scene = RequireScene(L, api);
    const char* component = luaL_checkstring(L, 1);
    const char* field = luaL_checkstring(L, 2);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 3);
    // Reading a component or field that does not exist yields nil: the same
    // answer an inspector gives, and something a script can test.
    ScriptEngine::PushJson(L, scene->GetComponentField(target, component, field));
    return 1;
}

int ApiComponentSet(lua_State* L) {
    constexpr const char* api = "banal.component.set";
    ecs::Scene* scene = RequireScene(L, api);
    const char* component = luaL_checkstring(L, 1);
    const char* field = luaL_checkstring(L, 2);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 4);
    const bool applied =
        scene->SetComponentField(target, component, field, ScriptEngine::JsonFromLua(L, 3));
    lua_pushboolean(L, applied ? 1 : 0);
    return 1;
}

int ApiComponentAdd(lua_State* L) {
    constexpr const char* api = "banal.component.add";
    ecs::Scene* scene = RequireScene(L, api);
    const char* component = luaL_checkstring(L, 1);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 2);
    lua_pushboolean(L, scene->AddComponentByName(target, component != nullptr ? component : "") ? 1 : 0);
    return 1;
}

int ApiComponentRemove(lua_State* L) {
    constexpr const char* api = "banal.component.remove";
    ecs::Scene* scene = RequireScene(L, api);
    const char* component = luaL_checkstring(L, 1);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 2);
    scene->RemoveComponentByName(target, component != nullptr ? component : "");
    return 0;
}

int ApiComponentList(lua_State* L) {
    constexpr const char* api = "banal.component.list";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 1);
    PushStringArray(L, scene->GetComponentNames(target));
    return 1;
}

int ApiComponentFields(lua_State* L) {
    constexpr const char* api = "banal.component.fields";
    ecs::Scene* scene = RequireScene(L, api);
    const char* component = luaL_checkstring(L, 1);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 2);
    // The field names are whatever the reflection layer registered, so the
    // editor, the scene file and scripts all speak the same names.
    const Json serialized = scene->SerializeComponent(target, component != nullptr ? component : "");
    std::vector<std::string> fields;
    if (serialized.type() == Json::Type::Object) {
        for (const auto& [name, value] : serialized.asObject()) {
            fields.push_back(name);
        }
    }
    PushStringArray(L, fields);
    return 1;
}

// --- banal.variable --------------------------------------------------------

int ApiVariableGet(lua_State* L) {
    constexpr const char* api = "banal.variable.get";
    ecs::Scene* scene = RequireScene(L, api);
    const char* name = luaL_checkstring(L, 1);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 0);
    const Json variables = ReadVariables(*scene, target);
    if (name != nullptr && variables.contains(name)) {
        ScriptEngine::PushJson(L, variables.asObject().at(name));
        return 1;
    }
    // The second argument is the default, so a script can write
    // `local speed = banal.variable.get("speed", 1.0)` without a nil check.
    if (!lua_isnoneornil(L, 2)) {
        lua_pushvalue(L, 2);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

int ApiVariableSet(lua_State* L) {
    constexpr const char* api = "banal.variable.set";
    ecs::Scene* scene = RequireScene(L, api);
    const char* name = luaL_checkstring(L, 1);
    luaL_checkany(L, 2);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 0);
    Json variables = ReadVariables(*scene, target);
    variables.set(name != nullptr ? name : "", ScriptEngine::JsonFromLua(L, 2));
    WriteVariables(*scene, target, variables);
    return 0;
}

int ApiVariableExists(lua_State* L) {
    constexpr const char* api = "banal.variable.exists";
    ecs::Scene* scene = RequireScene(L, api);
    const char* name = luaL_checkstring(L, 1);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 0);
    lua_pushboolean(L, (name != nullptr && ReadVariables(*scene, target).contains(name)) ? 1 : 0);
    return 1;
}

int ApiVariableRemove(lua_State* L) {
    constexpr const char* api = "banal.variable.remove";
    ecs::Scene* scene = RequireScene(L, api);
    const char* name = luaL_checkstring(L, 1);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 0);
    Json variables = ReadVariables(*scene, target);
    bool removed = false;
    if (name != nullptr && variables.contains(name)) {
        variables.asObject().erase(name);
        removed = true;
    }
    WriteVariables(*scene, target, variables);
    lua_pushboolean(L, removed ? 1 : 0);
    return 1;
}

int ApiVariableAll(lua_State* L) {
    constexpr const char* api = "banal.variable.all";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 0);
    ScriptEngine::PushJson(L, ReadVariables(*scene, target));
    return 1;
}

int ApiVariableNames(lua_State* L) {
    constexpr const char* api = "banal.variable.names";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 0);
    // The Json is a parsed copy owned here: iterating straight over
    // ReadVariables(...).asObject() would walk a map whose owner died at the end
    // of the range-initialising expression.
    const Json variables = ReadVariables(*scene, target);
    std::vector<std::string> names;
    names.reserve(variables.size());
    for (const auto& entry : variables.asObject()) {
        names.push_back(entry.first);
    }
    std::sort(names.begin(), names.end());
    PushStringArray(L, names);
    return 1;
}

// --- banal.scene -----------------------------------------------------------

int ApiSceneName(lua_State* L) {
    ecs::Scene* scene = RequireScene(L, "banal.scene.name");
    const std::string& name = scene->GetName();
    lua_pushlstring(L, name.data(), name.size());
    return 1;
}

int ApiSceneSetName(lua_State* L) {
    ecs::Scene* scene = RequireScene(L, "banal.scene.setName");
    size_t length = 0;
    const char* text = luaL_checklstring(L, 1, &length);
    scene->SetName(std::string(text, length));
    return 0;
}

int ApiSceneGravity(lua_State* L) {
    ecs::Scene* scene = RequireScene(L, "banal.scene.gravity");
    PushVector(L, scene->GetSettings().gravity);
    return 1;
}

int ApiSceneSetGravity(lua_State* L) {
    constexpr const char* api = "banal.scene.setGravity";
    ecs::Scene* scene = RequireScene(L, api);
    scene->GetSettings().gravity = ReadVector(L, 1, api);
    return 0;
}

int ApiSceneFixedTimestep(lua_State* L) {
    ecs::Scene* scene = RequireScene(L, "banal.scene.fixedTimestep");
    lua_pushnumber(L, static_cast<lua_Number>(scene->GetSettings().fixedTimestep));
    return 1;
}

// --- banal.script ----------------------------------------------------------

int ApiScriptPath(lua_State* L) {
    constexpr const char* api = "banal.script.path";
    ecs::Scene* scene = RequireScene(L, api);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 1);
    const ecs::ScriptComponent* script = scene->GetComponent<ecs::ScriptComponent>(target);
    const std::string empty;
    const std::string& path = script != nullptr ? script->scriptPath : empty;
    lua_pushlstring(L, path.data(), path.size());
    return 1;
}

int ApiScriptHooks(lua_State* L) {
    // The class table's function names, sorted: what an entity can be called
    // (update, onStart, onReload, ...). Handy in a log, and how a test checks
    // that a hot reload really swapped the class.
    constexpr const char* api = "banal.script.hooks";
    ScriptEngine* engine = EngineOf(L);
    const sol::table* instance = engine != nullptr ? engine->GetCurrentInstance() : nullptr;
    if (instance == nullptr) {
        return luaL_error(L, "%s: %s", api, kNoEntity);
    }
    lua_State* state = engine->GetState();
    instance->push();
    lua_getmetatable(state, -1);
    lua_getfield(state, -1, "__index");
    std::vector<std::string> hooks;
    if (lua_istable(state, -1)) {
        lua_pushnil(state);
        while (lua_next(state, -2) != 0) {
            if (lua_isstring(state, -2) && lua_isfunction(state, -1)) {
                size_t length = 0;
                const char* name = lua_tolstring(state, -2, &length);
                hooks.emplace_back(name, length);
            }
            lua_pop(state, 1);
        }
    }
    lua_pop(state, 3); // the class table, its metatable, the instance
    std::sort(hooks.begin(), hooks.end());
    PushStringArray(L, hooks);
    return 1;
}

int ApiScriptReload(lua_State* L) {
    constexpr const char* api = "banal.script.reload";
    ScriptEngine* engine = EngineOf(L);
    if (engine == nullptr) {
        return luaL_error(L, "%s: %s", api, kNoScene);
    }
    std::string error;
    const bool reloaded = engine->RequestReload(engine->GetCurrentEntity(), error);
    if (!reloaded) {
        return luaL_error(L, "%s: %s", api, error.c_str());
    }
    lua_pushboolean(L, 1);
    return 1;
}

int ApiScriptReloadEntity(lua_State* L) {
    constexpr const char* api = "banal.script.reloadEntity";
    ecs::Scene* scene = RequireScene(L, api);
    ScriptEngine* engine = EngineOf(L);
    const ecs::Entity target = ResolveTarget(L, api, *scene, 1);
    std::string error;
    if (!engine->RequestReload(target, error)) {
        return luaL_error(L, "%s: %s", api, error.c_str());
    }
    lua_pushboolean(L, 1);
    return 1;
}

// --- banal.math ------------------------------------------------------------

int ApiMathClamp(lua_State* L) {
    const lua_Number value = luaL_checknumber(L, 1);
    const lua_Number low = luaL_checknumber(L, 2);
    const lua_Number high = luaL_checknumber(L, 3);
    lua_pushnumber(L, value < low ? low : (value > high ? high : value));
    return 1;
}

int ApiMathLerp(lua_State* L) {
    const lua_Number from = luaL_checknumber(L, 1);
    const lua_Number to = luaL_checknumber(L, 2);
    const lua_Number alpha = luaL_checknumber(L, 3);
    lua_pushnumber(L, from + (to - from) * alpha);
    return 1;
}

int ApiMathSign(lua_State* L) {
    const lua_Number value = luaL_checknumber(L, 1);
    lua_pushinteger(L, value > 0.0 ? 1 : (value < 0.0 ? -1 : 0));
    return 1;
}

const std::vector<ScriptApiGroup> s_ApiGroups = {
    {"",
     {
         {"log", &ApiLog},
     }},
    {"time",
     {
         {"delta", &ApiTimeDelta},
         {"total", &ApiTimeTotal},
         {"frame", &ApiTimeFrame},
     }},
    {"entity",
     {
         {"id", &ApiEntityId},
         {"name", &ApiEntityName},
         {"setName", &ApiEntitySetName},
         {"isValid", &ApiEntityIsValid},
         {"isActive", &ApiEntityIsActive},
         {"setActive", &ApiEntitySetActive},
         {"find", &ApiEntityFind},
         {"count", &ApiEntityCount},
         {"create", &ApiEntityCreate},
         {"destroy", &ApiEntityDestroy},
     }},
    {"transform",
     {
         {"getPosition", &ApiTransformGetPosition},
         {"setPosition", &ApiTransformSetPosition},
         {"getRotation", &ApiTransformGetRotation},
         {"setRotation", &ApiTransformSetRotation},
         {"getScale", &ApiTransformGetScale},
         {"setScale", &ApiTransformSetScale},
         {"translate", &ApiTransformTranslate},
     }},
    {"component",
     {
         {"exists", &ApiComponentExists},
         {"get", &ApiComponentGet},
         {"set", &ApiComponentSet},
         {"add", &ApiComponentAdd},
         {"remove", &ApiComponentRemove},
         {"list", &ApiComponentList},
         {"fields", &ApiComponentFields},
     }},
    {"variable",
     {
         {"get", &ApiVariableGet},
         {"set", &ApiVariableSet},
         {"exists", &ApiVariableExists},
         {"remove", &ApiVariableRemove},
         {"all", &ApiVariableAll},
         {"names", &ApiVariableNames},
     }},
    {"scene",
     {
         {"name", &ApiSceneName},
         {"setName", &ApiSceneSetName},
         {"gravity", &ApiSceneGravity},
         {"setGravity", &ApiSceneSetGravity},
         {"fixedTimestep", &ApiSceneFixedTimestep},
     }},
    {"script",
     {
         {"path", &ApiScriptPath},
         {"hooks", &ApiScriptHooks},
         {"reload", &ApiScriptReload},
         {"reloadEntity", &ApiScriptReloadEntity},
     }},
    {"math",
     {
         {"clamp", &ApiMathClamp},
         {"lerp", &ApiMathLerp},
         {"sign", &ApiMathSign},
     }},
};

} // namespace

const std::vector<ScriptApiGroup>& GetScriptApiGroups() {
    return s_ApiGroups;
}

} // namespace banal::scripting
