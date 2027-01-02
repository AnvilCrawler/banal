// banal/scripting/src/ScriptEngine.cpp — the Lua machine, sandbox, watchdog and
// coverage instrumentation (spec 09).
//
// Stack discipline: every entry point takes a stack mark on entry and restores
// it on every exit path, so a script error can never leak values into the
// engine's machine. sol2 is built with SOL_DEFAULT_PASS_ON_ERROR (see the module
// CMakeLists), so a script error is a value to inspect rather than a C++
// exception travelling through engine code.
#include <banal/scripting/ScriptEngine.hpp>

#include "ScriptApi.hpp"
#include "ScriptPrelude.hpp"

#include <banal/core/Logging.hpp>
#include <banal/ecs/Scene.hpp> // RequestReload checks the entity against the live scene

#include <algorithm>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace banal::scripting {
namespace {

// What a sandboxed script may see from the base libraries. Everything else that
// really exists in _G — io, os, debug, package, require, load, dofile — is
// deliberately absent, so script code cannot reach files, processes or the
// engine's own state (spec 09 sandbox).
constexpr const char* s_SandboxGlobals[] = {
    "assert", "error", "type", "tostring", "tonumber", "select",
    "pairs", "ipairs", "next",
    "rawget", "rawset", "rawequal",
    "setmetatable", "getmetatable",
    "pcall", "xpcall",
    "math", "string", "table", "coroutine", "utf8",
};

// Deepest Lua-table/JSON nesting accepted, so a self-referential table handed to
// the API blows the conversion instead of the C stack.
constexpr int kMaxConvertDepth = 16;

// print() stays available because scripts reach for it, but it goes to the
// engine log instead of the process stdout.
int SandboxPrint(lua_State* L) {
    std::string text;
    const int count = lua_gettop(L);
    for (int argument = 1; argument <= count; ++argument) {
        if (argument > 1) {
            text += "\t";
        }
        text += LuaValueText(L, argument);
    }
    bs_debug("lua: " + text);
    return 0;
}

// The coverage counter the instrumentation wrappers call. It is reachable while
// the runtime is being installed and dropped from the sandbox again afterwards,
// so script code can neither inflate its own coverage nor cost the wrappers
// their access to it (the wrappers hold it as an upvalue).
int CoverageCounter(lua_State* L) {
    ScriptEngine* engine = ScriptEngine::FromState(L);
    const char* name = luaL_checkstring(L, 1);
    if (engine != nullptr && name != nullptr) {
        engine->RecordApiCall(name);
    }
    return 0;
}

std::string JoinNames(const std::vector<std::string>& names) {
    std::string text;
    for (const std::string& name : names) {
        if (!text.empty()) {
            text += ", ";
        }
        text += name;
    }
    return text;
}

// --- guarded string matching -------------------------------------------------
//
// A pattern-free match over a huge subject is O(n) per call, so even uncapped
// it stays watchdog-visible; the cap just keeps a single call bounded.
constexpr size_t kMaxMatchSubjectBytes = 1u << 20;  // 1 MiB
//
// The instruction-count watchdog cannot interrupt a *single* C call: Lua
// patterns run through one opaque call in lstrlib, and a nested quantifier
// like '(a+)+' backtracks exponentially (2^n), so one string.find over 60 'a'
// characters outlives any budget (external review round 4: "a single slow
// text match ran past 25 s"). The counter can only catch loops between calls,
// so the pathological class is rejected before it runs: without a quantifier
// inside a quantified capture, Lua pattern matching stays bounded near O(n*m)
// and the watchdog regains control between calls.

bool PatternHasNestedQuantifier(std::string_view pattern) {
    size_t i = 0;
    const size_t n = pattern.size();
    bool inCapture = false;
    bool captureHasQuantifier = false;
    while (i < n) {
        const char c = pattern[i];
        if (c == '%') {
            // '%bxy' is one element consuming its two delimiter chars.
            i += (i + 1 < n && pattern[i + 1] == 'b') ? 4 : 2;
            continue;
        }
        if (c == '[') {
            // A class is one element: ']', '^' after '[', and '%x' inside it
            // are data, so scan the class whole (a '*' inside [a*b] is a
            // literal, not a quantifier).
            size_t j = i + 1;
            if (j < n && pattern[j] == '^') ++j;
            if (j < n && pattern[j] == ']') ++j;
            while (j < n && pattern[j] != ']') {
                if (pattern[j] == '%') ++j;
                ++j;
            }
            i = j + 1;  // past the ']' (or the end; stock Lua reports the error)
            continue;
        }
        if (c == '(') {
            inCapture = true;
            captureHasQuantifier = false;
            ++i;
            continue;
        }
        if (c == ')') {
            if (inCapture && captureHasQuantifier && i + 1 < n) {
                const char q = pattern[i + 1];
                if (q == '+' || q == '*' || q == '-' || q == '?') {
                    return true;
                }
            }
            inCapture = false;
            captureHasQuantifier = false;
            ++i;
            continue;
        }
        if (c == '+' || c == '*' || c == '-' || c == '?') {
            if (inCapture) {
                captureHasQuantifier = true;
            }
        }
        ++i;
    }
    return false;
}

// Wrapper installed over string.find/match/gmatch/gsub (upvalue 1 holds the
// original). Every call path - string.find(s, p) and s:find(p) alike - goes
// through the library table the metatable's __index points at, so wrapping
// that table once covers both.
int GuardedStringMatch(lua_State* L) {
    const int arguments = lua_gettop(L);
    if (arguments >= 1 && lua_isstring(L, 1) &&
        lua_rawlen(L, 1) > kMaxMatchSubjectBytes) {
        return luaL_error(L,
                          "watchdog: string of %d bytes exceeds the %d-byte limit for pattern matching",
                          static_cast<int>(lua_rawlen(L, 1)),
                          static_cast<int>(kMaxMatchSubjectBytes));
    }
    if (arguments >= 2 && lua_isstring(L, 2)) {
        std::string_view pattern;
        pattern = std::string_view(lua_tostring(L, 2),
                                   static_cast<size_t>(lua_rawlen(L, 2)));
        if (PatternHasNestedQuantifier(pattern)) {
            // C-formatted: lua_pushfstring has no '%.*s' precision option.
            char message[256];
            std::snprintf(message, sizeof(message),
                          "watchdog: rejected string pattern '%.*s': a quantifier inside a "
                          "quantified capture backtracks exponentially and cannot be interrupted",
                          static_cast<int>(pattern.size()), pattern.data());
            return luaL_error(L, "%s", message);
        }
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    for (int argument = 1; argument <= arguments; ++argument) {
        lua_pushvalue(L, argument);
    }
    lua_call(L, arguments, LUA_MULTRET);
    return lua_gettop(L) - 1;
}

void WrapStringMatchLibrary(lua_State* L) {
    lua_getglobal(L, "string");
    for (const char* name : {"find", "match", "gmatch", "gsub"}) {
        lua_getfield(L, -1, name);
        lua_pushcclosure(L, &GuardedStringMatch, 1);
        lua_setfield(L, -2, name);
    }
    lua_pop(L, 1);
}

} // namespace

std::string LuaValueText(lua_State* L, int index) {
    if (L == nullptr) {
        return "<no lua state>";
    }
    // luaL_tolstring works for every type (and honours __tostring), which is the
    // only safe way to render an error object: a script may raise any value.
    const char* text = luaL_tolstring(L, index, nullptr);
    std::string result = text != nullptr ? text : "<unreadable lua value>";
    lua_pop(L, 1);
    return result;
}

std::string ScriptApiCoverage::Format() const {
    std::ostringstream text;
    text << "script API coverage " << called << "/" << registered << " ("
         << std::fixed << std::setprecision(1) << (ratio * 100.0) << "%)";
    if (!uncovered.empty()) {
        text << "; never called: " << JoinNames(uncovered);
    }
    if (!untracked.empty()) {
        text << "; not registered: " << JoinNames(untracked);
    }
    return text.str();
}

ScriptEngine::ScriptEngine() {
    m_State = Scope<sol::state>::Create();
    lua_State* L = GetState();

    // The bound API and the watchdog find their engine in Lua's extra space. New
    // threads get a copy of those bytes (lstate.c), which is what lets a
    // coroutine's hook and callbacks reach the same engine.
    *static_cast<ScriptEngine**>(lua_getextraspace(L)) = this;

    // Installed once, for the main state and every thread created from it. The
    // hook body is gated by m_WatchdogArmed, so only the calls ScriptSystem
    // arms are actually limited (spec 09 watchdog). COUNT only: MASKRET used to
    // be needed so rethook() would restore L->allowhook after the error
    // machinery cleared it, but the banal patches in ldo.c restore allowhook on
    // every unprotect path whenever a hook is installed, making the return
    // event dead weight - and it was measurable dead weight: firing a C hook
    // on every function return cost ~19% on call-heavy scripts (external
    // review round 4: 19.8 -> 23.5 ms per frame).
    lua_sethook(L, &ScriptEngine::WatchdogHook, LUA_MASKCOUNT,
                static_cast<int>(kWatchdogGranularity));

    m_State->open_libraries(sol::lib::base, sol::lib::coroutine, sol::lib::math,
                            sol::lib::string, sol::lib::table, sol::lib::utf8);

    // Before any environment copies it: the guard must be in the one table the
    // string metatable's __index also points at (see GuardedStringMatch).
    WrapStringMatchLibrary(GetState());

    BuildSandbox();
    RegisterApi();

    std::string error;
    if (!RunSource(kScriptRuntimeSource, "banal/runtime.lua", error)) {
        bs_error("banal: the script runtime failed to load: " + error);
        return;
    }
    InstallCoverageHooks();

    // The driver is lifted out of the sandbox into a registry reference, so no
    // script can call or replace the code that runs it.
    lua_rawgeti(L, LUA_REGISTRYINDEX, m_SandboxReference);
    lua_getfield(L, -1, "__banal_driver");
    if (lua_isfunction(L, -1)) {
        m_DriverReference = luaL_ref(L, LUA_REGISTRYINDEX);
    } else {
        lua_pop(L, 1);
        bs_error("banal: the script runtime has no coroutine driver");
    }
    lua_pushnil(L);
    lua_setfield(L, -2, "__banal_driver");
    lua_pop(L, 1);
}

ScriptEngine::~ScriptEngine() {
    // The banal lgc patch keeps debug hooks on during __gc finalizers, so
    // closing the machine is observable after all. Disarming here (the old
    // behaviour) let a looping Lua finalizer hang lua_close forever. The
    // throw that a budget overrun raises lands inside GCTM's protected
    // call, which stock Lua handles by warning and abandoning just that one
    // finalizer - so close the state under an armed hook with a
    // shutdown-sized budget instead (external review round 4: a looping
    // __gc cleanup function ran until it was stopped). Closing here, not in
    // the Scope destructor, keeps `this` valid for the hook while finalizers
    // still run; after this line there is no state for the hook to fire in.
    lua_State* L = m_State != nullptr ? m_State->lua_state() : nullptr;
    if (L != nullptr) {
        m_WatchdogSeconds = 5.0;
        m_WatchdogBudget = 2'000'000'000LL;
        ArmWatchdog(L);
        ReleaseReference(m_DriverReference);
        ReleaseReference(m_SandboxReference);
        m_DriverReference = kNoReference;
        m_SandboxReference = kNoReference;
        m_CurrentInstance = nullptr;
        // The sandbox is a registry reference: release it while the state is
        // alive, before closing (its destructor would dereference a closed VM
        // otherwise, and member destructors run after this body).
        m_Sandbox = sol::environment();
        m_State = Scope<sol::state>();  // lua_close runs now, watched
    }
}

const char* ScriptEngine::GetRuntimeSource() {
    return kScriptRuntimeSource;
}

void ScriptEngine::SetTime(f32 delta, f32 total, u64 frameCount) {
    m_DeltaTime = delta;
    m_TotalTime = total;
    m_FrameCount = frameCount;
}

void ScriptEngine::AdvanceTime(f32 delta) {
    m_DeltaTime = delta;
    m_TotalTime += delta;
    ++m_FrameCount;
}

void ScriptEngine::ArmWatchdog(lua_State* state) {
    // Wall-clock backstop: the hook checks the deadline whenever it fires, and
    // the COUNT gate in ldo.c guarantees it fires even where stock Lua would
    // skip it (message handlers, GC unwinding). With a live hook plus
    // time bound, no script shape can outlive the deadline by more than one
    // granularity's worth of instructions.
    m_WatchdogDeadline = std::chrono::steady_clock::now() +
                         std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                             std::chrono::duration<double>(m_WatchdogSeconds));
    m_WatchdogSteps = 0;
    m_WatchdogArmed = true;
    // Re-install the counting interval on the executing state for this call.
    // A budget overrun shortens it (see WatchdogHook) so throws escape
    // catchers quickly; without restoring it here, the next - innocent -
    // script would still fire once per instruction while every fire keeps
    // counting a full granularity, so it would "exceed" its budget a thousand
    // times sooner than it really does and be killed for nothing (external
    // review: innocent entities failed 14 of 20 frames after one bad script
    // was stopped).
    lua_sethook(state, &ScriptEngine::WatchdogHook, LUA_MASKCOUNT,
                static_cast<int>(kWatchdogGranularity));
}

