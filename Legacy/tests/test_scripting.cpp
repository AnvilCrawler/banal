// tests/test_scripting.cpp — spec 09: Lua 5.4 + sol2 scripting (banascript).
//
// Headless by design: the machine, the sandbox, the watchdog, the coroutines,
// hot reload, the ECS sync and the coverage gate all run with no window, device
// or asset pipeline. Scripts are written to disk under the build directory
// because the layer loads class tables from files, exactly as it does at runtime.
#include "test_harness.hpp"

#include <banal/core/Json.hpp>
#include <banal/ecs/ECS.hpp>
#include <banal/scripting/Scripting.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace banal;
using namespace banal::scripting;

namespace {

namespace fs = std::filesystem;

// --- script corpus ---------------------------------------------------------

const fs::path& ScriptDirectory() {
    static const fs::path directory = [] {
        fs::path path = fs::current_path() / "banal_scripting_scripts";
        std::error_code ignored;
        // Wiped first: one test writes a script the earlier tests only expect to be
        // absent, so a leftover from a previous run would silently change the result.
        fs::remove_all(path, ignored);
        fs::create_directories(path, ignored);
        return path;
    }();
    return directory;
}

fs::path WriteScript(const std::string& name, const std::string& source) {
    const fs::path path = ScriptDirectory() / name;
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << source;
    file.close();
    return path;
}

// A scene with the script system attached is the entire runtime a game needs:
// Scene::AddSystem attaches the system (spec 05) and the system picks up every
// ScriptComponent on its own, so the tests drive the scene exactly like the
// engine does.
struct Runtime {
    explicit Runtime(const char* sceneName = "scripting") : scene(sceneName) {
        system = &scene.AddSystem<ScriptSystem>();
    }

    ecs::Scene scene;
    ScriptSystem* system = nullptr;

    void Tick(f32 deltaTime = 1.0f / 60.0f) { scene.Update(deltaTime); }

    // Fields are read with the raw Lua API on purpose: lua_getfield walks the
    // instance's __index, so the reader sees what a script sees, including class
    // defaults, and the test does not depend on a C++ accessor for script state.
    lua_State* InstanceState(ecs::Entity entity) const {
        const sol::table* instance = system->FindInstanceTable(entity);
        if (instance == nullptr) {
            return nullptr;
        }
        lua_State* L = instance->lua_state();
        instance->push();
        return L;
    }

    i64 FieldInt(ecs::Entity entity, const char* field, i64 fallback) const {
        lua_State* L = InstanceState(entity);
        if (L == nullptr) {
            return fallback;
        }
        lua_getfield(L, -1, field);
        int isNumber = 0;
        const lua_Integer value = lua_tointegerx(L, -1, &isNumber);
        lua_pop(L, 2); // the value and the table pushed by InstanceState
        return isNumber ? static_cast<i64>(value) : fallback;
    }

    f64 FieldNumber(ecs::Entity entity, const char* field, f64 fallback) const {
        lua_State* L = InstanceState(entity);
        if (L == nullptr) {
            return fallback;
        }
        lua_getfield(L, -1, field);
        int isNumber = 0;
        const lua_Number value = lua_tonumberx(L, -1, &isNumber);
        lua_pop(L, 2);
        return isNumber ? static_cast<f64>(value) : fallback;
    }

    bool FieldBool(ecs::Entity entity, const char* field, bool fallback) const {
        lua_State* L = InstanceState(entity);
        if (L == nullptr) {
            return fallback;
        }
        lua_getfield(L, -1, field);
        const bool result = lua_isboolean(L, -1) ? lua_toboolean(L, -1) != 0 : fallback;
        lua_pop(L, 2);
        return result;
    }

    bool FieldPresent(ecs::Entity entity, const char* field) const {
        lua_State* L = InstanceState(entity);
        if (L == nullptr) {
            return false;
        }
        lua_getfield(L, -1, field);
        const bool present = !lua_isnil(L, -1);
        lua_pop(L, 2);
        return present;
    }

    std::string FieldString(ecs::Entity entity, const char* field) const {
        lua_State* L = InstanceState(entity);
        if (L == nullptr) {
            return std::string();
        }
        lua_getfield(L, -1, field);
        std::string result;
        if (lua_isstring(L, -1)) {
            size_t length = 0;
            const char* text = lua_tolstring(L, -1, &length);
            result.assign(text, length);
        }
        lua_pop(L, 2);
        return result;
    }

    bool FrameErrorContains(const std::string& needle) const {
        for (const std::string& error : system->GetFrameErrors()) {
            if (error.find(needle) != std::string::npos) {
                return true;
            }
        }
        return false;
    }
};

bool RunChunk(ScriptSystem& system, const std::string& source, const std::string& chunkName,
              std::string& outError) {
    return system.GetEngine().RunSource(source, chunkName, outError);
}

bool Contains(const std::vector<std::string>& values, const std::string& wanted) {
    return std::find(values.begin(), values.end(), wanted) != values.end();
}

} // namespace

// --- the machine ------------------------------------------------------------

BS_TEST_CASE(scripting_engine_boots_and_registers_its_api) {
    ScriptEngine engine;
    BS_CHECK(engine.GetState() != nullptr);
    BS_CHECK(engine.GetScene() == nullptr); // no scene until the system sets one

    // The scripted surface is the denominator of the coverage gate, so it has to
    // be a real, dotted, non-trivial list (spec 09 "complete API").
    const std::vector<std::string>& api = engine.GetRegisteredApi();
    BS_CHECK(api.size() >= 40);
    BS_CHECK(Contains(api, "banal.transform.setPosition"));
    BS_CHECK(Contains(api, "banal.variable.set"));
    BS_CHECK(Contains(api, "banal.wait"));
    for (const std::string& name : api) {
        if (name.compare(0, 6, "banal.") != 0) {
            BS_CHECK(false); // every registered name is reachable under banal
            break;
        }
    }

    const ScriptApiCoverage fresh = engine.GetCoverage();
    BS_CHECK_EQ(fresh.registered, static_cast<i64>(api.size()));
    BS_CHECK_EQ(fresh.called, 0);

    // With no scene attached the API refuses with a Lua error rather than
    // dereferencing anything: the engine is usable outside a scene (editor preview).
    std::string error;
    BS_CHECK(!engine.RunSource("return banal.entity.count()", "no_scene.lua", error));
    BS_CHECK(error.find("no scene") != std::string::npos);
}

