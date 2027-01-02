#pragma once
// banal/scripting/ScriptSystem.hpp — one class-table script per entity, run as
// an ECS system (spec 09).
//
// An entity opts in with a ScriptComponent holding a script path; its state
// lives in two Lua tables. The *class table* is what the script file returns,
// loaded once per path and shared by every entity using it. The *instance table*
// is per entity and has a metatable whose __index is the class table, so class
// defaults read through, `self.field` writes stay local, and hot reload is a
// single assignment: swap __index and the next frame calls the new functions
// with the same instance, the same coroutine and every field still set (spec 09
// "hot reload preserving state").
//
// A class table may define:
//   init(self)              once, when the script is attached
//   update(self, deltaTime) once per frame, from the entity's coroutine
//   onReload(self)          after a hot reload, with state already in place
//   shutdown(self)          when the script or the entity goes away
//
// update runs inside the coroutine, so `banal.wait(0.5)` is legal there and
// costs the frame nothing: the entity parks and resumes when its time is up.
#include <banal/core/Base.hpp>
#include <banal/core/Memory.hpp>
#include <banal/ecs/Entity.hpp>
#include <banal/ecs/System.hpp>
#include <banal/scripting/ScriptEngine.hpp>

#include <sol/sol.hpp>

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace banal::scripting {

class ScriptSystem : public ecs::System {
public:
    ScriptSystem();
    ~ScriptSystem() override;

    ScriptSystem(const ScriptSystem&) = delete;
    ScriptSystem& operator=(const ScriptSystem&) = delete;

    const char* GetName() const override { return "Script"; }
    i32 GetPriority() const override { return ecs::SystemPriority::Script; }
    void OnAttach(ecs::Scene& scene) override;
    void OnDetach(ecs::Scene& scene) override;
    void Update(ecs::Scene& scene, f32 deltaTime) override;

    // The machine this system runs. The editor uses it to evaluate console
    // input; tests use it for the sandbox, watchdog and coverage checks.
    ScriptEngine& GetEngine() { return *m_Engine; }
    const ScriptEngine& GetEngine() const { return *m_Engine; }

    // Binds `path` to the entity: loads (or reuses the cached) class table,
    // builds the instance table, calls init and starts the coroutine. A script
    // that fails to load is reported once and retried only after a reload, so a
    // syntax error does not spam the log or re-read the disk every frame.
    bool AttachEntity(ecs::Scene& scene, ecs::Entity entity, const std::string& path,
                      std::string& outError);
    // Runs shutdown, stops the coroutine and drops the instance tables.
    void DetachEntity(ecs::Entity entity);
    bool IsAttached(ecs::Entity entity) const;
    std::size_t GetInstanceCount() const { return m_Instances.size(); }
    // The entity's live instance table (class defaults read through its
    // __index). The editor reads it to show a script's state, and the tests use
    // it to assert on what a script did. Null when nothing is running.
    const sol::table* FindInstanceTable(ecs::Entity entity) const;

    // Spec 09 hot reload. Re-reads the entity's own script file and swaps the
    // class under the live instance table: self fields, a pending banal.wait and
    // the ScriptVariables blob all survive. When the new file fails to load or
    // compile, the old class keeps running and the error is reported.
    bool ReloadEntity(ecs::Entity entity, std::string& outError);
    // Replaces the cached class for `path` in every entity using it (the
    // editor's "save and reload" path). Returns the number of entities reloaded.
    i64 ReloadPath(ecs::Scene& scene, const std::string& path, std::string& outError);
    // Reloads every attached entity whose file changed on disk. Returns the
    // number reloaded; failures are logged and leave the old class running.
    i64 ReloadChanged(ecs::Scene& scene);

    // Script errors raised during the last Update, newest last. A script error
    // is logged and collected, never thrown (spec 09).
    const std::vector<std::string>& GetFrameErrors() const { return m_FrameErrors; }
    // Errors from the last load attempt per path, so the editor can show the
    // message next to a file that will not compile.
    const std::unordered_map<std::string, std::string>& GetLoadFailures() const {
        return m_LoadFailures;
    }

private:
    // One entity's running script. Released through DestroyInstance, which is
    // the only place that touches the coroutine and the registry reference.
    struct Instance {
        std::string path;
        sol::table scriptClass;                     // the class table in force for this entity
        sol::table instance;                        // the per-entity state table
        int instanceReference = ScriptEngine::kNoReference; // reachable from the coroutine
        ScriptCoroutine coroutine;
        bool initialized = false;
    };

    struct CachedClass {
        sol::table scriptClass;
        long long modifiedAt = 0;
    };

    Instance* FindInstance(ecs::Entity entity);
    const CachedClass* FindClass(const std::string& path) const;
    // Loads the file for `path` into the class cache; false with an error when
    // the file is missing or does not return a table. forceReload drops the
    // cached class first, which is what makes a hot reload read the disk again.
    bool LoadClass(const std::string& path, CachedClass*& outEntry, std::string& outError,
                   bool forceReload = false);
    // Points the instance's metatable at `entry` — the state-preserving half of
    // a hot reload, shared by ReloadEntity and ReloadPath.
    bool ApplyClass(Instance& instance, CachedClass& entry, std::string& outError);
    void DestroyInstance(Instance& instance);
    // Calls a class-table hook if the script defines one. Errors are logged and
    // recorded, since a bad hook must not stop the entity from running.
    void CallHook(Instance& instance, ecs::Entity entity, const char* hookName, bool passDeltaTime);
    void ReportError(ecs::Entity entity, const std::string& context, const std::string& error);
    void StopAll(ecs::Scene& scene);

    // Declared first so it outlives every sol::table below: those release
    // registry references in their destructors and need a live state.
    Scope<ScriptEngine> m_Engine;

    // Heap instances: a script's hook can attach or detach entities, and a
    // rehash must never move an Instance the engine is holding a pointer to.
    std::unordered_map<u32, Scope<Instance>> m_Instances; // keyed by entity identifier
    std::unordered_map<std::string, CachedClass> m_Classes;
    std::unordered_map<std::string, std::string> m_LoadFailures;
    std::vector<std::string> m_FrameErrors;
};

} // namespace banal::scripting
