#pragma once
// banal/scripting/ScriptEngine.hpp — one Lua 5.4 machine: sandbox, watchdog,
// coroutine driver and the instrumented `banal.*` API (spec 09).
//
// An engine instance owns exactly one `sol::state`. Every script file runs as a
// chunk whose `_ENV` is the sandbox, so a script can only see the copied safe
// subset of the base libraries plus the explicit `banal.*` table — `io`, `os`,
// `debug`, `package`, `require` and `load` stay out of reach (spec 09 sandbox).
// Each call into script code is armed against a step-count watchdog that kills
// a runaway loop and leaves the machine usable (spec 09 watchdog), and every
// function in the `banal` table is wrapped so the coverage gate can report
// which registered functions the loaded scripts actually call (spec 09).
//
// The machine is shared by all entities; per-entity state lives in ScriptSystem
// (ScriptSystem.hpp), which sets the "current entity" before each call so the
// API can resolve `banal.entity`/`banal.variable` against it.
#include <banal/core/Base.hpp>
#include <banal/core/Json.hpp>
#include <banal/core/Memory.hpp>
#include <banal/ecs/Entity.hpp>

#include <sol/sol.hpp>

#include <lua.hpp>

#include <chrono>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace banal::ecs {
class Scene;
}

namespace banal::scripting {

// Outcome of one protected call into script code. A script error is data, not a
// C++ exception: it is logged and reported, never thrown through the engine
// (spec 09: "a script must not be able to take the engine down").
enum class ScriptCallStatus {
    Ok,      // the function returned normally
    Yielded, // a coroutine parked (end of frame, or inside banal.wait)
    Error    // the call raised; the message is the out-error
};

// One Lua coroutine per entity (spec 09 coroutines). The coroutine runs the
// engine's driver forever; `dead` means the Lua error escaped the driver and
// the thread has to be rebuilt before the entity runs again.
struct ScriptCoroutine {
    sol::thread thread;
    bool started = false;
    bool dead = false;
};

// Spec 09 coverage gate: registered scripted functions versus the ones the
// running scripts actually called.
struct ScriptApiCoverage {
    i64 registered = 0;
    i64 called = 0;
    f64 ratio = 0.0;
    std::vector<std::string> uncovered; // registered but never called
    std::vector<std::string> untracked; // called but not registered (drift)

    // One-line summary for the log/CI, e.g. "script API coverage 34/38 (89.5%)".
    std::string Format() const;
};

class ScriptEngine {
public:
    // Lua instructions allowed per protected call before the watchdog kills it.
    // Generous enough for a heavy script frame, small enough that a `while true`
    // loop dies in a few milliseconds instead of hanging the frame.
    static constexpr i64 kDefaultWatchdogBudget = 2'000'000;
    // Wall-clock backstop per armed call (seconds). The instruction budget
    // cannot bound time when each instruction is expensive (the C-stack
    // overflow storm of pcall-recursion burned its full budget in tens of
    // seconds) or when no instructions run at all, and stock Lua disables
    // hooks inside GC finalizers - an external review watched both shapes
    // hang for 25+ s at the default budget. No legitimate frame takes
    // anywhere near this.
    static constexpr double kDefaultWatchdogSeconds = 0.25;
    // The count hook runs every kWatchdogGranularity instructions, so the
    // budget is charged in that unit (and overshoots by at most one unit).
    static constexpr i64 kWatchdogGranularity = 1000;
    // Key of the driver's error marker (see the runtime in ScriptPrelude.hpp).
    static constexpr const char* kErrorMarker = "__banalError";

    ScriptEngine();
    ~ScriptEngine();

    ScriptEngine(const ScriptEngine&) = delete;
    ScriptEngine& operator=(const ScriptEngine&) = delete;

    // --- machine ----------------------------------------------------------
    lua_State* GetState() const { return m_State->lua_state(); }
    sol::state& GetLua() { return *m_State; }
    const sol::environment& GetSandbox() const { return m_Sandbox; }

