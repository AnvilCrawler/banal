#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

#include <banal/core/Base.hpp>

namespace banal::rpc {

// Current JSON-RPC API version reported by server.info.
static constexpr i64 kApiVersion = 1;

// System commands: server identity and the command catalogue. These are the
// first things a client (CLI, MCP, editor) calls to discover the surface.
void RegisterSystemCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "server.info", Category::Project,
        "Server identity: engine version, command count and categories.",
        [&registry](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            Json data;
            data.set("engine", Json(std::string("banal")));
            data.set("apiVersion", Json(static_cast<i64>(kApiVersion)));
            data.set("project", Json(ctx.ProjectName()));
            data.set("scene", Json(ctx.SceneName()));
            data.set("commandCount", Json(static_cast<i64>(registry.Size())));
            Json categories = Json(std::vector<Json>{});
            for (const std::string& c : registry.Categories()) {
                categories.push_back(Json(c));
            }
            data.set("categories", std::move(categories));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "commands.list", Category::Project,
        "List every registered command with its category and description.",
        [&registry](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            (void)ctx;
            Json list = Json(std::vector<Json>{});
            for (const Command& c : registry.All()) {
                list.push_back(c.Meta());
            }
            Json data;
            data.set("count", Json(static_cast<i64>(list.asArray().size())));
            data.set("commands", std::move(list));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "commands.get", Category::Project,
        "Get the metadata (category, description) for one command by name.",
        [&registry](BanalContext& ctx, const Json& params) -> CommandResult {
            (void)ctx;
            const std::string name = cmd::RequireString(params, "name");
            const Command* c = registry.Get(name);
            if (c == nullptr) {
                return CommandResult::Fail("unknown command: " + name);
            }
            return CommandResult::Ok(c->Meta());
        }));

    registry.Register(Command(
        "commands.count", Category::Project,
        "Count registered commands, total and per category.",
        [&registry](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            (void)ctx;
            Json byCategory = Json(std::map<std::string, Json>{});
            for (Category category : {Category::Project, Category::Scene, Category::Entity,
                                      Category::Component, Category::Asset, Category::Prefab,
                                      Category::Script, Category::Play, Category::Input,
                                      Category::Screenshot, Category::Log, Category::Test,
                                      Category::Export, Category::Physics, Category::Audio}) {
                byCategory.set(std::string(CategoryName(category)),
                               Json(static_cast<i64>(registry.ByCategory(category).size())));
            }
            Json data;
            data.set("total", Json(static_cast<i64>(registry.Size())));
            data.set("byCategory", std::move(byCategory));
            return CommandResult::Ok(std::move(data));
        }));
}

} // namespace banal::rpc
