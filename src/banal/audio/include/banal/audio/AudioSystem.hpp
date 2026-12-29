#pragma once
// banal/audio/AudioSystem.hpp — ECS sync for the audio engine (spec 08).
//
// Runs at SystemPriority::Audio and keeps the miniaudio graph in step with the
// reflected components:
//   * AudioGroup  — one mixer group per component (name, volume, mute, parent);
//   * AudioListener — the first enabled listener drives the engine listener
//                    (world position + volume);
//   * AudioSource — one sound per emitter: loaded by `soundUuid` (the asset
//                    path; the asset module is not linked here), attached to
//                    its group, positioned at the world transform, with
//                    volume/pitch/loop/distances/doppler applied and
//                    playOnAwake starting it once.
// Sources are torn down when their component or entity goes away.
#include <banal/audio/AudioEngine.hpp>
#include <banal/ecs/Scene.hpp>
#include <banal/ecs/System.hpp>

#include <unordered_map>
#include <unordered_set>

namespace banal::audio {

class AudioSystem : public ecs::System {
public:
    explicit AudioSystem(AudioEngine& engine);

    const char* GetName() const override { return "Audio"; }
    i32 GetPriority() const override { return ecs::SystemPriority::Audio; }

    void Update(ecs::Scene& scene, f32 deltaTime) override;

    // --- inspection (tests, editor panel) ------------------------------------
    // The sound currently bound to `entity`, or kInvalidSound.
    SoundHandle GetSourceSound(ecs::Entity entity) const;
    bool IsSourcePlaying(ecs::Entity entity) const;
    std::size_t GetSourceCount() const { return m_sources.size(); }

private:
    struct SourceState {
        SoundHandle sound = kInvalidSound;
        std::string uuid;
        bool started = false;
    };

    AudioEngine& m_engine;
    std::unordered_map<u32, SourceState> m_sources; // key: entity id
};

} // namespace banal::audio