BS_TEST_CASE(scripting_engine_runtime_is_installed_and_internal) {
    ScriptEngine engine;
    BS_CHECK(ScriptEngine::GetRuntimeSource() != nullptr);

    std::string error;
    BS_CHECK(engine.RunSource("if banal.wait == nil then error('wait missing') end\n"
                             "if banal.log == nil then error('log missing') end",
                             "runtime.lua", error));
    // The driver and the coverage hooks are engine plumbing, not script API: a
    // script must not be able to call or replace them.
    BS_CHECK(engine.RunSource("if __banal_driver ~= nil then error('driver leaked') end\n"
                             "if __banal_cover ~= nil then error('coverage hook leaked') end\n"
                             "if __banal_instrument_api ~= nil then error('instrument leaked') end",
                             "internals.lua", error));
    // The API is instrumented before scripts can reach it, so coverage counts
    // calls made through banal.* and nothing else.
    engine.ResetCoverage();
    BS_CHECK(engine.RunSource("banal.math.clamp(5, 0, 2)", "cover.lua", error));
    const ScriptApiCoverage coverage = engine.GetCoverage();
    BS_CHECK_EQ(coverage.called, 1);
    BS_CHECK(Contains(coverage.uncovered, "banal.math.sign"));
    BS_CHECK(coverage.untracked.empty());
}

BS_TEST_CASE(scripting_sandbox_has_no_escape_hatches) {
    ScriptEngine engine;
    std::string error;

    // Spec 09 sandbox: only what a game script needs is present. This list is
    // the threat model — file, process, library and debug access are absent, not
    // merely discouraged.
    BS_CHECK(engine.RunSource(
        "if io ~= nil then error('io is reachable') end\n"
        "if os ~= nil then error('os is reachable') end\n"
        "if debug ~= nil then error('debug is reachable') end\n"
        "if package ~= nil then error('package is reachable') end\n"
        "if require ~= nil then error('require is reachable') end\n"
        "if load ~= nil then error('load is reachable') end\n"
        "if loadfile ~= nil then error('loadfile is reachable') end\n"
        "if dofile ~= nil then error('dofile is reachable') end\n"
        "if getfenv ~= nil then error('getfenv is reachable') end\n"
        "if setfenv ~= nil then error('setfenv is reachable') end",
        "sandbox.lua", error));

    // What is left is enough to write real logic.
    BS_CHECK(engine.RunSource(
        "if math.floor(2.5) ~= 2 then error('math missing') end\n"
        "if string.upper('ab') ~= 'AB' then error('string missing') end\n"
        "if table.concat({'a','b'}, '-') ~= 'a-b' then error('table missing') end\n"
        "if type(pcall) ~= 'function' then error('pcall missing') end\n"
        "if type(coroutine.create) ~= 'function' then error('coroutine missing') end\n"
        "if type(banal) ~= 'table' then error('banal missing') end",
        "libs.lua", error));

    // _ENV is the sandbox, and the real globals are not the sandbox: a script can
    // keep state in "globals" without touching the engine's own _G.
    BS_CHECK(engine.RunSource("leakedFromScript = 42", "write_global.lua", error));
    BS_CHECK(engine.RunSource("if leakedFromScript ~= 42 then error('writes lost') end",
                              "read_global.lua", error));
    const sol::object mainGlobal = engine.GetLua()["leakedFromScript"];
    BS_CHECK(mainGlobal.get_type() == sol::type::nil);
    // _G is not the sandbox either: a script cannot walk back out to the engine's
    // own globals from inside one.
    BS_CHECK(engine.RunSource("if _G ~= nil then error('_G is reachable') end", "underscore_g.lua",
                              error));
}

// --- one class table per entity --------------------------------------------

BS_TEST_CASE(scripting_class_table_is_shared_and_state_is_per_entity) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "counter.lua",
        "local Class = { label = 'counter', frames = 0 }\n"
        "function Class.init(self)\n"
        "    self.uid = banal.entity.id()\n"
        "    self.inited = true\n"
        "end\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    if banal.entity.name() == 'solo' then\n"
        "        self.soloOnly = 42\n"
        "    end\n"
        "end\n"
        "return Class\n");

    const ecs::Entity solo = runtime.scene.CreateEntity("solo");
    const ecs::Entity other = runtime.scene.CreateEntity("other");
    runtime.scene.AddComponent<ecs::ScriptComponent>(solo).scriptPath = path.string();
    runtime.scene.AddComponent<ecs::ScriptComponent>(other).scriptPath = path.string();

    runtime.Tick();
    runtime.Tick();

    BS_CHECK_EQ(static_cast<i64>(runtime.system->GetInstanceCount()), 2);
    BS_CHECK(runtime.system->IsAttached(solo));
    BS_CHECK(runtime.system->IsAttached(other));

    // One chunk per path (the class table), one instance table per entity.
    BS_CHECK_EQ(runtime.FieldInt(solo, "frames", -1), 2);
    BS_CHECK_EQ(runtime.FieldInt(other, "frames", -1), 2);
    BS_CHECK_EQ(runtime.FieldInt(solo, "uid", -1), static_cast<i64>(solo.GetId()));
    BS_CHECK_EQ(runtime.FieldInt(other, "uid", -1), static_cast<i64>(other.GetId()));
    BS_CHECK(runtime.FieldBool(solo, "inited", false));
    // Class default read through __index, never copied into the instance.
    BS_CHECK(runtime.FieldString(solo, "label") == "counter");
    BS_CHECK(runtime.FieldString(other, "label") == "counter");
    // A field only one entity wrote is invisible to the other.
    BS_CHECK_EQ(runtime.FieldInt(solo, "soloOnly", -1), 42);
    BS_CHECK(!runtime.FieldPresent(other, "soloOnly"));
}

// --- watchdog ---------------------------------------------------------------

BS_TEST_CASE(scripting_watchdog_stops_a_runaway_script) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "runaway.lua",
        "local Class = { frames = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    if self.frames == 1 then\n"
        "        local sum = 0\n"
        "        while true do sum = sum + 1 end\n"
        "    end\n"
        "end\n"
        "return Class\n");

    const ecs::Entity entity = runtime.scene.CreateEntity("runaway");
    runtime.scene.AddComponent<ecs::Transform>(entity);
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();

    // A frame's worth of budget: the loop dies on the first bad frame instead of
    // hanging the process (spec 09 watchdog).
    runtime.system->GetEngine().SetWatchdogBudget(50000);

    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "frames", -1), 1);
    BS_CHECK(!runtime.system->GetFrameErrors().empty());
    BS_CHECK(runtime.FrameErrorContains("watchdog"));

    // The kill is scoped to the runaway call: the machine, the entity and its
    // state all survive it.
    std::string error;
    BS_CHECK(runtime.system->GetEngine().RunSource("banal.log('info', 'engine still alive')",
                                                   "after_watchdog.lua", error));
    runtime.Tick();
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "frames", -1), 3);
    BS_CHECK(runtime.system->IsAttached(entity));
}