void ScriptEngine::WatchdogHook(lua_State* L, lua_Debug* where) {
    // The mask is COUNT-only (see the constructor for why the return event was
    // dropped); the event test is a cheap belt-and-braces in case a future
    // mask change makes other events fire here.
    if (where != nullptr && where->event != LUA_HOOKCOUNT) {
        return;
    }
    ScriptEngine* engine = FromState(L);
    if (engine == nullptr || !engine->m_WatchdogArmed) {
        return;
    }
    engine->m_WatchdogSteps += kWatchdogGranularity;
    // The deadline is the shape-independent bound: instruction loops, C-bound
    // storms (pcall recursion spends its whole instruction budget inside
    // error handling, which took tens of seconds), and hooked GC finalizers
    // all stop within one granularity of it.
    const bool outOfSteps = engine->m_WatchdogSteps > engine->m_WatchdogBudget;
    const bool outOfTime = !outOfSteps &&
        std::chrono::steady_clock::now() >= engine->m_WatchdogDeadline;
    if (outOfSteps || outOfTime) {
        // Stay armed: the budget is per call, so it re-arms at the next
        // ArmWatchdog. Disarming here (as this once did) let any script that
        // catches the error with pcall/coroutine.resume escape the watchdog
        // entirely and spin forever: after the first swallowed error the VM
        // ran completely unwatched for the rest of the call.
        //
        // The throw also has to survive *catchers*. A script like
        //     while true do pcall(function() while true do end end) end
        // spins ~1000x more inside the pcall than outside it, so a hook that
        // only fires once per 1000 instructions always raises inside the
        // caught body: every throw is swallowed and nothing progresses - a
        // livelock where the engine still hangs (the original bug report).
        // Once over budget, drop the interval to one instruction: the throw
        // then lands on every instruction boundary, so the very first
        // instruction executed outside any catcher unwinds to the driver,
        // which reports the script and stops it. Escape takes at most a few
        // tens of instructions instead of a full budget's worth. The
        // granularity is restored for the next call by ArmWatchdog.
        lua_sethook(L, &ScriptEngine::WatchdogHook, LUA_MASKCOUNT, 1);
        // Format with C, not Lua: lua_pushfstring (what luaL_error uses) has
        // no float/precision specifiers, and an "invalid option" error there
        // replaced the watchdog message with garbage (external review round
        // 4 test wave).
        char message[128];
        std::snprintf(message, sizeof(message),
                      outOfTime
                          ? "watchdog: script exceeded its %.3f s wall-clock budget in one call"
                          : "watchdog: script exceeded its budget of %.0f Lua instructions in one call",
                      outOfTime ? engine->m_WatchdogSeconds
                                : static_cast<double>(engine->m_WatchdogBudget));
        luaL_error(L, "%s", message);
    }
}

