// banal/scripting/src/ScriptSystem.cpp — attaching, ticking, hot reloading and
// tearing down per-entity scripts (spec 09).
#include <banal/scripting/ScriptSystem.hpp>

#include <banal/core/Logging.hpp>
#include <banal/ecs/Components.hpp>
#include <banal/ecs/Scene.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <system_error>
#include <vector>

namespace banal::scripting {
namespace {

// File stamp used to decide whether a reload has to re-read the file. 0 means
// "unreadable", which the change check treats as "never reload on its own":
// an editor still reloads through ReloadPath explicitly.
long long ModifiedAt(const std::string& path) {
    std::error_code error;
    const auto stamp = std::filesystem::last_write_time(path, error);
    if (error) {
        return 0;
    }
    return static_cast<long long>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(stamp.time_since_epoch()).count());
}

// ScriptVariables is the inspector's and the scene file's view of a script's
// data, so it seeds the instance's fields when the script attaches or reloads:
// an edit made in the editor shows up in `self` without the script asking.
// Scripts write the other way with banal.variable.set.
void SeedFromVariables(ecs::Scene& scene, ecs::Entity entity, sol::table& instance,
                       ScriptEngine& engine) {
    const ecs::ScriptVariables* variables = scene.GetComponent<ecs::ScriptVariables>(entity);
    if (variables == nullptr || variables->variablesJson.empty()) {
        return;
    }
    Json parsed;
    try {
        parsed = Json::parse(variables->variablesJson);
    } catch (const std::exception&) {
        bs_warn("banal: ScriptVariables on entity " + std::to_string(entity.GetId()) +
                " is not valid JSON, skipping the seed");
        return;
    }
    if (parsed.type() != Json::Type::Object) {
        return;
    }
    lua_State* L = engine.GetState();
    instance.push();
    for (const auto& [name, value] : parsed.asObject()) {
        lua_pushlstring(L, name.data(), name.size());
        ScriptEngine::PushJson(L, value);
        lua_rawset(L, -3);
    }
    lua_pop(L, 1);
}

} // namespace

ScriptSystem::ScriptSystem() : m_Engine(Scope<ScriptEngine>::Create()) {}

ScriptSystem::~ScriptSystem() {
    // Explicitly, in the right order: the instance tables and class tables are
    // registry references, so they must be released while the machine is alive.
    // The engine outlives them because it is declared first.
    for (auto& [id, instance] : m_Instances) {
        DestroyInstance(*instance);
    }
    m_Instances.clear();
    m_Classes.clear();
    m_LoadFailures.clear();
}

void ScriptSystem::OnAttach(ecs::Scene& scene) {
    m_Engine->SetScene(&scene);
    // banal.script.reload comes back through here: only this system knows which
    // instance belongs to which entity.
    m_Engine->SetReloadHandler(
        [this](ecs::Entity entity, std::string& error) { return ReloadEntity(entity, error); });
}

void ScriptSystem::OnDetach(ecs::Scene& scene) {
    StopAll(scene);
    m_Engine->SetReloadHandler(nullptr);
    m_Engine->SetScene(nullptr);
}

void ScriptSystem::StopAll(ecs::Scene& scene) {
    std::vector<u32> ids;
    ids.reserve(m_Instances.size());
    for (const auto& [id, instance] : m_Instances) {
        ids.push_back(id);
    }
    std::sort(ids.begin(), ids.end());
    for (const u32 id : ids) {
        const ecs::Entity entity(id);
        auto found = m_Instances.find(id);
        if (found == m_Instances.end()) {
            continue;
        }
        if (scene.IsAlive(entity)) {
            CallHook(*found->second, entity, "shutdown", false);
        }
        DestroyInstance(*found->second);
        m_Instances.erase(found);
    }
}