// The watchdog must catch every loop shape, not just the one the test above
// happens to use. A debug-hook blind spot in any loop construct means a
// runaway script of that shape hangs the process (bug report: "Lua script
// hang — the script never returned"). If a construct is unhookable this
// test hangs and ctest times it out, which is the failure signal.
namespace {

bool WatchdogStops(const char* name, const std::string& loopBody) {
    Runtime runtime;
    const fs::path path = WriteScript(
        name,
        "local Class = { frames = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    if self.frames == 1 then\n"
        + loopBody +
        "    end\n"
        "end\n"
        "return Class\n");
    const ecs::Entity entity = runtime.scene.CreateEntity("runner");
    runtime.scene.AddComponent<ecs::Transform>(entity);
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();
    runtime.system->GetEngine().SetWatchdogBudget(50000);
    for (int frame = 0; frame < 4; ++frame) {
        runtime.Tick();
        if (runtime.FrameErrorContains("watchdog")) return true;
    }
    return false;
}

} // namespace

BS_TEST_CASE(scripting_watchdog_covers_loop_shapes) {
    // Empty body: pure jump, no memory traffic at all.
    BS_CHECK(WatchdogStops("wd_empty.lua", "        while true do end\n"));
    // Local-state loop: no globals, arithmetic only.
    BS_CHECK(WatchdogStops("wd_local.lua",
        "        local i = 0\n        while true do i = i + 1 end\n"));
    // Numeric for over the full integer range.
    BS_CHECK(WatchdogStops("wd_for.lua",
        "        for i = 1, math.maxinteger do end\n"));
    // Allocation loop: forces GC work inside the loop.
    BS_CHECK(WatchdogStops("wd_alloc.lua",
        "        while true do local t = {} end\n"));
    // Unbounded recursion: deep calls, not just jumps.
    BS_CHECK(WatchdogStops("wd_recurse.lua",
        "        local function boom(n) return boom(n + 1) end\n"
        "        boom(1)\n"));
    // A loop entered after a coroutine park/resume: the resumed thread must
    // still carry a working hook on every frame.
    BS_CHECK(WatchdogStops("wd_after_wait.lua",
        "        banal.wait(0.05)\n"
        "        while true do end\n"));
    // A loop that swallows the watchdog error with pcall and retries: the
    // watchdog must keep throwing, not disarm after the first error.
    // (Regression: the disarm-on-throw let exactly this script run free.)
    BS_CHECK(WatchdogStops("wd_pcall_escape.lua",
        "        while true do\n"
        "            pcall(function() while true do end end)\n"
        "        end\n"));
    // Same escape through coroutine.resume: a dead-then-restarted thread must
    // stay watched.
    BS_CHECK(WatchdogStops("wd_resume_escape.lua",
        "        local co = coroutine.create(function() while true do end end)\n"
        "        while true do coroutine.resume(co) end\n"));
    // An xpcall whose error handler itself loops. The handler runs while the
    // error machinery holds the thread; an unprotected handler call is
    // invisible to the count hook (allowhook stays 0), so the loop ran free
    // for 25 s until the process was killed (external review, round 3).
    BS_CHECK(WatchdogStops("wd_xpcall_handler.lua",
        "        xpcall(function() error('boom') end,\n"
        "               function(err) local x = 0 while true do x = x + 1 end end)\n"));
    // A function that repeatedly calls itself through pcall: every level's
    // swallowed error runs the pcall machinery's error paths, which once
    // cleared the thread's hookability permanently - after one of these the
    // next loop shape ran completely unwatched (external review: hung 25 s).
    BS_CHECK(WatchdogStops("wd_pcall_recursion.lua",
        "        local f; f = function() pcall(f) pcall(f) end\n"
        "        while true do pcall(f) end\n"));
    // Slow text matching: many short matches in a loop burn real
    // instructions, so the instruction-count watchdog must catch it too.
    BS_CHECK(WatchdogStops("wd_string_pattern.lua",
        "        local s = string.rep('a', 200) .. 'b'\n"
        "        local n = 0\n"
        "        while true do\n"
        "            for _ in s:gmatch('^(a+)+$') do n = n + 1 end\n"
        "        end\n"));
}

// Killing one runaway script must not poison the scripts that follow it.
// Shortening the hook's check interval after an overrun is only safe while
// every later call restores it, and every fire must still count its full
// granularity: an earlier fix restored neither, so a *modest* script sharing
// the scene failed 14 of its next 20 frames (external review, round 3).
BS_TEST_CASE(scripting_watchdog_kills_only_the_runaway) {
    Runtime runtime;
    const fs::path bad = WriteScript(
        "innocent_bad.lua",
        "local Class = { frames = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    if self.frames == 1 then while true do end end\n"
        "end\n"
        "return Class\n");
    const fs::path good = WriteScript(
        "innocent_good.lua",
        "local Class = { frames = 0, sum = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    for i = 1, 50 do self.sum = self.sum + i end\n"
        "end\n"
        "return Class\n");

    const ecs::Entity runner = runtime.scene.CreateEntity("runner");
    runtime.scene.AddComponent<ecs::Transform>(runner);
    runtime.scene.AddComponent<ecs::ScriptComponent>(runner).scriptPath = bad.string();

    runtime.system->GetEngine().SetWatchdogBudget(50000);
    runtime.Tick();
    BS_CHECK(runtime.FrameErrorContains("watchdog"));

    // Twenty frames of an innocent, arithmetic-doing newcomer: none of them
    // may be reported, and all of them must have run.
    const ecs::Entity worker = runtime.scene.CreateEntity("worker");
    runtime.scene.AddComponent<ecs::Transform>(worker);
    runtime.scene.AddComponent<ecs::ScriptComponent>(worker).scriptPath = good.string();
    int innocentErrors = 0;
    for (int frame = 0; frame < 20; ++frame) {
        runtime.Tick();
        // Each Tick reports only that frame's failures; a frame error can
        // only be the worker's now, because the runner's loop already died.
        if (!runtime.system->GetFrameErrors().empty()) ++innocentErrors;
    }
    BS_CHECK_EQ(innocentErrors, 0);
    BS_CHECK_EQ(runtime.FieldInt(worker, "frames", -1), 20);
    BS_CHECK(runtime.FieldInt(worker, "sum", -1) > 0);
}

// --- coroutines -------------------------------------------------------------

