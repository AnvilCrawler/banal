#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

namespace banal::rpc {

// Test commands: list and run the registered headless tests (spec 11).
void RegisterTestCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "tests.list", Category::Test,
        "List the registered test names.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            Json list = Json(std::vector<Json>{});
            for (const std::string& name : ctx.TestNames()) {
                list.push_back(Json(name));
            }
            Json data;
            data.set("count", Json(static_cast<i64>(list.asArray().size())));
            data.set("tests", std::move(list));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "tests.run", Category::Test,
        "Run one test by name and return its outcome.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            const std::string name = cmd::RequireString(params, "name");
            BanalContext::TestOutcome outcome = ctx.RunTest(name);
            Json data;
            data.set("name", Json(name));
            data.set("passed", Json(outcome.passed));
            data.set("message", Json(outcome.message));
            data.set("durationMs", Json(static_cast<i64>(outcome.durationMicros / 1000)));
            return CommandResult::Ok(std::move(data));
        }));
}

} // namespace banal::rpc