ScriptEngine* ScriptEngine::FromState(lua_State* L) {
    if (L == nullptr) {
        return nullptr;
    }

    // The API and the watchdog hook are C functions: a script call hands them
    // nothing but a lua_State*, and that state may be a coroutine thread. New
    // threads inherit the main state's extra space (lstate.c copies it), so the
    // pointer written in the constructor is reachable from any thread; the
    // registry lookup is the fallback for a thread that predates the write.
    ScriptEngine* engine = *static_cast<ScriptEngine**>(lua_getextraspace(L));
    if (engine != nullptr) {
        return engine;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);
    lua_State* main = lua_isthread(L, -1) != 0 ? lua_tothread(L, -1) : nullptr;
    lua_pop(L, 1);
    if (main != nullptr && main != L) {
        engine = *static_cast<ScriptEngine**>(lua_getextraspace(main));
    }
    return engine;
}

void ScriptEngine::BuildSandbox() {
    lua_State* L = GetState();

    m_Sandbox = sol::environment(*m_State, sol::create);
    m_Sandbox.push();
    m_SandboxReference = luaL_ref(L, LUA_REGISTRYINDEX);

    // A plain table with nothing inherited: `setmetatable` is exposed so scripts
    // can build their own tables, but _G is not reachable from the sandbox and
    // the sandbox has no __index, so the list below *is* the language a script
    // gets (spec 09 sandbox).
    lua_rawgeti(L, LUA_REGISTRYINDEX, m_SandboxReference);
    for (const char* name : s_SandboxGlobals) {
        lua_getglobal(L, name);
        lua_setfield(L, -2, name);
    }
    lua_pushcfunction(L, &SandboxPrint);
    lua_setfield(L, -2, "print");
    lua_createtable(L, 0, 0);
    lua_setfield(L, -2, "banal");
    lua_pop(L, 1);
}

