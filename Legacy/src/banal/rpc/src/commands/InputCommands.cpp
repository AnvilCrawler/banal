#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace banal::rpc {

// Input commands (spec 11): injected keyboard/mouse/axis state plus action
// bindings. The injected state is what play mode and scripts read; bindings
// map an action name to at most one key and one axis.
namespace {

Json KeysToJson(const std::vector<std::string>& keys) {
    Json arr = Json(std::vector<Json>{});
    for (const std::string& key : keys) {
        arr.push_back(Json(key));
    }
    return arr;
}

Json AxesToJson(const std::map<std::string, f32>& axes) {
    Json obj = Json(std::map<std::string, Json>{});
    for (const auto& [name, value] : axes) {
        obj.set(name, Json(static_cast<f64>(value)));
    }
    return obj;
}

} // namespace

void RegisterInputCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "input.inject_key", Category::Input,
        "Inject a key press/release into the input state.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string key = cmd::RequireString(params, "key");
                const bool down = !params.contains("down") || params["down"].asBool();
                ctx.InjectKey(key, down);
                Json data;
                data.set("keysDown", KeysToJson(ctx.Input().keysDown));
                data.set("events", Json(static_cast<i64>(ctx.Input().events)));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "input.inject_mouse", Category::Input,
        "Inject mouse position and button state.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const f32 x = params.contains("x") ? static_cast<f32>(params["x"].asFloat()) : 0.0f;
                const f32 y = params.contains("y") ? static_cast<f32>(params["y"].asFloat()) : 0.0f;
                const u8 button = params.contains("button")
                                      ? static_cast<u8>(params["button"].asInt())
                                      : 0;
                const bool down = !params.contains("down") || params["down"].asBool();
                ctx.InjectMouse(x, y, button, down);
                Json data;
                data.set("mouseX", Json(static_cast<f64>(ctx.Input().mouseX)));
                data.set("mouseY", Json(static_cast<f64>(ctx.Input().mouseY)));
                data.set("mouseButtons", Json(static_cast<i64>(ctx.Input().mouseButtons)));
                data.set("events", Json(static_cast<i64>(ctx.Input().events)));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "input.inject_axis", Category::Input,
        "Inject an analog axis value.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string axis = cmd::RequireString(params, "axis");
                const f32 value = params.contains("value")
                                      ? static_cast<f32>(params["value"].asFloat())
                                      : 0.0f;
                ctx.InjectAxis(axis, value);
                Json data;
                data.set("axes", AxesToJson(ctx.Input().axes));
                data.set("events", Json(static_cast<i64>(ctx.Input().events)));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "input.get_state", Category::Input,
        "Read the full injected input state.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const BanalContext::InputState& state = ctx.Input();
                Json data;
                data.set("keysDown", KeysToJson(state.keysDown));
                data.set("mouseX", Json(static_cast<f64>(state.mouseX)));
                data.set("mouseY", Json(static_cast<f64>(state.mouseY)));
                data.set("mouseButtons", Json(static_cast<i64>(state.mouseButtons)));
                data.set("events", Json(static_cast<i64>(state.events)));
                data.set("axes", AxesToJson(state.axes));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "input.bind_action", Category::Input,
        "Bind an action to a key and/or axis.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string action = cmd::RequireString(params, "action");
                const std::string key = cmd::GetString(params, "key", "");
                const std::string axis = cmd::GetString(params, "axis", "");
                if (key.empty() && axis.empty()) {
                    return CommandResult::Fail("bind_action requires 'key' or 'axis'");
                }
                ctx.BindAction(action, key, axis);
                const BanalContext::ActionBinding& binding = ctx.Actions().at(action);
                Json data;
                data.set("action", Json(action));
                data.set("key", Json(binding.key));
                data.set("axis", Json(binding.axis));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "input.unbind_action", Category::Input,
        "Remove an action binding.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string action = cmd::RequireString(params, "action");
                const bool had = ctx.Actions().find(action) != ctx.Actions().end();
                ctx.UnbindAction(action);
                Json data;
                data.set("action", Json(action));
                data.set("unbound", Json(had));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "input.actions_list", Category::Input,
        "List every action binding.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                Json list = Json(std::vector<Json>{});
                for (const auto& [action, binding] : ctx.Actions()) {
                    Json item;
                    item.set("action", Json(action));
                    item.set("key", Json(binding.key));
                    item.set("axis", Json(binding.axis));
                    list.push_back(std::move(item));
                }
                Json data;
                data.set("actions", std::move(list));
                data.set("count", Json(static_cast<i64>(data["actions"].asArray().size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "input.action_get", Category::Input,
        "Get one action's binding and its current value (axis value or key state).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string action = cmd::RequireString(params, "action");
                const auto it = ctx.Actions().find(action);
                if (it == ctx.Actions().end()) {
                    return CommandResult::Fail("unknown action: " + action);
                }
                const BanalContext::ActionBinding& binding = it->second;
                Json data;
                data.set("action", Json(action));
                data.set("key", Json(binding.key));
                data.set("axis", Json(binding.axis));
                if (!binding.axis.empty()) {
                    const auto axisIt = ctx.Input().axes.find(binding.axis);
                    data.set("value", Json(axisIt == ctx.Input().axes.end()
                                                ? 0.0
                                                : static_cast<f64>(axisIt->second)));
                }
                if (!binding.key.empty()) {
                    data.set("down", Json(std::find(ctx.Input().keysDown.begin(),
                                                    ctx.Input().keysDown.end(),
                                                    binding.key) !=
                                          ctx.Input().keysDown.end()));
                }
                return CommandResult::Ok(std::move(data));
            });
        }));
}

} // namespace banal::rpc