    // The engine's own runtime chunk (wait, the coroutine driver, the coverage
    // instrumentation). Loaded once by the constructor; exposed for tests.
    static const char* GetRuntimeSource();

    // --- call context (read by the bound API) ------------------------------
    // SetScene is what makes `banal.entity`/`banal.transform`/`banal.scene`
    // resolve; without a scene those calls fail with a script error instead of
    // dereferencing null.
    void SetScene(ecs::Scene* scene) { m_Scene = scene; }
    ecs::Scene* GetScene() { return m_Scene; }
    void SetCurrentEntity(ecs::Entity entity) { m_CurrentEntity = entity; }
    ecs::Entity GetCurrentEntity() const { return m_CurrentEntity; }
    // The instance table of the entity currently being run, or null when the
    // call did not come from an entity script (console, chunk load).
    void SetCurrentInstance(const sol::table* instance) { m_CurrentInstance = instance; }
    const sol::table* GetCurrentInstance() const { return m_CurrentInstance; }

    // --- clock ------------------------------------------------------------
    void SetTime(f32 delta, f32 total, u64 frameCount);
    void AdvanceTime(f32 delta);
    f32 GetDeltaTime() const { return m_DeltaTime; }
    f32 GetTotalTime() const { return m_TotalTime; }
    u64 GetFrameCount() const { return m_FrameCount; }

    // --- watchdog ---------------------------------------------------------
    // Arming is per call: ScriptSystem arms before every entry point, so idle
    // engine-side Lua (chunk loading, coverage read-out) is never limited.
    void SetWatchdogBudget(i64 steps) { m_WatchdogBudget = steps < 0 ? 0 : steps; }
    void SetWatchdogSeconds(double seconds) { m_WatchdogSeconds = seconds <= 0.0 ? 0.0 : seconds; }
    i64 GetWatchdogBudget() const { return m_WatchdogBudget; }
    // Arms the watchdog for one script call. `state` is the Lua state that
    // will actually run the script — the driver coroutine when a behaviour
    // update runs, the main state otherwise. lua_sethook is per-state and a
    // coroutine only inherits the hook at creation, so coroutines are re-armed
    // on every call: that resets hook mask and counter even if a previous
    // frame left the coroutine's hook state corrupted.
    void ArmWatchdog(lua_State* state);
    void DisarmWatchdog() { m_WatchdogArmed = false; }
    i64 GetWatchdogSteps() const { return m_WatchdogSteps; }

    // --- loading ----------------------------------------------------------
    // Runs a script file in the sandbox. A script file is a chunk that returns
    // its class table (spec 09: one class-table script per entity), so the
    // returned table is that class table. On failure outError carries the Lua
    // message and the machine is left exactly as it was.
    bool LoadScriptFile(const std::string& path, sol::table& outClass, std::string& outError);
    // Same, from a string (used by the tests and the editor console).
    bool LoadScriptSource(const std::string& source, const std::string& chunkName,
                          sol::table& outClass, std::string& outError);
    // Runs a chunk for its side effects only.
    bool RunSource(const std::string& source, const std::string& chunkName, std::string& outError);

    // --- calls ------------------------------------------------------------
    // Calls `function(self[, deltaTime])` protected. `function` may be any Lua
    // value; a non-function is reported as an error rather than a crash.
    ScriptCallStatus CallScript(const sol::object& function, const sol::table& self,
                                bool passDeltaTime, std::string& outError);

    // --- coroutines (spec 09) ---------------------------------------------
    // Starts `coroutine` running the driver over `selfReference` (a registry
    // reference to the entity's instance table, so the shared registry — not a
    // stack — is what crosses between the main state and the thread).
    bool StartCoroutine(ScriptCoroutine& coroutine, int selfReference, std::string& outError);
    // Feeds one frame to a running coroutine. Yielded means "this frame ended
    // fine"; Error carries either a script error (the coroutine survives, the
    // driver reports and keeps going) or a dead thread.
    ScriptCallStatus ResumeCoroutine(ScriptCoroutine& coroutine, std::string& outError);
    static void DestroyCoroutine(ScriptCoroutine& coroutine);

