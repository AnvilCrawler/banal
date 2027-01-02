// tests/test_audio.cpp — audio milestone (spec 08, M6).
//
// Everything runs against the null backend (no device, graph pumped by
// AudioEngine::Update), so the suite is fully headless and deterministic.
// Sound data is served through the VFS hook from memory, which also exercises
// the ma_vfs adapter.
#include "test_harness.hpp"

#include <banal/audio/Audio.hpp>
#include <banal/ecs/Scene.hpp>

#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace banal;
using namespace banal::audio;

namespace {

// --- a tiny in-memory VFS -----------------------------------------------------

class MemoryVfs : public AudioVfs {
public:
    void AddFile(const std::string& path, const std::vector<u8>& data) {
        m_files[path] = data;
    }

    bool Open(const std::string& path, u64* pOutFile) override {
        auto it = m_files.find(path);
        if (it == m_files.end()) {
            return false;
        }
        const u64 handle = m_nextHandle++;
        m_open[handle] = OpenFile{it->second, 0};
        *pOutFile = handle;
        return true;
    }

    void Close(u64 file) override {
        m_open.erase(file);
    }

    bool Read(u64 file, void* pDst, size_t sizeInBytes, size_t* pBytesRead) override {
        auto it = m_open.find(file);
        if (it == m_open.end()) {
            return false;
        }
        OpenFile& f = it->second;
        const size_t remaining = f.data.size() - f.cursor;
        const size_t count = sizeInBytes < remaining ? sizeInBytes : remaining;
        if (count > 0) {
            std::memcpy(pDst, f.data.data() + f.cursor, count);
            f.cursor += count;
        }
        *pBytesRead = count;
        return true;
    }

    bool Seek(u64 file, i64 offset, AudioVfsSeekOrigin origin) override {
        auto it = m_open.find(file);
        if (it == m_open.end()) {
            return false;
        }
        OpenFile& f = it->second;
        i64 base = 0;
        if (origin == AudioVfsSeekOrigin::Start) {
            base = 0;
        } else if (origin == AudioVfsSeekOrigin::Current) {
            base = static_cast<i64>(f.cursor);
        } else {
            base = static_cast<i64>(f.data.size());
        }
        const i64 target = base + offset;
        if (target < 0) {
            return false;
        }
        f.cursor = static_cast<size_t>(target);
        return true;
    }

    bool Tell(u64 file, i64* pCursor) override {
        auto it = m_open.find(file);
        if (it == m_open.end()) {
            return false;
        }
        *pCursor = static_cast<i64>(it->second.cursor);
        return true;
    }

private:
    struct OpenFile {
        std::vector<u8> data;
        size_t cursor;
    };
    std::map<std::string, std::vector<u8>> m_files;
    std::map<u64, OpenFile> m_open;
    u64 m_nextHandle = 1;
};

// --- a tiny WAV generator ------------------------------------------------------

std::vector<u8> MakeWav(u32 sampleRate, u32 channels, u32 frames, f32 frequency) {
    const u32 bitsPerSample = 16;
    const u32 byteRate = sampleRate * channels * bitsPerSample / 8;
    const u32 dataSize = frames * channels * bitsPerSample / 8;

    std::vector<u8> wav;
    wav.reserve(44 + dataSize);
    auto push32 = [&wav](u32 v) {
        wav.push_back(static_cast<u8>(v & 0xFF));
        wav.push_back(static_cast<u8>((v >> 8) & 0xFF));
        wav.push_back(static_cast<u8>((v >> 16) & 0xFF));
        wav.push_back(static_cast<u8>((v >> 24) & 0xFF));
    };
    auto push16 = [&wav](u16 v) {
        wav.push_back(static_cast<u8>(v & 0xFF));
        wav.push_back(static_cast<u8>((v >> 8) & 0xFF));
    };

    wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
    push32(36 + dataSize);
    wav.insert(wav.end(), {'W', 'A', 'V', 'E'});
    wav.insert(wav.end(), {'f', 'm', 't', ' '});
    push32(16); // fmt chunk size
    push16(1);  // PCM
    push16(static_cast<u16>(channels));
    push32(sampleRate);
    push32(byteRate);
    push16(static_cast<u16>(channels * bitsPerSample / 8));
    push16(static_cast<u16>(bitsPerSample));
    wav.insert(wav.end(), {'d', 'a', 't', 'a'});
    push32(dataSize);
    for (u32 i = 0; i < frames; ++i) {
        const f32 s = std::sin(2.0f * 3.14159265f * frequency * static_cast<f32>(i) /
                               static_cast<f32>(sampleRate)) * 0.5f;
        const i16 v = static_cast<i16>(s * 32767.0f);
        for (u32 c = 0; c < channels; ++c) {
            push16(static_cast<u16>(v));
        }
    }
    return wav;
}

AudioEngineConfig NullConfig() {
    AudioEngineConfig config;
    config.nullBackend = true;
    config.sampleRate = 48000;
    config.channels = 2;
    return config;
}

} // namespace

