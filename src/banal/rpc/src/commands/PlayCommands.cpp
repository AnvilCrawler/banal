#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

namespace banal::rpc {

// Play commands: drive the ECS update loop headlessly (spec 10 / spec 11).
void RegisterPlayCommands(CommandRegistry& registry) {
    auto status = [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
        const BanalContext::PlayState& p = ctx.Play();
        Json data;
        data.set("running", Json(p.running));
        data.set("paused", Json(p.paused));
        data.set("frame", Json(static_cast<i64>(p.frame)));
        data.set("speed", Json(p.speed));
        data.set("fixedTimestep", Json(p.fixedTimestep));
        data.set("sceneEntities", Json(static_cast<i64>(ctx.Scene().GetEntityCount())));
        return CommandResult::Ok(std::move(data));
    };

    auto start = [&status](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
        ctx.PlayStart();
        return status(ctx, {});
    };
    auto stop = [&status](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
        ctx.PlayStop();
        return status(ctx, {});
    };
    auto step = [&status](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
        ctx.PlayStep();
        return status(ctx, {});
    };
    auto pause = [&status](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
        ctx.PlayPause();
        return status(ctx, {});
    };
    auto resume = [&status](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
        ctx.PlayResume();
        return status(ctx, {});
    };
    auto setSpeed = [&status](BanalContext& ctx, const Json& params) -> CommandResult {
        const f32 speed = cmd::Require(params, "speed").asFloat();
        ctx.PlaySetSpeed(speed);
        return status(ctx, {});
    };

    registry.Register(Command("play.status", Category::Play, "Get the current play state.", status));
    registry.Register(Command("play.start", Category::Play, "Start play mode (begin stepping frames).", start));
    registry.Register(Command("play.stop", Category::Play, "Stop play mode.", stop));
    registry.Register(Command("play.step", Category::Play, "Advance one frame (no-op when stopped/paused).", step));
    registry.Register(Command("play.pause", Category::Play, "Pause play mode.", pause));
    registry.Register(Command("play.resume", Category::Play, "Resume play mode.", resume));
    registry.Register(Command("play.set_speed", Category::Play, "Set the play speed multiplier.", setSpeed));
}

} // namespace banal::rpc
