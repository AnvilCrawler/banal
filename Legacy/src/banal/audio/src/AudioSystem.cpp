// src/AudioSystem.cpp — ECS sync for the audio engine (spec 08).
//
// One pass per frame, in deterministic (ascending entity id) order:
//   1. AudioGroup components create/refresh mixer groups;
//   2. the first enabled AudioListener drives the engine listener;
//   3. AudioSource components load/position/parameterise their sounds and
//      start them once when playOnAwake is set;
//   4. sources whose component or entity disappeared are torn down.
#include <banal/audio/AudioSystem.hpp>
#include <banal/core/Logging.hpp>

#include <utility>

namespace banal::audio {

AudioSystem::AudioSystem(AudioEngine& engine) : m_engine(engine) {}

void AudioSystem::Update(ecs::Scene& scene, f32 deltaTime) {
    // 1. Mixer groups.
    scene.ForEach<ecs::AudioGroup>([&](ecs::Entity entity, ecs::AudioGroup& group) {
        (void)entity;
        m_engine.EnsureGroup(group.name, group.parentGroup);
        m_engine.SetGroupVolume(group.name, group.volume);
        m_engine.SetGroupMute(group.name, group.mute);
    });

    // 2. Listener: first enabled one wins (spec 08: highest priority wins;
    //    ForEach order is ascending entity id, so that is deterministic).
    bool listenerSet = false;
    scene.ForEach<ecs::AudioListener, ecs::Transform>(
        [&](ecs::Entity entity, ecs::AudioListener& listener, ecs::Transform& transform) {
            if (listenerSet || !listener.enabled) {
                return;
            }
            listenerSet = true;
            m_engine.SetListenerPosition(scene.GetWorldTransform(entity).position);
            m_engine.SetListenerVolume(listener.volume);
        });

    // 3. Sources.
    scene.ForEach<ecs::AudioSource, ecs::Transform>([&](ecs::Entity entity,
                                                         ecs::AudioSource& source,
                                                         ecs::Transform& transform) {
        (void)transform; // position comes from the world transform below
        const u32 id = entity.GetId();
        SourceState& state = m_sources[id];

        if (state.uuid != source.soundUuid) {
            if (state.sound != kInvalidSound) {
                m_engine.UnloadSound(state.sound);
            }
            state.uuid = source.soundUuid;
            state.started = false;
            state.sound = source.soundUuid.empty()
                               ? kInvalidSound
                               : m_engine.LoadSound(source.soundUuid, source.groupName);
        }
        if (state.sound == kInvalidSound) {
            return;
        }

        m_engine.SetSoundVolume(state.sound, source.volume);
        m_engine.SetSoundPitch(state.sound, source.pitch);
        m_engine.SetSoundLooping(state.sound, source.loop);
        m_engine.SetSoundPosition(state.sound, scene.GetWorldTransform(entity).position);
        m_engine.SetSoundDistances(state.sound, source.minDistance, source.maxDistance);
        m_engine.SetSoundDoppler(state.sound, source.dopplerFactor);

        if (source.playOnAwake && !state.started) {
            m_engine.Play(state.sound);
            state.started = true;
        }
    });

    // 4. Tear down sources whose component or entity is gone.
    for (auto it = m_sources.begin(); it != m_sources.end();) {
        const ecs::Entity entity(it->first);
        if (!scene.IsAlive(entity) || !scene.HasComponent<ecs::AudioSource>(entity)) {
            if (it->second.sound != kInvalidSound) {
                m_engine.Stop(it->second.sound);
                m_engine.UnloadSound(it->second.sound);
            }
            it = m_sources.erase(it);
        } else {
            ++it;
        }
    }

    m_engine.Update(deltaTime);
}

SoundHandle AudioSystem::GetSourceSound(ecs::Entity entity) const {
    auto it = m_sources.find(entity.GetId());
    return it == m_sources.end() ? kInvalidSound : it->second.sound;
}

bool AudioSystem::IsSourcePlaying(ecs::Entity entity) const {
    auto it = m_sources.find(entity.GetId());
    return it != m_sources.end() && m_engine.IsPlaying(it->second.sound);
}

} // namespace banal::audio