void ScriptSystem::Update(ecs::Scene& scene, f32 deltaTime) {
    m_FrameErrors.clear();
    m_Engine->SetScene(&scene);
    m_Engine->AdvanceTime(deltaTime);

    // Entities destroyed since last frame first: their instances hold Lua
    // tables, and a dead entity must not keep running. No shutdown hook here —
    // the entity, and every component its hook could read, is already gone.
    for (auto it = m_Instances.begin(); it != m_Instances.end();) {
        if (!scene.IsAlive(ecs::Entity(it->first))) {
            DestroyInstance(*it->second);
            it = m_Instances.erase(it);
        } else {
            ++it;
        }
    }

    // Scene::ForEach hands entities back in ascending identifier order, so
    // script order never depends on hash buckets (spec 05 determinism).
    scene.ForEach<ecs::ScriptComponent>(
        [this, &scene](ecs::Entity entity, ecs::ScriptComponent& script) {
            auto attached = m_Instances.find(entity.GetId());

            if (!script.enabled || script.scriptPath.empty()) {
                if (attached != m_Instances.end()) {
                    DetachEntity(entity);
                }
                return;
            }

            if (attached == m_Instances.end()) {
                std::string error;
                if (!AttachEntity(scene, entity, script.scriptPath, error)) {
                    return; // AttachEntity reported and logged it already
                }
            } else if (attached->second->path != script.scriptPath) {
                // A different script is a different behaviour, not a reload:
                // the state belongs to the old class, so start clean.
                std::string error;
                DetachEntity(entity);
                if (!AttachEntity(scene, entity, script.scriptPath, error)) {
                    return;
                }
            }

            attached = m_Instances.find(entity.GetId());
            if (attached == m_Instances.end()) {
                return;
            }
            Instance& instance = *attached->second;

            m_Engine->SetCurrentEntity(entity);
            m_Engine->SetCurrentInstance(&instance.instance);
            std::string error;
            const ScriptCallStatus status = m_Engine->ResumeCoroutine(instance.coroutine, error);
            m_Engine->SetCurrentInstance(nullptr);
            m_Engine->SetCurrentEntity(ecs::Entity::Null());

            if (status == ScriptCallStatus::Ok) {
                // Defensive only: the driver's loop never returns, so a resume
                // either yields (normal) or raises. Nothing left this frame.
                return;
            }
            if (status == ScriptCallStatus::Yielded) {
                return; // update ran, or banal.wait() parked the entity
            }

            ReportError(entity, "update", error);
            if (instance.coroutine.dead) {
                // The thread is gone — a watchdog kill raised outside the
                // driver's pcall, say. State is untouched, so rebuild the
                // thread and keep the entity running.
                std::string restartError;
                if (!m_Engine->StartCoroutine(instance.coroutine, instance.instanceReference,
                                              restartError)) {
                    ReportError(entity, "restart", restartError);
                    DestroyInstance(instance);
                    m_Instances.erase(entity.GetId());
                }
            }
        });
}

ScriptSystem::Instance* ScriptSystem::FindInstance(ecs::Entity entity) {
    const auto found = m_Instances.find(entity.GetId());
    return found != m_Instances.end() ? found->second.get() : nullptr;
}

bool ScriptSystem::IsAttached(ecs::Entity entity) const {
    return m_Instances.find(entity.GetId()) != m_Instances.end();
}

const sol::table* ScriptSystem::FindInstanceTable(ecs::Entity entity) const {
    const auto found = m_Instances.find(entity.GetId());
    return found != m_Instances.end() ? &found->second->instance : nullptr;
}

const ScriptSystem::CachedClass* ScriptSystem::FindClass(const std::string& path) const {
    const auto found = m_Classes.find(path);
    return found != m_Classes.end() ? &found->second : nullptr;
}

bool ScriptSystem::LoadClass(const std::string& path, CachedClass*& outEntry,
                             std::string& outError, bool forceReload) {
    if (forceReload) {
        // Drop it first so the file is read again; entities still running the
        // old table keep it alive through their own metatable reference.
        m_Classes.erase(path);
    }
    const auto existing = m_Classes.find(path);
    if (existing != m_Classes.end()) {
        outEntry = &existing->second;
        return true;
    }

    sol::table scriptClass;
    if (!m_Engine->LoadScriptFile(path, scriptClass, outError)) {
        return false;
    }
    const auto inserted = m_Classes.emplace(path, CachedClass{std::move(scriptClass), ModifiedAt(path)});
    outEntry = &inserted.first->second;
    bs_info("banal: loaded script '" + path + "'");
    return true;
}