void ScriptEngine::RegisterApi() {
    lua_State* L = GetState();
    const std::vector<ScriptApiGroup>& groups = GetScriptApiGroups();

    lua_rawgeti(L, LUA_REGISTRYINDEX, m_SandboxReference);
    const int apiTable = lua_gettop(L);
    lua_getfield(L, apiTable, "banal");
    const int banalTable = lua_gettop(L);

    for (const ScriptApiGroup& group : groups) {
        int target = banalTable;
        if (group.group != nullptr && group.group[0] != '\0') {
            lua_getfield(L, banalTable, group.group);
            if (!lua_istable(L, -1)) {
                lua_pop(L, 1);
                lua_createtable(L, 0, 0);
                lua_pushvalue(L, -1);
                lua_setfield(L, banalTable, group.group);
            }
            target = lua_gettop(L);
        }
        for (const ScriptApiEntry& entry : group.entries) {
            lua_pushcfunction(L, entry.function);
            lua_setfield(L, target, entry.field);
            m_ApiNames.push_back(group.group != nullptr && group.group[0] != '\0'
                                     ? std::string("banal.") + group.group + "." + entry.field
                                     : std::string("banal.") + entry.field);
        }
        if (target != banalTable) {
            lua_pop(L, 1);
        }
    }

    // Defined by the runtime chunk, not registered here, but it is part of the
    // API surface the coverage gate measures, so it belongs to the registered
    // set (its wrapper is installed by InstallCoverageHooks like any other).
    m_ApiNames.emplace_back("banal.wait");

    lua_settop(L, apiTable - 1);
}

