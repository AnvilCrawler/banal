#pragma once
// banal/scripting (private) — the table of engine functions scripts can call.
//
// The list lives here, in one place, because it is also the denominator of the
// coverage gate (spec 09): ScriptEngine::RegisterApi installs every entry below
// into `banal` in the sandbox and records its dotted name, so a function can
// never be registered without being measured. Entries are raw lua_CFunctions:
// they run inside the engine's protected call, so a script error raised here
// (bad argument, missing component) is reported like any other script error and
// never crosses into C++ as an exception.
#include <lua.hpp>

#include <vector>

namespace banal::scripting {

struct ScriptApiEntry {
    const char* field;      // key inside the group table
    lua_CFunction function; // the C function implementing it
};

struct ScriptApiGroup {
    const char* group;              // "" for the root of the `banal` table
    std::vector<ScriptApiEntry> entries;
};

// Defined by ScriptApi.cpp; registration order is stable, so the coverage
// report lists names in a fixed order too.
const std::vector<ScriptApiGroup>& GetScriptApiGroups();

} // namespace banal::scripting