BS_TEST_CASE(scripting_coroutine_wait_parks_an_entity) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "waiter.lua",
        "local Class = { frames = 0, waited = false, resumed = false }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    if not self.waited then\n"
        "        self.waited = true\n"
        "        banal.wait(0.25)\n"
        "        self.resumed = true\n"
        "    end\n"
        "end\n"
        "return Class\n");

    const ecs::Entity entity = runtime.scene.CreateEntity("waiter");
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();

    constexpr f32 kStep = 0.1f;
    runtime.Tick(kStep);
    BS_CHECK_EQ(runtime.FieldInt(entity, "frames", -1), 1);
    BS_CHECK(runtime.FieldBool(entity, "waited", false));
    BS_CHECK(!runtime.FieldBool(entity, "resumed", true));

    // 0.1, 0.2 then 0.3 seconds: the wait ends part-way through frame 4.
    runtime.Tick(kStep);
    runtime.Tick(kStep);
    BS_CHECK(!runtime.FieldBool(entity, "resumed", true));
    BS_CHECK_EQ(runtime.FieldInt(entity, "frames", -1), 1);

    runtime.Tick(kStep);
    BS_CHECK(runtime.FieldBool(entity, "resumed", false));
    // update is still the same call that parked: it does not restart.
    BS_CHECK_EQ(runtime.FieldInt(entity, "frames", -1), 1);

    runtime.Tick(kStep);
    BS_CHECK_EQ(runtime.FieldInt(entity, "frames", -1), 2);
    BS_CHECK(runtime.system->GetFrameErrors().empty());

    // The main state stays usable while an entity is parked mid-call.
    std::string error;
    BS_CHECK(RunChunk(*runtime.system, "if banal.entity.count() < 1 then error('no entities') end",
                      "main_state.lua", error));
}

// --- watchdog at the real (default) budget -----------------------------------
//
// Every shape above re-runs with SetWatchdogBudget(50000), a budget the
// production engine never uses. Each default-budget shape was reproduced
// hanging at the shipped 2,000,000-step budget long after the 50k tests went
// green (external review, round 4): a test tuned below the default cannot
// prove the shipped configuration is safe. If a shape regresses, these tests
// hang and ctest times them out.

BS_TEST_CASE(scripting_watchdog_default_budget_recursion) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "wd_def_pcall_recursion.lua",
        "local Class = { frames = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    if self.frames == 1 then\n"
        "        local f; f = function() pcall(f) pcall(f) end\n"
        "        while true do pcall(f) end\n"
        "    end\n"
        "end\n"
        "return Class\n");
    const ecs::Entity entity = runtime.scene.CreateEntity("runner");
    runtime.scene.AddComponent<ecs::Transform>(entity);
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();
    // Frame errors are per-frame: poll as the run unfolds.
    bool reported = false;
    const auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 4 && !reported; ++frame) {
        runtime.Tick();
        reported = runtime.FrameErrorContains("watchdog");
    }
    const double seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - start).count();
    BS_CHECK(reported);
    // Once froze for 50 s here while still passing the reported check.
    BS_CHECK(seconds < 3.0);
}

BS_TEST_CASE(scripting_watchdog_default_budget_xpcall_body_and_handler) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "wd_def_xpcall.lua",
        "local Class = { frames = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    if self.frames == 1 then\n"
        "        xpcall(function() while true do end end,\n"
        "               function(err) local x = 0 while true do x = x + 1 end end)\n"
        "    end\n"
        "end\n"
        "return Class\n");
    const ecs::Entity entity = runtime.scene.CreateEntity("runner");
    runtime.scene.AddComponent<ecs::Transform>(entity);
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();
    // Frame errors are per-frame: poll as the run unfolds.
    bool reported = false;
    for (int frame = 0; frame < 4 && !reported; ++frame) {
        runtime.Tick();
        reported = runtime.FrameErrorContains("watchdog");
    }
    BS_CHECK(reported);
}

// One string.find is a single C call, so the VM runs no instructions while a
// pattern such as repeated '.-' backtracks. The matcher calls the count hook
// itself (lstrlib.c), so the watchdog can still stop it.
BS_TEST_CASE(scripting_watchdog_stops_one_slow_match) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "wd_def_slow_match.lua",
        "local Class = { frames = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    if self.frames == 1 then\n"
        "        string.find(string.rep('a', 400), string.rep('.-', 8) .. 'b')\n"
        "    end\n"
        "end\n"
        "return Class\n");
    const ecs::Entity entity = runtime.scene.CreateEntity("runner");
    runtime.scene.AddComponent<ecs::Transform>(entity);
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();
    // Frame errors are per-frame: poll as the run unfolds (the fault only
    // happens on the first frame, guarded by self.frames == 1).
    bool reported = false;
    const auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 4 && !reported; ++frame) {
        runtime.Tick();
        reported = runtime.FrameErrorContains("watchdog");
    }
    const double seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - start).count();
    BS_CHECK(reported);
    BS_CHECK(seconds < 3.0);
}

// The pattern filter is gone, so ordinary patterns just run.
BS_TEST_CASE(scripting_ordinary_patterns_work) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "wd_ordinary_patterns.lua",
        "local Class = { frames = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    local a, b, c = string.match('2027-01-02', '(%d+)-(%d+)-(%d+)')\n"
        "    local d, e = ('10-20'):match('(%d+)-(%d+)')\n"
        "    local f, g = ('1+2'):match('(%d+)+(%d+)')\n"
        "    local h = string.find(string.rep('x', 1100000) .. 'y', 'y', 1, true)\n"
        "    if a == '2027' and b == '01' and c == '02' and d == '10'\n"
        "        and e == '20' and f == '1' and g == '2' and h == 1100001 then\n"
        "        self.ok = 1\n"
        "    end\n"
        "end\n"
        "return Class\n");
    const ecs::Entity entity = runtime.scene.CreateEntity("runner");
    runtime.scene.AddComponent<ecs::Transform>(entity);
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();
    runtime.Tick();
    BS_CHECK(runtime.system->GetFrameErrors().empty());
    BS_CHECK(runtime.FieldInt(entity, "ok", 0) == 1);
}