void ScriptEngine::InstallCoverageHooks() {
    lua_State* L = GetState();

    lua_rawgeti(L, LUA_REGISTRYINDEX, m_SandboxReference);
    const int sandboxTop = lua_gettop(L);
    lua_pushcfunction(L, &CoverageCounter);
    lua_setfield(L, sandboxTop, "__banal_cover");
    lua_pop(L, 1);

    sol::protected_function_result result = m_State->safe_script(
        "return __banal_instrument_api()", m_Sandbox, sol::script_pass_on_error,
        "banal/instrument.lua");
    if (!result.valid()) {
        bs_error("banal: script API instrumentation failed: " +
                 LuaValueText(L, lua_gettop(L)));
    } else if (result.return_count() >= 1) {
        const i64 wrapped = result.get<i64>(0);
        bs_trace("banal: coverage instrumentation wrapped " + std::to_string(wrapped) +
                 " of " + std::to_string(static_cast<i64>(m_ApiNames.size())) +
                 " script API functions");
    }

    // Engine internals: drop the names once the wrappers own the counter.
    lua_rawgeti(L, LUA_REGISTRYINDEX, m_SandboxReference);
    const int restore = lua_gettop(L);
    lua_pushnil(L);
    lua_setfield(L, restore, "__banal_cover");
    lua_pushnil(L);
    lua_setfield(L, restore, "__banal_instrument_api");
    lua_settop(L, restore - 1);
}

bool ScriptEngine::LoadScriptFile(const std::string& path, sol::table& outClass,
                                  std::string& outError) {
    const int status = luaL_loadfilex(GetState(), path.c_str(), nullptr);
    return RunClassChunk(path, status, outClass, outError);
}

bool ScriptEngine::LoadScriptSource(const std::string& source, const std::string& chunkName,
                                    sol::table& outClass, std::string& outError) {
    const int status = luaL_loadbuffer(GetState(), source.data(), source.size(),
                                       chunkName.c_str());
    return RunClassChunk(chunkName, status, outClass, outError);
}