    // --- registry references ----------------------------------------------
    // Instance tables are held in the Lua registry so both the main state and an
    // entity's coroutine can reach them by id without stack juggling.
    int ReferenceTop();               // consumes the value on top of the stack
    void PushReference(int reference); // pushes onto the main state
    void ReleaseReference(int reference);
    static constexpr int kNoReference = -2; // LUA_NOREF, without depending on the macro

    // --- hot reload (spec 09) ---------------------------------------------
    // ScriptSystem installs the reload path, because only it knows the
    // entity-to-instance mapping; a script can then reload itself through
    // banal.script.reload() without the engine depending on the system.
    using ReloadHandler = std::function<bool(ecs::Entity, std::string&)>;
    void SetReloadHandler(ReloadHandler handler) { m_ReloadHandler = std::move(handler); }
    bool RequestReload(ecs::Entity entity, std::string& outError);

    // --- coverage (spec 09 gate) ------------------------------------------
    // RecordApiCall is what the instrumentation wrapper calls; `name` is the
    // dotted API path ("banal.transform.setPosition").
    void RecordApiCall(const std::string& name);
    ScriptApiCoverage GetCoverage() const;
    const std::vector<std::string>& GetRegisteredApi() const { return m_ApiNames; }
    void ResetCoverage();

    // --- value conversion -------------------------------------------------
    // Script values cross as core Json, which is the same currency the
    // reflection layer and the scene file use (spec 03/05), so an inspector
    // edit and a script write are the same thing.
    static void PushJson(lua_State* L, const Json& value);
    static Json JsonFromLua(lua_State* L, int index);

    // Resolves the engine that owns a state (or any of its coroutines) from
    // Lua's extra space; the bound API's entry point.
    static ScriptEngine* FromState(lua_State* L);

private:
    void BuildSandbox();
    void RegisterApi();
    void InstallCoverageHooks();
    static void WatchdogHook(lua_State* L, lua_Debug* where);
    // Loads a chunk, gives it the sandbox as _ENV and calls it; the single
    // returned value must be the class table. `loadStatus` is the result of the
    // load that left the chunk on top of the stack.
    bool RunClassChunk(const std::string& chunkName, int loadStatus,
                       sol::table& outClass, std::string& outError);
    static void PushJson(lua_State* L, const Json& value, int depth);
    static Json JsonFromLuaDepth(lua_State* L, int index, int depth);

    Scope<sol::state> m_State;
    sol::environment m_Sandbox;
    int m_SandboxReference = kNoReference;
    int m_DriverReference = kNoReference;

    ecs::Scene* m_Scene = nullptr;
    ecs::Entity m_CurrentEntity = ecs::Entity::Null();
    const sol::table* m_CurrentInstance = nullptr;

    f32 m_DeltaTime = 0.0f;
    f32 m_TotalTime = 0.0f;
    u64 m_FrameCount = 0;

    i64 m_WatchdogBudget = kDefaultWatchdogBudget;
    double m_WatchdogSeconds = kDefaultWatchdogSeconds;
    std::chrono::steady_clock::time_point m_WatchdogDeadline{};
    i64 m_WatchdogSteps = 0;
    bool m_WatchdogArmed = false;

    ReloadHandler m_ReloadHandler;

    std::vector<std::string> m_ApiNames;
    std::unordered_map<std::string, i64> m_ApiCalls;
};

// Reads a Lua value at `index` as text, for any type (a script can raise a
// table, not just a string). Uses luaL_tolstring, so it never errors.
std::string LuaValueText(lua_State* L, int index);

} // namespace banal::scripting