// A finalizer is the other blind spot by construction: the stock VM turns
// debug hooks off while __gc runs, so a looping cleanup function is invisible
// to any in-VM watchdog. The banal patch keeps the hook on; the finalizer
// runs protected, so the watchdog throw abandons that one finalizer with the
// standard '__gc' warning instead of hanging the machine.
BS_TEST_CASE(scripting_watchdog_stops_looping_finalizer) {
    Runtime runtime;
    lua_State* L = runtime.system->GetEngine().GetState();
    lua_newuserdata(L, 8);  // an object with a finalizer that never returns
    luaL_newmetatable(L, "banal.test.finalizer");  // pushes existing or new
    const int meta = lua_gettop(L);  // metatable on top, userdata below it
    // The finalizer is a *Lua* function: a C loop in __gc would be outside
    // the reach of any in-VM watchdog, so it would prove nothing here.
    luaL_loadstring(L, "while true do end");
    lua_setfield(L, meta, "__gc");
    lua_setmetatable(L, meta - 1);
    lua_pop(L, 1);  // drop the only reference: the next collection finalizes it

    const fs::path path = WriteScript(
        "wd_def_gc.lua",
        "local Class = { frames = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    collectgarbage('collect')\n"
        "end\n"
        "return Class\n");
    const ecs::Entity entity = runtime.scene.CreateEntity("runner");
    runtime.scene.AddComponent<ecs::Transform>(entity);
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();
    // Reaching frame 3 is the assertion: without the patch the first frame
    // never returns at all.
    for (int frame = 0; frame < 3; ++frame) runtime.Tick();
    BS_CHECK(runtime.FieldInt(entity, "frames", -1) >= 3);
}

// --- hot reload preserving state -------------------------------------------

BS_TEST_CASE(scripting_hot_reload_preserves_state) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "reloadable.lua",
        "local Class = { ticks = 0, step = 1 }\n"
        "function Class.update(self, dt)\n"
        "    self.ticks = self.ticks + self.step\n"
        "end\n"
        "function Class.onReload(self)\n"
        "    self.reloads = (self.reloads or 0) + 1\n"
        "end\n"
        "return Class\n");

    const ecs::Entity entity = runtime.scene.CreateEntity("reloadable");
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();

    runtime.Tick();
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "ticks", -1), 2);

    // The editor's "save": the file now moves by ten instead of one.
    WriteScript("reloadable.lua",
                "local Class = { ticks = 0, step = 10 }\n"
                "function Class.update(self, dt)\n"
                "    self.ticks = self.ticks + self.step\n"
                "end\n"
                "function Class.onReload(self)\n"
                "    self.reloads = (self.reloads or 0) + 1\n"
                "end\n"
                "return Class\n");

    std::string error;
    BS_CHECK(runtime.system->ReloadEntity(entity, error));
    // State survived the swap: nothing was re-initialised.
    BS_CHECK_EQ(runtime.FieldInt(entity, "ticks", -1), 2);
    BS_CHECK_EQ(runtime.FieldInt(entity, "reloads", -1), 1);

    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "ticks", -1), 12); // 2 + the new step

    // ReloadChanged picks up a file touched on disk (the watcher path), and
    // ReloadPath is the bulk reload the editor uses after a save.
    WriteScript("reloadable.lua",
                "local Class = { ticks = 0, step = 100 }\n"
                "function Class.update(self, dt)\n"
                "    self.ticks = self.ticks + self.step\n"
                "end\n"
                "function Class.onReload(self)\n"
                "    self.reloads = (self.reloads or 0) + 1\n"
                "end\n"
                "return Class\n");
    // Push the stamp forward so the change is visible even on a filesystem with
    // coarse modification times.
    const fs::file_time_type future = fs::last_write_time(path) + std::chrono::seconds(30);
    fs::last_write_time(path, future);
    BS_CHECK_EQ(runtime.system->ReloadChanged(runtime.scene), 1);
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "ticks", -1), 112);
    BS_CHECK_EQ(runtime.FieldInt(entity, "reloads", -1), 2);

    WriteScript("reloadable.lua",
                "local Class = { ticks = 0, step = 1000 }\n"
                "function Class.update(self, dt)\n"
                "    self.ticks = self.ticks + self.step\n"
                "end\n"
                "function Class.onReload(self)\n"
                "    self.reloads = (self.reloads or 0) + 1\n"
                "end\n"
                "return Class\n");
    BS_CHECK_EQ(runtime.system->ReloadPath(runtime.scene, path.string(), error), 1);
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "ticks", -1), 1112);
    BS_CHECK_EQ(runtime.FieldInt(entity, "reloads", -1), 3);
}

BS_TEST_CASE(scripting_broken_reload_keeps_the_old_class_running) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "sturdy.lua",
        "local Class = { ticks = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.ticks = self.ticks + 1\n"
        "end\n"
        "return Class\n");

    const ecs::Entity entity = runtime.scene.CreateEntity("sturdy");
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "ticks", -1), 1);

    WriteScript("sturdy.lua", "local Class = { ticks = 0\nthis is not lua\nreturn Class\n");
    std::string error;
    BS_CHECK(!runtime.system->ReloadEntity(entity, error));
    BS_CHECK(!error.empty());
    BS_CHECK(runtime.system->GetLoadFailures().count(path.string()) == 1);

    // The old behaviour keeps running, and so does the entity.
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "ticks", -1), 2);
    BS_CHECK(runtime.system->IsAttached(entity));

    // A later good save goes through as normal.
    WriteScript("sturdy.lua",
                "local Class = { ticks = 0, fixed = true }\n"
                "function Class.update(self, dt)\n"
                "    self.ticks = self.ticks + 1\n"
                "end\n"
                "return Class\n");
    BS_CHECK(runtime.system->ReloadEntity(entity, error));
    BS_CHECK(runtime.system->GetLoadFailures().empty());
    BS_CHECK(runtime.FieldBool(entity, "fixed", false));
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "ticks", -1), 3);
}

// --- ScriptVariables sync ---------------------------------------------------