bool ScriptEngine::RunClassChunk(const std::string& chunkName, int loadStatus,
                                 sol::table& outClass, std::string& outError) {
    lua_State* L = GetState();
    const int top = lua_gettop(L) - 1; // the chunk sits on top

    if (loadStatus != LUA_OK) {
        outError = LuaValueText(L, -1);
        lua_settop(L, top);
        return false;
    }
    // _ENV of a main chunk is its first upvalue (lparser.c). Replacing it with
    // the sandbox is the entire sandbox mechanism.
    lua_rawgeti(L, LUA_REGISTRYINDEX, m_SandboxReference);
    lua_setupvalue(L, -2, 1);

    ArmWatchdog(L);
    const int status = lua_pcall(L, 0, 1, 0);
    DisarmWatchdog();
    if (status != LUA_OK) {
        outError = LuaValueText(L, -1);
        lua_settop(L, top);
        return false;
    }
    if (!lua_istable(L, -1)) {
        outError = "a banal script must return its class table, got " +
                   std::string(lua_typename(L, lua_type(L, -1))) + " (" + chunkName + ")";
        lua_settop(L, top);
        return false;
    }
    // sol takes a registry reference to the returned table, so the class table
    // outlives this stack and is released when the cache entry dies.
    outClass = sol::table(L, -1);
    lua_settop(L, top);
    return true;
}

bool ScriptEngine::RunSource(const std::string& source, const std::string& chunkName,
                             std::string& outError) {
    lua_State* L = GetState();
    const int top = lua_gettop(L);

    if (luaL_loadbuffer(L, source.data(), source.size(), chunkName.c_str()) != LUA_OK) {
        outError = LuaValueText(L, -1);
        return false;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, m_SandboxReference);
    lua_setupvalue(L, -2, 1);

    ArmWatchdog(L);
    const int status = lua_pcall(L, 0, 0, 0);
    DisarmWatchdog();
    if (status != LUA_OK) {
        outError = LuaValueText(L, -1);
        lua_settop(L, top);
        return false;
    }
    lua_settop(L, top);
    return true;
}

ScriptCallStatus ScriptEngine::CallScript(const sol::object& function, const sol::table& self,
                                         bool passDeltaTime, std::string& outError) {
    lua_State* L = GetState();
    const int top = lua_gettop(L);

    if (!function.valid() || function.get_type() == sol::type::nil) {
        return ScriptCallStatus::Ok; // the script simply does not implement this hook
    }
    if (function.get_type() != sol::type::function) {
        outError = "script hook is a " +
                   std::string(sol::type_name(L, function.get_type())) + ", not a function";
        return ScriptCallStatus::Error;
    }

    sol::stack::push(L, function);
    sol::stack::push(L, self);
    if (passDeltaTime) {
        lua_pushnumber(L, static_cast<lua_Number>(m_DeltaTime));
    }

    ArmWatchdog(L);
    const int status = lua_pcall(L, passDeltaTime ? 2 : 1, 0, 0);
    DisarmWatchdog();
    if (status != LUA_OK) {
        outError = LuaValueText(L, -1);
        lua_settop(L, top);
        return ScriptCallStatus::Error;
    }
    lua_settop(L, top);
    return ScriptCallStatus::Ok;
}

bool ScriptEngine::StartCoroutine(ScriptCoroutine& coroutine, int selfReference,
                                  std::string& outError) {
    lua_State* L = GetState();
    DestroyCoroutine(coroutine);

    if (m_DriverReference == kNoReference || selfReference == kNoReference) {
        outError = "the script runtime or the instance table is unavailable";
        return false;
    }

    coroutine.thread = sol::thread::create(L);
    lua_State* thread = coroutine.thread.state().lua_state();
    // The registry — not a stack — is what crosses between the main state and
    // the thread, so neither side has to hold a stack slot for the other.
    lua_rawgeti(thread, LUA_REGISTRYINDEX, m_DriverReference);
    lua_rawgeti(thread, LUA_REGISTRYINDEX, selfReference);

    ArmWatchdog(thread);
    int results = 0;
    const int status = lua_resume(thread, L, 1, &results);
    DisarmWatchdog();

    if (status == LUA_YIELD) {
        // The driver parked at the frame boundary: the coroutine is live.
        coroutine.started = true;
        return true;
    }
    coroutine.dead = true;
    outError = status == LUA_OK ? "the script coroutine ended before the first frame"
                                : LuaValueText(thread, -1);
    return false;
}