bool ScriptSystem::AttachEntity(ecs::Scene& scene, ecs::Entity entity, const std::string& path,
                                std::string& outError) {
    if (!scene.IsAlive(entity)) {
        outError = "the entity is not alive";
        return false;
    }
    if (IsAttached(entity)) {
        DetachEntity(entity);
    }
    if (FindClass(path) == nullptr) {
        const auto failed = m_LoadFailures.find(path);
        if (failed != m_LoadFailures.end()) {
            // Reported once already. Retrying every frame would re-read a broken
            // file 60 times a second; an editor reloads it explicitly.
            outError = failed->second;
            return false;
        }
    }

    CachedClass* entry = nullptr;
    if (!LoadClass(path, entry, outError, false)) {
        m_LoadFailures[path] = outError;
        bs_error("banal: cannot load script '" + path + "': " + outError);
        return false;
    }
    m_LoadFailures.erase(path);

    Scope<Instance> created = Scope<Instance>::Create();
    Instance& instance = *created;
    instance.path = path;
    instance.scriptClass = entry->scriptClass;

    sol::state& lua = m_Engine->GetLua();
    // The instance starts empty except for what the class exposes through
    // __index and what ScriptVariables seeds below: no copying of class fields.
    instance.instance = lua.create_table_with();
    sol::table metatable = lua.create_table_with();
    metatable["__index"] = instance.scriptClass;
    instance.instance[sol::metatable_key] = metatable;
    instance.instance["entityId"] = static_cast<i64>(entity.GetId());
    SeedFromVariables(scene, entity, instance.instance, *m_Engine);

    instance.instance.push();
    instance.instanceReference = m_Engine->ReferenceTop();

    // Registered before init runs, so a hook can use banal.script.reload().
    m_Instances[entity.GetId()] = std::move(created);

    CallHook(instance, entity, "init", false);
    instance.initialized = true;

    std::string coroutineError;
    if (!m_Engine->StartCoroutine(instance.coroutine, instance.instanceReference, coroutineError)) {
        ReportError(entity, "start", coroutineError);
        DestroyInstance(instance);
        m_Instances.erase(entity.GetId());
        outError = coroutineError;
        return false;
    }
    return true;
}

void ScriptSystem::DetachEntity(ecs::Entity entity) {
    const auto found = m_Instances.find(entity.GetId());
    if (found == m_Instances.end()) {
        return;
    }
    // shutdown runs while the entity is still alive, so the script can still
    // read and write its components on the way out.
    if (found->second->initialized) {
        CallHook(*found->second, entity, "shutdown", false);
    }
    DestroyInstance(*found->second);
    m_Instances.erase(found);
}

void ScriptSystem::DestroyInstance(Instance& instance) {
    m_Engine->DestroyCoroutine(instance.coroutine);
    m_Engine->ReleaseReference(instance.instanceReference);
    instance.instanceReference = ScriptEngine::kNoReference;
    instance.instance = sol::table();
    instance.scriptClass = sol::table();
    instance.initialized = false;
}

void ScriptSystem::CallHook(Instance& instance, ecs::Entity entity, const char* hookName,
                            bool passDeltaTime) {
    // Looking the hook up on the instance means __index resolves it, so a
    // reloaded class's hook is found without touching the instance.
    const sol::object hook = instance.instance[hookName];
    if (!hook.valid() || hook.get_type() == sol::type::nil) {
        return; // the script does not implement this hook
    }
    m_Engine->SetCurrentEntity(entity);
    m_Engine->SetCurrentInstance(&instance.instance);
    std::string error;
    const ScriptCallStatus status = m_Engine->CallScript(hook, instance.instance, passDeltaTime, error);
    m_Engine->SetCurrentInstance(nullptr);
    m_Engine->SetCurrentEntity(ecs::Entity::Null());
    if (status == ScriptCallStatus::Error) {
        ReportError(entity, hookName, error);
    }
}