BS_TEST_CASE(scripting_variables_round_trip_through_the_component) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "vars.lua",
        "local Class = { tick = 0 }\n"
        "function Class.init(self)\n"
        "    self.seededHp = banal.variable.get('hp', -1)\n"
        "    self.seededLabel = banal.variable.get('label', 'none')\n"
        "    self.missing = banal.variable.get('nope', 'fallback')\n"
        "    banal.variable.set('ammo', 30)\n"
        "    self.count = 0\n"
        "    for _ in pairs(banal.variable.all()) do self.count = self.count + 1 end\n"
        "    self.names = table.concat(banal.variable.names(), ',')\n"
        "end\n"
        "function Class.update(self, dt)\n"
        "    self.tick = self.tick + 1\n"
        "    if self.tick == 2 then\n"
        "        self.removed = banal.variable.remove('ammo')\n"
        "    end\n"
        "end\n"
        "return Class\n");

    const ecs::Entity entity = runtime.scene.CreateEntity("vars");
    // An inspector edit made before the script ever ran: the blob is the source of
    // truth and seeds the instance table on attach.
    ecs::ScriptVariables& variables = runtime.scene.AddComponent<ecs::ScriptVariables>(entity);
    variables.variablesJson = R"({"hp":7,"label":"hero"})";
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();

    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "seededHp", -1), 7);
    BS_CHECK_EQ(runtime.FieldInt(entity, "hp", -1), 7); // seeded as a field too
    BS_CHECK(runtime.FieldString(entity, "seededLabel") == "hero");
    BS_CHECK(runtime.FieldString(entity, "missing") == "fallback");
    BS_CHECK_EQ(runtime.FieldInt(entity, "count", -1), 3);
    BS_CHECK(runtime.FieldString(entity, "names").find("ammo") != std::string::npos);

    Json stored = Json::parse(runtime.scene.GetComponent<ecs::ScriptVariables>(entity)->variablesJson);
    BS_CHECK(stored.contains("ammo"));
    BS_CHECK_EQ(stored["ammo"].asInt(), 30);
    BS_CHECK_EQ(stored["hp"].asInt(), 7);

    runtime.Tick(); // the script removes one variable
    BS_CHECK(runtime.FieldBool(entity, "removed", false));
    stored = Json::parse(runtime.scene.GetComponent<ecs::ScriptVariables>(entity)->variablesJson);
    BS_CHECK(!stored.contains("ammo"));
    BS_CHECK_EQ(stored["hp"].asInt(), 7);
}

// --- the scripted API ------------------------------------------------------

BS_TEST_CASE(scripting_component_transform_entity_and_scene_api) {
    Runtime runtime("api scene");
    const fs::path path = WriteScript(
        "api_tour.lua",
        "local Class = { ok = false }\n"
        "function Class.init(self)\n"
        "    banal.transform.setPosition(1, 2, 3)\n"
        "    banal.transform.translate(1, 0, 0)\n"
        "    local position = banal.transform.getPosition()\n"
        "    self.readX, self.readY, self.readZ = position.x, position.y, position.z\n"
        "    banal.transform.setScale(2, 2, 2)\n"
        "    self.scaleZ = banal.transform.getScale().z\n"
        "    banal.transform.setRotation(0, 1, 0, 0)\n"
        "    local rotation = banal.transform.getRotation()\n"
        "    self.rotationW, self.rotationX = rotation.w, rotation.x\n"
        "    -- the table form of a setter, with an explicit target entity\n"
        "    self.other = banal.entity.find('other entity')\n"
        "    local moved = { x = 5, y = 6, z = 7 }\n"
        "    banal.transform.setPosition(moved, self.other)\n"
        "    banal.component.add('Tag')\n"
        "    self.hasTag = banal.component.exists('Tag')\n"
        "    banal.component.set('Tag', 'label', 'tagged')\n"
        "    self.tagLabel = banal.component.get('Tag', 'label')\n"
        "    self.tagFields = table.concat(banal.component.fields('Tag'), ',')\n"
        "    self.components = table.concat(banal.component.list(), ',')\n"
        "    banal.component.remove('Tag')\n"
        "    self.tagGone = not banal.component.exists('Tag')\n"
        "    banal.entity.setName('script named')\n"
        "    self.scratch = banal.entity.create('scratch')\n"
        "    self.found = banal.entity.find('scratch')\n"
        "    self.entities = banal.entity.count()\n"
        "    self.validScratch = banal.entity.isValid(self.scratch)\n"
        "    banal.entity.setActive(false, self.scratch)\n"
        "    self.scratchActive = banal.entity.isActive(self.scratch)\n"
        "    self.clamped = banal.math.clamp(7, 0, 5)\n"
        "    self.lerped = banal.math.lerp(0, 10, 0.25)\n"
        "    self.signed = banal.math.sign(-4)\n"
        "    self.delta, self.total, self.frame = banal.time.delta(), banal.time.total(),\n"
        "                                                  banal.time.frame()\n"
        "    self.sceneName = banal.scene.name()\n"
        "    self.gravity = banal.scene.gravity().y\n"
        "    self.fixed = banal.scene.fixedTimestep()\n"
        "    banal.scene.setGravity(0, -20, 0)\n"
        "    banal.scene.setName('renamed scene')\n"
        "    banal.log('info', 'api tour from a script')\n"
        "    self.ok = true\n"
        "end\n"
        "return Class\n");

    const ecs::Entity entity = runtime.scene.CreateEntity("api entity");
    runtime.scene.AddComponent<ecs::Transform>(entity);
    const ecs::Entity other = runtime.scene.CreateEntity("other entity");
    runtime.scene.AddComponent<ecs::Transform>(other);
    ecs::ScriptComponent& script = runtime.scene.AddComponent<ecs::ScriptComponent>(entity);
    script.scriptPath = path.string();

    runtime.Tick(0.25f);

    BS_CHECK(runtime.system->GetFrameErrors().empty());
    BS_CHECK(runtime.FieldBool(entity, "ok", false));

    // Transform: setPosition(1,2,3) then translate(1,0,0).
    const Transform placed = runtime.scene.GetLocalTransform(entity);
    BS_CHECK(std::fabs(placed.position.x - 2.0f) < 1e-5f);
    BS_CHECK(std::fabs(placed.position.y - 2.0f) < 1e-5f);
    BS_CHECK(std::fabs(placed.position.z - 3.0f) < 1e-5f);
    BS_CHECK(std::fabs(placed.scale.x - 2.0f) < 1e-5f);
    BS_CHECK(std::fabs(placed.rotation.w - 0.0f) < 1e-5f);
    BS_CHECK(std::fabs(placed.rotation.x - 1.0f) < 1e-5f);
    BS_CHECK_EQ(runtime.FieldInt(entity, "readX", -1), 2);
    BS_CHECK_EQ(runtime.FieldInt(entity, "readY", -1), 2);
    BS_CHECK_EQ(runtime.FieldInt(entity, "readZ", -1), 3);
    BS_CHECK_EQ(runtime.FieldInt(entity, "scaleZ", -1), 2);
    BS_CHECK_EQ(runtime.FieldInt(entity, "rotationW", -1), 0);
    BS_CHECK_EQ(runtime.FieldInt(entity, "rotationX", -1), 1);
    // The table form targeted the *other* entity, not the caller.
    const Transform moved = runtime.scene.GetLocalTransform(other);
    BS_CHECK(std::fabs(moved.position.x - 5.0f) < 1e-5f);
    BS_CHECK(std::fabs(moved.position.z - 7.0f) < 1e-5f);

    // Components by reflection name.
    BS_CHECK(runtime.FieldBool(entity, "hasTag", false));
    BS_CHECK(runtime.FieldString(entity, "tagLabel") == "tagged");
    BS_CHECK(runtime.FieldString(entity, "tagFields").find("label") != std::string::npos);
    BS_CHECK(runtime.FieldString(entity, "components").find("ScriptComponent") != std::string::npos);
    BS_CHECK(runtime.FieldBool(entity, "tagGone", false));

    // Entities: this one, the scene's second entity, and the scratch created above.
    BS_CHECK_EQ(runtime.FieldInt(entity, "found", -1), runtime.FieldInt(entity, "scratch", -2));
    BS_CHECK_EQ(runtime.FieldInt(entity, "entities", -1), 3);
    BS_CHECK(runtime.FieldBool(entity, "validScratch", false));
    BS_CHECK(!runtime.FieldBool(entity, "scratchActive", true));
    BS_CHECK(runtime.scene.GetComponent<ecs::Name>(entity)->value == "script named");

    // Math, time, scene.
    BS_CHECK_EQ(runtime.FieldInt(entity, "clamped", -1), 5);
    BS_CHECK(std::fabs(runtime.FieldNumber(entity, "lerped", 0.0) - 2.5) < 1e-6);
    BS_CHECK_EQ(runtime.FieldInt(entity, "signed", 0), -1);
    BS_CHECK(std::fabs(runtime.FieldNumber(entity, "delta", 0.0) - 0.25) < 1e-6);
    BS_CHECK(std::fabs(runtime.FieldNumber(entity, "total", 0.0) - 0.25) < 1e-6);
    BS_CHECK(runtime.FieldInt(entity, "frame", 0) >= 1);
    BS_CHECK(runtime.FieldString(entity, "sceneName") == "api scene");
    BS_CHECK(runtime.FieldNumber(entity, "gravity", 0.0) < -9.0);
    BS_CHECK(std::fabs(runtime.FieldNumber(entity, "fixed", 0.0) - (1.0 / 60.0)) < 1e-4);
    BS_CHECK(runtime.scene.GetName() == "renamed scene");
    BS_CHECK(std::fabs(runtime.scene.GetSettings().gravity.y + 20.0f) < 1e-5f);
}