BS_TEST_CASE(NullBackendLifecycle) {
    AudioEngine engine;
    BS_CHECK(!engine.IsInitialized());
    BS_CHECK(engine.Init(NullConfig()));
    BS_CHECK(engine.IsInitialized());
    engine.Shutdown();
    BS_CHECK(!engine.IsInitialized());
}

BS_TEST_CASE(VfsHookLoadsSound) {
    MemoryVfs vfs;
    vfs.AddFile("beep.wav", MakeWav(48000, 1, 4800, 440.0f));

    AudioEngine engine;
    engine.SetVfs(&vfs);
    BS_CHECK(engine.Init(NullConfig()));

    const SoundHandle sound = engine.LoadSound("beep.wav");
    BS_CHECK(sound != kInvalidSound);
    BS_CHECK(engine.IsSoundLoaded(sound));

    // A path the VFS does not know must fail cleanly.
    BS_CHECK(engine.LoadSound("missing.wav") == kInvalidSound);

    engine.Shutdown();
}

BS_TEST_CASE(PlayStopGainPitch) {
    MemoryVfs vfs;
    vfs.AddFile("beep.wav", MakeWav(48000, 1, 4800, 440.0f));

    AudioEngine engine;
    engine.SetVfs(&vfs);
    BS_CHECK(engine.Init(NullConfig()));

    const SoundHandle sound = engine.LoadSound("beep.wav");
    BS_CHECK(sound != kInvalidSound);
    BS_CHECK(!engine.IsPlaying(sound));

    engine.Play(sound);
    BS_CHECK(engine.IsPlaying(sound));

    engine.SetSoundVolume(sound, 0.25f);
    BS_CHECK(std::fabs(engine.GetSoundVolume(sound) - 0.25f) < 1e-4f);
    engine.SetSoundPitch(sound, 1.5f);
    BS_CHECK(std::fabs(engine.GetSoundPitch(sound) - 1.5f) < 1e-4f);

    engine.SetSoundLooping(sound, true);
    engine.Stop(sound);
    BS_CHECK(!engine.IsPlaying(sound));

    engine.Shutdown();
}

BS_TEST_CASE(GroupBus) {
    MemoryVfs vfs;
    vfs.AddFile("beep.wav", MakeWav(48000, 1, 4800, 440.0f));

    AudioEngine engine;
    engine.SetVfs(&vfs);
    BS_CHECK(engine.Init(NullConfig()));

    // "master" exists implicitly.
    BS_CHECK(engine.HasGroup("master"));

    const GroupHandle music = engine.EnsureGroup("music");
    BS_CHECK(music != kInvalidGroup);
    BS_CHECK(engine.HasGroup("music"));
    BS_CHECK(!engine.HasGroup("nope"));

    engine.SetGroupVolume("music", 0.5f);
    BS_CHECK(std::fabs(engine.GetGroupVolume("music") - 0.5f) < 1e-4f);

    engine.SetGroupMute("music", true);
    BS_CHECK(engine.IsGroupMuted("music"));
    BS_CHECK(std::fabs(engine.GetGroupVolume("music")) < 1e-6f);
    engine.SetGroupMute("music", false);
    BS_CHECK(std::fabs(engine.GetGroupVolume("music") - 0.5f) < 1e-4f);

    // Sounds attach to their group at load time.
    const SoundHandle sound = engine.LoadSound("beep.wav", "music");
    BS_CHECK(sound != kInvalidSound);

    engine.Shutdown();
}

BS_TEST_CASE(OneShotPool) {
    MemoryVfs vfs;
    vfs.AddFile("pop.wav", MakeWav(48000, 1, 2400, 880.0f));

    AudioEngine engine;
    engine.SetVfs(&vfs);
    BS_CHECK(engine.Init(NullConfig()));

    BS_CHECK_EQ(engine.GetActiveOneShotCount(), 0u);
    for (u32 i = 0; i < kOneShotPoolSize + 3; ++i) {
        engine.PlayOneShot("pop.wav", {static_cast<f32>(i), 0.0f, 0.0f});
    }
    // The pool never grows past its size; oldest slots are recycled.
    BS_CHECK(engine.GetActiveOneShotCount() <= kOneShotPoolSize);
    BS_CHECK(engine.GetActiveOneShotCount() > 0);

    engine.Shutdown();
}