ScriptCallStatus ScriptEngine::ResumeCoroutine(ScriptCoroutine& coroutine,
                                              std::string& outError) {
    if (coroutine.dead || !coroutine.started) {
        outError = "the script coroutine is not running";
        return ScriptCallStatus::Error;
    }
    lua_State* L = GetState();
    lua_State* thread = coroutine.thread.state().lua_state();
    const int top = lua_gettop(L);

    ArmWatchdog(thread);
    lua_pushnumber(thread, static_cast<lua_Number>(m_DeltaTime));
    int results = 0;
    const int status = lua_resume(thread, L, 1, &results);
    DisarmWatchdog();

    if (status == LUA_YIELD) {
        // Move the yielded values off the coroutine, exactly like lcorolib's
        // auxresume: leaving them on its stack would shift the next resume.
        lua_xmove(thread, L, results);
        ScriptCallStatus result = ScriptCallStatus::Yielded;
        if (results > 0 && lua_istable(L, -1)) {
            lua_getfield(L, -1, kErrorMarker);
            if (!lua_isnil(L, -1)) {
                outError = LuaValueText(L, -1);
                result = ScriptCallStatus::Error;
            }
            lua_pop(L, 1);
        }
        lua_settop(L, top);
        return result;
    }
    if (status == LUA_OK) {
        coroutine.dead = true;
        outError = "the script coroutine returned; its update loop must not end";
        return ScriptCallStatus::Error;
    }
    // The error escaped the driver's pcall (only possible outside a script
    // function body, e.g. the watchdog firing between frames), so the thread is
    // dead and the caller has to rebuild the coroutine.
    coroutine.dead = true;
    outError = LuaValueText(thread, -1);
    return ScriptCallStatus::Error;
}

void ScriptEngine::DestroyCoroutine(ScriptCoroutine& coroutine) {
    // Dropping the reference releases the Lua thread to the shared state's GC.
    // Lua 5.4.6 has no lua_closethread, so a dead coroutine is discarded rather
    // than revived; rebuilding a thread is cheap and always correct.
    coroutine.thread = sol::thread();
    coroutine.started = false;
    coroutine.dead = false;
}

int ScriptEngine::ReferenceTop() {
    return luaL_ref(GetState(), LUA_REGISTRYINDEX);
}

void ScriptEngine::PushReference(int reference) {
    if (reference != kNoReference) {
        lua_rawgeti(GetState(), LUA_REGISTRYINDEX, reference);
    } else {
        lua_pushnil(GetState());
    }
}

void ScriptEngine::ReleaseReference(int reference) {
    if (reference != kNoReference) {
        luaL_unref(GetState(), LUA_REGISTRYINDEX, reference);
    }
}

void ScriptEngine::RecordApiCall(const std::string& name) {
    ++m_ApiCalls[name];
}

void ScriptEngine::ResetCoverage() {
    m_ApiCalls.clear();
}

ScriptApiCoverage ScriptEngine::GetCoverage() const {
    ScriptApiCoverage coverage;
    coverage.registered = static_cast<i64>(m_ApiNames.size());

    for (const std::string& name : m_ApiNames) {
        const auto found = m_ApiCalls.find(name);
        if (found != m_ApiCalls.end() && found->second > 0) {
            ++coverage.called;
        } else {
            coverage.uncovered.push_back(name);
        }
    }

    const std::unordered_set<std::string> registered(m_ApiNames.begin(), m_ApiNames.end());
    for (const auto& [name, calls] : m_ApiCalls) {
        if (calls > 0 && registered.find(name) == registered.end()) {
            coverage.untracked.push_back(name);
        }
    }
    // The map iterates in bucket order; sort so the report is reproducible.
    std::sort(coverage.untracked.begin(), coverage.untracked.end());

    coverage.ratio = coverage.registered > 0
                         ? static_cast<f64>(coverage.called) / static_cast<f64>(coverage.registered)
                         : 0.0;
    return coverage;
}

bool ScriptEngine::RequestReload(ecs::Entity entity, std::string& outError) {
    if (!m_ReloadHandler) {
        outError = "no script system is attached to the engine";
        return false;
    }
    if (m_Scene == nullptr || !m_Scene->IsAlive(entity)) {
        outError = "the entity is not alive";
        return false;
    }
    return m_ReloadHandler(entity, outError);
}