// --- failures are data, not crashes ---------------------------------------

BS_TEST_CASE(scripting_script_errors_are_reported_and_the_entity_keeps_running) {
    Runtime runtime;
    const fs::path path = WriteScript(
        "flaky.lua",
        "local Class = { frames = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    if self.frames == 1 then\n"
        "        error('boom')\n"
        "    end\n"
        "end\n"
        "return Class\n");

    const ecs::Entity entity = runtime.scene.CreateEntity("flaky");
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();

    runtime.Tick();
    BS_CHECK_EQ(runtime.system->GetFrameErrors().size(), 1u);
    BS_CHECK(runtime.FrameErrorContains("boom"));
    // The error names the entity, because that is the only way to find it in a
    // scene with a thousand scripts.
    BS_CHECK(runtime.FrameErrorContains(std::to_string(entity.GetId())));

    runtime.Tick();
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "frames", -1), 3);
    BS_CHECK(runtime.system->IsAttached(entity));
}

BS_TEST_CASE(scripting_missing_file_is_reported_once_and_retried_on_reload) {
    Runtime runtime;
    const std::string missing = (ScriptDirectory() / "does_not_exist.lua").string();

    const ecs::Entity entity = runtime.scene.CreateEntity("missing");
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = missing;

    runtime.Tick();
    BS_CHECK_EQ(static_cast<i64>(runtime.system->GetInstanceCount()), 0);
    BS_CHECK_EQ(static_cast<i64>(runtime.system->GetLoadFailures().size()), 1);
    BS_CHECK(runtime.system->GetLoadFailures().count(missing) == 1);
    BS_CHECK(runtime.system->GetLoadFailures().at(missing).find("does_not_exist") != std::string::npos);

    runtime.Tick();
    runtime.Tick(); // no retry storm: still exactly one reported failure
    BS_CHECK_EQ(static_cast<i64>(runtime.system->GetLoadFailures().size()), 1);

    // Save the file, ask for a reload, and the entity comes alive with no new
    // component edits.
    const fs::path path = WriteScript("does_not_exist.lua",
                                      "local Class = { recovered = true }\nreturn Class\n");
    std::string error;
    BS_CHECK_EQ(runtime.system->ReloadPath(runtime.scene, path.string(), error), 0);
    runtime.Tick();
    BS_CHECK_EQ(static_cast<i64>(runtime.system->GetInstanceCount()), 1);
    BS_CHECK(runtime.system->GetLoadFailures().empty());
    BS_CHECK(runtime.FieldBool(entity, "recovered", false));
}

// --- lifecycle --------------------------------------------------------------

BS_TEST_CASE(scripting_lifecycle_detach_path_change_and_shutdown) {
    Runtime runtime;
    const fs::path first = WriteScript(
        "life_a.lua",
        "local Class = { frames = 0 }\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "end\n"
        "function Class.shutdown(self)\n"
        "    banal.variable.set('goodbye', self.frames)\n"
        "end\n"
        "return Class\n");
    const fs::path second = WriteScript("life_b.lua", "local Class = { fresh = true }\nreturn Class\n");

    const ecs::Entity entity = runtime.scene.CreateEntity("life");
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = first.string();
    runtime.scene.AddComponent<ecs::ScriptVariables>(entity);

    runtime.Tick();
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "frames", -1), 2);

    // A different script is a different behaviour: state is not carried over.
    runtime.scene.GetComponent<ecs::ScriptComponent>(entity)->scriptPath = second.string();
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "frames", -1), -1); // the old field is gone
    BS_CHECK(runtime.FieldBool(entity, "fresh", false));
    BS_CHECK_EQ(static_cast<i64>(runtime.system->GetInstanceCount()), 1);

    // Disabling the component detaches on the next frame, and shutdown runs while
    // the entity is still alive, so it can still write its own state.
    runtime.scene.GetComponent<ecs::ScriptComponent>(entity)->enabled = false;
    runtime.Tick();
    BS_CHECK_EQ(static_cast<i64>(runtime.system->GetInstanceCount()), 0);
    BS_CHECK(!runtime.system->IsAttached(entity));

    // Re-enable: attach runs again from a clean instance.
    runtime.scene.GetComponent<ecs::ScriptComponent>(entity)->enabled = true;
    runtime.scene.GetComponent<ecs::ScriptComponent>(entity)->scriptPath = first.string();
    runtime.Tick();
    BS_CHECK_EQ(runtime.FieldInt(entity, "frames", -1), 1);

    // Explicit detach runs shutdown, and the destroyed entity is dropped.
    runtime.system->DetachEntity(entity);
    BS_CHECK(!runtime.system->IsAttached(entity));
    Json goodbye = Json::parse(runtime.scene.GetComponent<ecs::ScriptVariables>(entity)->variablesJson);
    BS_CHECK(goodbye.contains("goodbye"));

    const ecs::Entity doomed = runtime.scene.CreateEntity("doomed");
    runtime.scene.AddComponent<ecs::ScriptComponent>(doomed).scriptPath = first.string();
    runtime.Tick();
    BS_CHECK(runtime.system->IsAttached(doomed));
    runtime.scene.DestroyEntity(doomed);
    // Destruction is deferred to the end of the frame (spec 05), and scripts run
    // before that flush, so the entity gets one last frame and is dropped next one.
    runtime.Tick();
    BS_CHECK(runtime.system->IsAttached(doomed));
    runtime.Tick();
    BS_CHECK(!runtime.system->IsAttached(doomed));
}

