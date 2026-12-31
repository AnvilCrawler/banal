#pragma once
// banal/rpc/Base.hpp — shared types for the agent-control layer (spec 11 / M9).
//
// The RPC layer is a headless-capable control plane over the engine. It has no
// dependency on the renderer, ImGui or any graphics stack: it talks to the ECS
// scene, the project/asset store, scripting, play state, logs, tests and export
// through the BanalContext. Everything here is dependency-free core so the
// library links and tests in a headless container.
#include <banal/core/Base.hpp>
#include <banal/core/Json.hpp>
#include <banal/core/Logging.hpp>

#include <functional>
#include <string>
#include <vector>

namespace banal::rpc {

// Command categories, matching spec 11's command surface. Each command belongs
// to exactly one category; the CLI/MCP can filter and list by category.
enum class Category {
    Project = 0,
    Scene,
    Entity,
    Component,
    Asset,
    Prefab,
    Script,
    Play,
    Input,
    Screenshot,
    Log,
    Test,
    Export,
    Physics,
    Audio,
    Count,
};

const char* CategoryName(Category category);
Category CategoryFromName(const std::string& name);

// The result envelope every command returns. `ok` is false for command-level
// failures (bad params, unknown entity, ...); the engine still returns HTTP 200
// with a JSON-RPC result carrying ok=false, reserving JSON-RPC errors for
// protocol-level problems (unknown method, parse error, missing token).
struct CommandResult {
    bool ok = true;
    std::string message;
    banal::Json data;

    static CommandResult Ok(banal::Json payload = banal::Json()) {
        return CommandResult{true, "", std::move(payload)};
    }
    static CommandResult Fail(std::string reason, banal::Json payload = banal::Json()) {
        return CommandResult{false, std::move(reason), std::move(payload)};
    }
};

} // namespace banal::rpc
