#pragma once
// banal/scripting/Scripting.hpp — the module facade (spec 09).
//
// Include this to add scripting to a scene:
//
//     scene.AddSystem<banal::scripting::ScriptSystem>();
//     ...
//     auto& script = scene.AddComponent<banal::ecs::ScriptComponent>(entity);
//     script.scriptPath = "scripts/player.lua";
//
// and to reach the coverage gate:
//
//     const banal::scripting::ScriptApiCoverage coverage = system.GetEngine().GetCoverage();
//     BS_CHECK(banal::scripting::PassesCoverageGate(coverage));
#include <banal/core/Base.hpp>
#include <banal/scripting/ScriptEngine.hpp>
#include <banal/scripting/ScriptSystem.hpp>

#include <string>

namespace banal::scripting {

// Spec 09's "complete API with a coverage gate": the gate is a number, not a
// comment. It is the share of registered `banal.*` functions that the loaded
// scripts actually called, and the CI test asserts it against this floor.
//
// The floor is deliberately below 1.0: a few functions exist for the editor and
// for scripts that are not part of the test corpus (setGravity, setName,
// component.remove, ...), so demanding 100% would mean calling API surface that
// nothing needs. Raising it means writing scripts that use more of the engine,
// which is the point. Lowering it needs a reason in review.
constexpr f64 kCoverageGateMinimum = 0.80;

// True when `coverage` clears `minimum`. `minimum` is a parameter so a project
// (or a test that wants to be stricter) can raise it without touching this file.
inline bool PassesCoverageGate(const ScriptApiCoverage& coverage, f64 minimum = kCoverageGateMinimum) {
    return coverage.registered > 0 && coverage.ratio >= minimum;
}

} // namespace banal::scripting
