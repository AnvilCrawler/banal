#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

namespace banal::rpc {

// Log commands: read and clear the captured log ring (spec 11).
void RegisterLogCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "logs.get", Category::Log,
        "Get captured log entries (optional 'level' filter and 'limit').",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            LogLevel from = LogLevel::Trace;
            if (params.contains("level") && params["level"].isString()) {
                const std::string level = params["level"].asString();
                if (level == "error") {
                    from = LogLevel::Error;
                } else if (level == "warn") {
                    from = LogLevel::Warn;
                } else if (level == "info") {
                    from = LogLevel::Info;
                } else if (level == "debug") {
                    from = LogLevel::Debug;
                } else if (level == "trace") {
                    from = LogLevel::Trace;
                } else {
                    return CommandResult::Fail("unknown level: " + level);
                }
            }
            size_t limit = 256;
            if (params.contains("limit") && params["limit"].isInt()) {
                limit = static_cast<size_t>(params["limit"].asInt());
            }
            Json list = Json(std::vector<Json>{});
            for (const BanalContext::LogEntry& entry : ctx.Logs(from, limit)) {
                Json e;
                e.set("seq", Json(static_cast<i64>(entry.seq)));
                e.set("level", Json(std::string(LogLevelToString(entry.level))));
                e.set("message", Json(entry.message));
                list.push_back(std::move(e));
            }
            Json data;
            data.set("count", Json(static_cast<i64>(list.asArray().size())));
            data.set("logs", std::move(list));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "logs.clear", Category::Log, "Clear the captured log ring.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            ctx.ClearLogs();
            return CommandResult::Ok(Json(std::map<std::string, Json>{{"cleared", Json(true)}}));
        }));
}

} // namespace banal::rpc