bool ScriptSystem::ApplyClass(Instance& instance, CachedClass& entry, std::string& outError) {
    const sol::object metatableObject = instance.instance[sol::metatable_key];
    if (metatableObject.get_type() != sol::type::table) {
        outError = "the script instance has no metatable";
        return false;
    }
    // Not const: assigning __index is the point, and sol2's proxy needs a
    // mutable table to set through.
    sol::table metatable = metatableObject.as<sol::table>();
    // The whole of hot reload: one assignment. The instance table, its fields,
    // the coroutine and any pending wait() all stay exactly where they were.
    metatable["__index"] = entry.scriptClass;
    instance.scriptClass = entry.scriptClass;
    return true;
}

bool ScriptSystem::ReloadEntity(ecs::Entity entity, std::string& outError) {
    Instance* instance = FindInstance(entity);
    if (instance == nullptr) {
        outError = "the entity has no running script";
        return false;
    }
    CachedClass* entry = nullptr;
    std::string loadError;
    if (!LoadClass(instance->path, entry, loadError, true)) {
        outError = loadError;
        // A bad save is recorded exactly like a bad attach, so the editor reads one
        // list of script problems whether the file broke before or during a session.
        m_LoadFailures[instance->path] = loadError;
        bs_error("banal: reload of '" + instance->path + "' failed: " + loadError +
                 "; the previous class keeps running");
        return false;
    }
    m_LoadFailures.erase(instance->path);
    if (!ApplyClass(*instance, *entry, outError)) {
        return false;
    }
    bs_info("banal: reloaded '" + instance->path + "' on entity " +
            std::to_string(entity.GetId()));
    if (instance->initialized) {
        CallHook(*instance, entity, "onReload", false);
    }
    return true;
}

i64 ScriptSystem::ReloadPath(ecs::Scene& /*scene*/, const std::string& path,
                             std::string& outError) {
    CachedClass* entry = nullptr;
    if (!LoadClass(path, entry, outError, true)) {
        m_LoadFailures[path] = outError;
        bs_error("banal: reload of '" + path + "' failed: " + outError +
                 "; the previous class keeps running");
        return 0;
    }
    m_LoadFailures.erase(path);

    std::vector<u32> ids;
    for (const auto& [id, instance] : m_Instances) {
        if (instance->path == path) {
            ids.push_back(id);
        }
    }
    std::sort(ids.begin(), ids.end());

    i64 reloaded = 0;
    for (const u32 id : ids) {
        const auto found = m_Instances.find(id);
        if (found == m_Instances.end()) {
            continue;
        }
        std::string error;
        if (ApplyClass(*found->second, *entry, error)) {
            ++reloaded;
            if (found->second->initialized) {
                CallHook(*found->second, ecs::Entity(id), "onReload", false);
            }
        } else {
            bs_error("banal: reload of '" + path + "' on entity " + std::to_string(id) +
                     " failed: " + error);
        }
    }
    return reloaded;
}

i64 ScriptSystem::ReloadChanged(ecs::Scene& scene) {
    std::vector<std::string> paths;
    for (const auto& [id, instance] : m_Instances) {
        if (std::find(paths.begin(), paths.end(), instance->path) == paths.end()) {
            paths.push_back(instance->path);
        }
    }
    std::sort(paths.begin(), paths.end());

    i64 reloaded = 0;
    for (const std::string& path : paths) {
        const CachedClass* cached = FindClass(path);
        const long long stamp = ModifiedAt(path);
        if (cached == nullptr || stamp == 0 || stamp == cached->modifiedAt) {
            continue;
        }
        std::string error;
        reloaded += ReloadPath(scene, path, error);
    }
    return reloaded;
}

void ScriptSystem::ReportError(ecs::Entity entity, const std::string& context,
                               const std::string& error) {
    const std::string text = "script error on entity " + std::to_string(entity.GetId()) + " (" +
                             context + "): " + error;
    bs_error(text);
    m_FrameErrors.push_back(text);
}

} // namespace banal::scripting
