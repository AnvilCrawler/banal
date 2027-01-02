#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

#include <banal/audio/AudioSystem.hpp>

#include <map>
#include <string>
#include <vector>

namespace banal::rpc {

// Audio commands (spec 08): the miniaudio engine runs on the null backend
// under test/headless, so playback state is fully deterministic and no device
// is ever opened. Sources are the scene's AudioSource components; groups are
// the engine's mixer bus.
namespace {

audio::AudioSystem& RequireAudioSystem(BanalContext& ctx) {
    audio::AudioSystem* system = ctx.Scene().GetSystem<audio::AudioSystem>();
    if (system == nullptr) {
        throw std::runtime_error("audio system is not attached to the scene");
    }
    return *system;
}

Json Vec3ToJson(const Vec3& v) {
    Json arr = Json(std::vector<Json>{});
    arr.push_back(Json(static_cast<f64>(v.x)));
    arr.push_back(Json(static_cast<f64>(v.y)));
    arr.push_back(Json(static_cast<f64>(v.z)));
    return arr;
}

Vec3 ReadVec3(const Json& params, const std::string& key) {
    const Json& v = cmd::Require(params, key);
    if (!v.isArray() || v.asArray().size() != 3) {
        throw std::runtime_error("parameter '" + key + "' must be an array of 3 numbers");
    }
    return Vec3{static_cast<f32>(v[0].asFloat()), static_cast<f32>(v[1].asFloat()),
                static_cast<f32>(v[2].asFloat())};
}

} // namespace

void RegisterAudioCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "audio.settings_get", Category::Audio,
        "Audio settings: master volume, listener volume and position.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                audio::AudioEngine& engine = ctx.Audio();
                Json data;
                data.set("masterVolume", Json(static_cast<f64>(engine.GetMasterVolume())));
                data.set("listenerVolume", Json(static_cast<f64>(engine.GetListenerVolume())));
                data.set("listenerPosition", Vec3ToJson(engine.GetListenerPosition()));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "audio.settings_set", Category::Audio,
        "Set master volume, listener volume and/or listener position.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                audio::AudioEngine& engine = ctx.Audio();
                if (params.contains("masterVolume") && params["masterVolume"].isNumber()) {
                    engine.SetMasterVolume(static_cast<f32>(params["masterVolume"].asFloat()));
                }
                if (params.contains("listenerVolume") && params["listenerVolume"].isNumber()) {
                    engine.SetListenerVolume(static_cast<f32>(params["listenerVolume"].asFloat()));
                }
                if (params.contains("listenerPosition")) {
                    engine.SetListenerPosition(ReadVec3(params, "listenerPosition"));
                }
                Json data;
                data.set("masterVolume", Json(static_cast<f64>(engine.GetMasterVolume())));
                data.set("listenerVolume", Json(static_cast<f64>(engine.GetListenerVolume())));
                data.set("listenerPosition", Vec3ToJson(engine.GetListenerPosition()));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "audio.list_sources", Category::Audio,
        "List the scene's audio sources with their bound sound and play state.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                audio::AudioSystem& audio = RequireAudioSystem(ctx);
                Json list = Json(std::vector<Json>{});
                ctx.Scene().ForEach<ecs::AudioSource>(
                    [&](ecs::Entity entity, ecs::AudioSource& source) {
                        Json item;
                        item.set("id", Json(cmd::RpcEntityId(entity)));
                        item.set("name", Json(cmd::EntityName(ctx.Scene(), entity)));
                        item.set("sound", Json(source.soundUuid));
                        item.set("volume", Json(static_cast<f64>(source.volume)));
                        item.set("group", Json(source.groupName));
                        item.set("playing", Json(audio.IsSourcePlaying(entity)));
                        list.push_back(std::move(item));
                    });
                Json data;
                data.set("sources", std::move(list));
                data.set("count", Json(static_cast<i64>(data["sources"].asArray().size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "audio.list_groups", Category::Audio,
        "List the engine's mixer groups with volume and mute state.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                audio::AudioEngine& engine = ctx.Audio();
                Json list = Json(std::vector<Json>{});
                for (const std::string& name : engine.ListGroups()) {
                    Json item;
                    item.set("name", Json(name));
                    item.set("volume", Json(static_cast<f64>(engine.GetGroupVolume(name))));
                    item.set("muted", Json(engine.IsGroupMuted(name)));
                    list.push_back(std::move(item));
                }
                Json data;
                data.set("groups", std::move(list));
                data.set("count", Json(static_cast<i64>(data["groups"].asArray().size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "audio.play_source", Category::Audio,
        "Play a sound: by path (loads and plays) or by entity's bound source.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                audio::AudioEngine& engine = ctx.Audio();
                if (params.contains("path") && params["path"].isString()) {
                    const std::string path = params["path"].asString();
                    const audio::SoundHandle sound = engine.LoadSound(path);
                    if (sound == audio::kInvalidSound) {
                        return CommandResult::Fail("could not load sound: " + path);
                    }
                    engine.Play(sound);
                    Json data;
                    data.set("handle", Json(static_cast<i64>(sound)));
                    data.set("playing", Json(engine.IsPlaying(sound)));
                    return CommandResult::Ok(std::move(data));
                }
                audio::AudioSystem& audio = RequireAudioSystem(ctx);
                ecs::Entity entity = cmd::GetEntity(ctx.Scene(), params);
                const audio::SoundHandle sound = audio.GetSourceSound(entity);
                if (sound == audio::kInvalidSound) {
                    return CommandResult::Fail("entity has no bound sound");
                }
                engine.Play(sound);
                Json data;
                data.set("id", Json(cmd::RpcEntityId(entity)));
                data.set("handle", Json(static_cast<i64>(sound)));
                data.set("playing", Json(engine.IsPlaying(sound)));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "audio.stop_source", Category::Audio,
        "Stop a sound: by handle or by entity's bound source.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                audio::AudioEngine& engine = ctx.Audio();
                audio::SoundHandle sound = audio::kInvalidSound;
                if (params.contains("handle") && params["handle"].isInt()) {
                    sound = static_cast<audio::SoundHandle>(params["handle"].asInt());
                } else {
                    audio::AudioSystem& audio = RequireAudioSystem(ctx);
                    ecs::Entity entity = cmd::GetEntity(ctx.Scene(), params);
                    sound = audio.GetSourceSound(entity);
                }
                if (sound == audio::kInvalidSound) {
                    return CommandResult::Fail("no such sound handle");
                }
                engine.Stop(sound);
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"handle", Json(static_cast<i64>(sound))},
                                                     {"playing", Json(engine.IsPlaying(sound))}}));
            });
        }));

    registry.Register(Command(
        "audio.group_set", Category::Audio,
        "Create or adjust a mixer group (volume, mute).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                audio::AudioEngine& engine = ctx.Audio();
                const std::string group = cmd::RequireString(params, "group");
                engine.EnsureGroup(group);
                if (params.contains("volume") && params["volume"].isNumber()) {
                    engine.SetGroupVolume(group, static_cast<f32>(params["volume"].asFloat()));
                }
                if (params.contains("mute") && params["mute"].isBool()) {
                    engine.SetGroupMute(group, params["mute"].asBool());
                }
                Json data;
                data.set("group", Json(group));
                data.set("volume", Json(static_cast<f64>(engine.GetGroupVolume(group))));
                data.set("muted", Json(engine.IsGroupMuted(group)));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "audio.listener_set", Category::Audio,
        "Set the listener position and/or volume.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                audio::AudioEngine& engine = ctx.Audio();
                if (params.contains("position")) {
                    engine.SetListenerPosition(ReadVec3(params, "position"));
                }
                if (params.contains("volume") && params["volume"].isNumber()) {
                    engine.SetListenerVolume(static_cast<f32>(params["volume"].asFloat()));
                }
                Json data;
                data.set("position", Vec3ToJson(engine.GetListenerPosition()));
                data.set("volume", Json(static_cast<f64>(engine.GetListenerVolume())));
                return CommandResult::Ok(std::move(data));
            });
        }));
}

} // namespace banal::rpc