void ScriptEngine::PushJson(lua_State* L, const Json& value) {
    PushJson(L, value, 0);
}

void ScriptEngine::PushJson(lua_State* L, const Json& value, int depth) {
    if (depth > kMaxConvertDepth) {
        lua_pushnil(L);
        return;
    }
    switch (value.type()) {
    case Json::Type::Null:
        lua_pushnil(L);
        break;
    case Json::Type::Bool:
        lua_pushboolean(L, value.asBool() ? 1 : 0);
        break;
    case Json::Type::Int:
        lua_pushinteger(L, static_cast<lua_Integer>(value.asInt()));
        break;
    case Json::Type::Float:
        lua_pushnumber(L, static_cast<lua_Number>(value.asFloat()));
        break;
    case Json::Type::String: {
        const std::string& text = value.asString();
        lua_pushlstring(L, text.data(), text.size());
        break;
    }
    case Json::Type::Array: {
        const std::vector<Json>& array = value.asArray();
        lua_createtable(L, static_cast<int>(array.size()), 0);
        int index = 1;
        for (const Json& element : array) {
            PushJson(L, element, depth + 1);
            lua_rawseti(L, -2, index++);
        }
        break;
    }
    case Json::Type::Object: {
        const std::map<std::string, Json>& object = value.asObject();
        lua_createtable(L, 0, static_cast<int>(object.size()));
        for (const auto& [key, element] : object) {
            lua_pushlstring(L, key.data(), key.size());
            PushJson(L, element, depth + 1);
            lua_rawset(L, -3);
        }
        break;
    }
    }
}

Json ScriptEngine::JsonFromLua(lua_State* L, int index) {
    return JsonFromLuaDepth(L, lua_absindex(L, index), 0);
}

Json ScriptEngine::JsonFromLuaDepth(lua_State* L, int index, int depth) {
    if (depth > kMaxConvertDepth) {
        return Json();
    }
    switch (lua_type(L, index)) {
    case LUA_TNIL:
    case LUA_TNONE:
        return Json();
    case LUA_TBOOLEAN:
        return Json(lua_toboolean(L, index) != 0);
    case LUA_TSTRING: {
        std::size_t length = 0;
        const char* text = lua_tolstring(L, index, &length);
        return Json(std::string(text != nullptr ? text : "", length));
    }
    case LUA_TNUMBER:
        // Keep integers integral: the scene file and the inspector both read a
        // whole number back as an int, which keeps round-trips byte-identical.
        if (lua_isinteger(L, index)) {
            return Json(static_cast<i64>(lua_tointeger(L, index)));
        }
        return Json(static_cast<f64>(lua_tonumber(L, index)));
    case LUA_TTABLE: {
        // A Lua table becomes a JSON array only when its keys are exactly the
        // integers 1..n; anything else is an object with stringified keys.
        const i64 length = static_cast<i64>(lua_rawlen(L, index));
        i64 keyCount = 0;
        bool sequential = true;
        lua_pushnil(L);
        while (lua_next(L, index) != 0) {
            ++keyCount;
            const bool integralKey = lua_isinteger(L, -2) != 0;
            const lua_Integer key = integralKey ? lua_tointeger(L, -2) : 0;
            if (!integralKey || key < 1 || key > length) {
                sequential = false;
            }
            lua_pop(L, 1);
        }
        if (sequential && length > 0 && keyCount == length) {
            // Braces, not parens: `Json array(std::vector<Json>())` would parse
            // as a function declaration and the error message is legendary.
            Json array{std::vector<Json>{}};
            for (i64 position = 1; position <= length; ++position) {
                lua_rawgeti(L, index, static_cast<lua_Integer>(position));
                array.push_back(JsonFromLuaDepth(L, lua_gettop(L), depth + 1));
                lua_pop(L, 1);
            }
            return array;
        }
        Json object{std::map<std::string, Json>{}};
        lua_pushnil(L);
        while (lua_next(L, index) != 0) {
            const std::string key = LuaValueText(L, lua_absindex(L, -2));
            object.set(key, JsonFromLuaDepth(L, lua_gettop(L), depth + 1));
            lua_pop(L, 1);
        }
        return object;
    }
    default:
        // Functions, userdata and threads have no scene-file representation.
        return Json();
    }
}

} // namespace banal::scripting