// --- the coverage gate (spec 09) -------------------------------------------

BS_TEST_CASE(scripting_coverage_gate_covers_the_scripted_api) {
    Runtime runtime("coverage");
    // One script that touches every corner of the surface. The gate does not
    // care that it is unrealistic as gameplay; it exists so that API nobody can
    // reach from a script stops accumulating unnoticed.
    const fs::path path = WriteScript(
        "tour.lua",
        "local Class = { frames = 0, done = false }\n"
        "function Class.init(self)\n"
        "    banal.log('info', 'tour')\n"
        "    self.a, self.b, self.c = banal.time.delta(), banal.time.total(), banal.time.frame()\n"
        "    self.id = banal.entity.id()\n"
        "    self.name = banal.entity.name()\n"
        "    banal.entity.setName('tour entity')\n"
        "    self.isValid = banal.entity.isValid()\n"
        "    self.active = banal.entity.isActive()\n"
        "    banal.entity.setActive(true)\n"
        "    self.scratch = banal.entity.create('tour scratch')\n"
        "    self.found = banal.entity.find('tour scratch')\n"
        "    self.entities = banal.entity.count()\n"
        "    banal.entity.setActive(false, self.scratch)\n"
        "    banal.entity.destroy(self.scratch)\n"
        "    banal.transform.setPosition(1, 2, 3)\n"
        "    banal.transform.translate(1, 1, 1)\n"
        "    self.position = banal.transform.getPosition()\n"
        "    banal.transform.setScale(2, 2, 2)\n"
        "    self.scale = banal.transform.getScale()\n"
        "    banal.transform.setRotation(1, 0, 0, 0)\n"
        "    self.rotation = banal.transform.getRotation()\n"
        "    banal.component.add('Tag')\n"
        "    self.hasTag = banal.component.exists('Tag')\n"
        "    banal.component.set('Tag', 'label', 'tour tag')\n"
        "    self.tag = banal.component.get('Tag', 'label')\n"
        "    self.fields = banal.component.fields('Tag')\n"
        "    self.list = banal.component.list()\n"
        "    banal.component.remove('Tag')\n"
        "    banal.variable.set('hp', 5)\n"
        "    self.hp = banal.variable.get('hp', 0)\n"
        "    self.hasHp = banal.variable.exists('hp')\n"
        "    self.variables = banal.variable.all()\n"
        "    self.variableNames = banal.variable.names()\n"
        "    banal.variable.remove('hp')\n"
        "    self.sceneName = banal.scene.name()\n"
        "    banal.scene.setName('coverage scene')\n"
        "    self.gravity = banal.scene.gravity()\n"
        "    banal.scene.setGravity(0, -20, 0)\n"
        "    self.fixed = banal.scene.fixedTimestep()\n"
        "    self.clamped = banal.math.clamp(7, 0, 5)\n"
        "    self.lerped = banal.math.lerp(0, 10, 0.5)\n"
        "    self.signed = banal.math.sign(-4)\n"
        "    self.hooks = banal.script.hooks()\n"
        "    self.scriptPath = banal.script.path()\n"
        "    self.done = true\n"
        "end\n"
        "function Class.update(self, dt)\n"
        "    self.frames = self.frames + 1\n"
        "    if self.frames == 1 then\n"
        "        banal.wait(0.05)\n"
        "        self.waited = true\n"
        "        self.reloaded = banal.script.reload()\n"
        "    end\n"
        "    if self.frames == 2 then\n"
        "        self.reloadedOther = banal.script.reloadEntity(self.id)\n"
        "    end\n"
        "end\n"
        "return Class\n");

    const ecs::Entity entity = runtime.scene.CreateEntity("tour entity");
    runtime.scene.AddComponent<ecs::Transform>(entity);
    runtime.scene.AddComponent<ecs::ScriptComponent>(entity).scriptPath = path.string();

    for (i32 frame = 0; frame < 4; ++frame) {
        runtime.Tick(0.1f);
    }

    BS_CHECK(runtime.system->GetFrameErrors().empty());
    BS_CHECK(runtime.FieldBool(entity, "done", false));
    BS_CHECK(runtime.FieldBool(entity, "waited", false));
    BS_CHECK_EQ(static_cast<i64>(runtime.system->GetInstanceCount()), 1); // reload kept it alive

    ScriptEngine& engine = runtime.system->GetEngine();
    const ScriptApiCoverage coverage = engine.GetCoverage();
    std::printf("script API coverage %s\n", coverage.Format().c_str());
    for (const std::string& name : coverage.uncovered) {
        std::printf("  uncovered: %s\n", name.c_str());
    }

    BS_CHECK_EQ(coverage.registered, static_cast<i64>(engine.GetRegisteredApi().size()));
    BS_CHECK(coverage.called > 0);
    BS_CHECK(coverage.untracked.empty()); // no name recorded that is not registered
    BS_CHECK(coverage.Format().find('/') != std::string::npos);
    // Spec 09's gate, as a number the CI can fail on.
    BS_CHECK(PassesCoverageGate(coverage));
    BS_CHECK(coverage.ratio >= kCoverageGateMinimum);

    // A stricter project can raise the bar without touching the library.
    BS_CHECK(!PassesCoverageGate(coverage, 1.01));

    engine.ResetCoverage();
    BS_CHECK_EQ(engine.GetCoverage().called, 0);
    BS_CHECK_EQ(engine.GetCoverage().uncovered.size(), engine.GetCoverage().registered);
}