BS_TEST_CASE(ListenerAndMasterVolume) {
    AudioEngine engine;
    BS_CHECK(engine.Init(NullConfig()));

    engine.SetListenerPosition({1.0f, 2.0f, 3.0f});
    const Vec3 p = engine.GetListenerPosition();
    BS_CHECK(std::fabs(p.x - 1.0f) < 1e-4f);
    BS_CHECK(std::fabs(p.y - 2.0f) < 1e-4f);
    BS_CHECK(std::fabs(p.z - 3.0f) < 1e-4f);

    engine.SetMasterVolume(0.75f);
    BS_CHECK(std::fabs(engine.GetMasterVolume() - 0.75f) < 1e-4f);

    engine.Shutdown();
}

BS_TEST_CASE(NullBackendPumpAdvancesCursor) {
    MemoryVfs vfs;
    vfs.AddFile("beep.wav", MakeWav(48000, 1, 48000, 440.0f)); // one second

    AudioEngine engine;
    engine.SetVfs(&vfs);
    BS_CHECK(engine.Init(NullConfig()));

    const SoundHandle sound = engine.LoadSound("beep.wav");
    BS_CHECK(sound != kInvalidSound);
    engine.Play(sound);
    BS_CHECK_EQ(engine.GetSoundCursorInPcmFrames(sound), 0ull);

    engine.Update(0.25f); // pump a quarter second through the graph
    BS_CHECK(engine.GetSoundCursorInPcmFrames(sound) > 0);

    engine.Shutdown();
}

BS_TEST_CASE(EcsSync) {
    MemoryVfs vfs;
    vfs.AddFile("beep.wav", MakeWav(48000, 1, 4800, 440.0f));

    AudioEngine engine;
    engine.SetVfs(&vfs);
    BS_CHECK(engine.Init(NullConfig()));

    ecs::Scene scene;
    auto& audio = scene.AddSystem<AudioSystem>(engine);

    // Listener entity.
    const ecs::Entity listenerEntity = scene.CreateEntity("listener");
    banal::Transform* listenerTransform = scene.GetComponent<ecs::Transform>(listenerEntity);
    listenerTransform->position = {1.0f, 0.0f, 0.0f};
    scene.AddComponent<ecs::AudioListener>(listenerEntity);

    // Group entity.
    const ecs::Entity groupEntity = scene.CreateEntity("group");
    auto& group = scene.AddComponent<ecs::AudioGroup>(groupEntity);
    group.name = "sfx";
    group.volume = 0.5f;

    // Source entity.
    const ecs::Entity sourceEntity = scene.CreateEntity("source");
    banal::Transform* sourceTransform = scene.GetComponent<ecs::Transform>(sourceEntity);
    sourceTransform->position = {2.0f, 0.0f, 0.0f};
    auto& source = scene.AddComponent<ecs::AudioSource>(sourceEntity);
    source.soundUuid = "beep.wav";
    source.groupName = "sfx";
    source.volume = 0.8f;
    source.playOnAwake = true;

    scene.Update(0.016f);

    // Listener position synced from the world transform.
    const Vec3 lp = engine.GetListenerPosition();
    BS_CHECK(std::fabs(lp.x - 1.0f) < 1e-4f);

    // Group volume applied.
    BS_CHECK(std::fabs(engine.GetGroupVolume("sfx") - 0.5f) < 1e-4f);

    // Source loaded, positioned and started by playOnAwake.
    const SoundHandle sound = audio.GetSourceSound(sourceEntity);
    BS_CHECK(sound != kInvalidSound);
    BS_CHECK(audio.IsSourcePlaying(sourceEntity));
    const Vec3 sp = engine.GetSoundPosition(sound);
    BS_CHECK(std::fabs(sp.x - 2.0f) < 1e-4f);
    BS_CHECK(std::fabs(engine.GetSoundVolume(sound) - 0.8f) < 1e-4f);

    // Moving the entity moves the sound.
    sourceTransform->position = {5.0f, 0.0f, 0.0f};
    scene.InvalidateWorldTransforms();
    scene.Update(0.016f);
    BS_CHECK(std::fabs(engine.GetSoundPosition(sound).x - 5.0f) < 1e-4f);

    // Removing the component tears the sound down.
    scene.RemoveComponent<ecs::AudioSource>(sourceEntity);
    scene.Update(0.016f);
    BS_CHECK(audio.GetSourceSound(sourceEntity) == kInvalidSound);
    BS_CHECK_EQ(audio.GetSourceCount(), 0u); // the torn-down source is swept

    // Destroying the entity cleans up too.
    const ecs::Entity doomed = scene.CreateEntity("doomed");
    auto& doomedSource = scene.AddComponent<ecs::AudioSource>(doomed);
    doomedSource.soundUuid = "beep.wav";
    scene.Update(0.016f);
    BS_CHECK(audio.GetSourceSound(doomed) != kInvalidSound);
    scene.DestroyEntityImmediate(doomed);
    scene.Update(0.016f);
    BS_CHECK(audio.GetSourceSound(doomed) == kInvalidSound);

    engine.Shutdown();
}