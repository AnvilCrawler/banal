#pragma once
// banal/audio/AudioEngine.hpp — the miniaudio engine wrapper (spec 08).
//
// Owns one ma_engine plus everything hanging off it: mixer groups (the group
// bus), persistent sources, and a fixed-size one-shot pool. The miniaudio
// types stay behind a pimpl so engine code only includes banal/audio/*.
//
// Backends:
//   * default  — ma_engine creates its own playback device (falls back to
//                miniaudio's null backend automatically on headless hosts);
//   * nullBackend — no device at all; the graph is pumped manually by
//                Update(deltaTime), which calls ma_engine_read_pcm_frames.
//                Fully deterministic, used by the tests.
//
// Sound data is read through an AudioVfs hook (see AudioVfs.hpp); when none
// is set, miniaudio's default filesystem VFS is used.
#include <banal/audio/AudioVfs.hpp>
#include <banal/core/Base.hpp>
#include <banal/core/Memory.hpp>

#include <string>
#include <vector>

struct ma_engine;

namespace banal::audio {

struct AudioEngineConfig {
    bool nullBackend = false; // headless: no device, pump with Update()
    u32 sampleRate = 48000;   // used when nullBackend (or as a hint otherwise)
    u32 channels = 2;
    f32 masterVolume = 1.0f;
};

using SoundHandle = u32;
using GroupHandle = u32;
inline constexpr SoundHandle kInvalidSound = 0xFFFFFFFFu;
inline constexpr GroupHandle kInvalidGroup = 0xFFFFFFFFu;

// Size of the one-shot pool. PlayOneShot recycles the least recently started
// slot when the pool is exhausted, so it never fails and never allocates.
inline constexpr u32 kOneShotPoolSize = 16;

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // --- lifecycle ----------------------------------------------------------
    bool Init(const AudioEngineConfig& config = {});
    void Shutdown();
    bool IsInitialized() const;

    // Must be called before Init. The engine borrows the pointer; the caller
    // keeps ownership and must outlive the engine.
    void SetVfs(AudioVfs* pVfs) { m_pVfs = pVfs; }
    AudioVfs* GetVfs() const { return m_pVfs; }

    // Pumps the node graph. With nullBackend this reads `deltaTime` worth of
    // frames through ma_engine_read_pcm_frames; with a real device it is a
    // no-op (the device thread drives the graph).
    void Update(f32 deltaTime);

    // --- master / listener ---------------------------------------------------
    void SetMasterVolume(f32 volume);
    f32 GetMasterVolume() const;
    void SetListenerPosition(const Vec3& position);
    Vec3 GetListenerPosition() const;
    // Applied on top of the master volume (miniaudio has no per-listener gain).
    void SetListenerVolume(f32 volume);
    f32 GetListenerVolume() const;

    // --- groups (the group bus) ------------------------------------------------
    // Creates the group if needed and returns its handle. "master" is created
    // implicitly attached to the engine root. Parents must exist or be
    // "master"; a missing parent falls back to the engine root.
    GroupHandle EnsureGroup(const std::string& name, const std::string& parent = "master");
    bool HasGroup(const std::string& name) const;
    GroupHandle FindGroup(const std::string& name) const;
    // Every loaded group, in creation order (index 0 is always "master").
    std::vector<std::string> ListGroups() const;
    void SetGroupVolume(const std::string& name, f32 volume);
    // Effective volume (0 while muted).
    f32 GetGroupVolume(const std::string& name) const;
    void SetGroupMute(const std::string& name, bool mute);
    bool IsGroupMuted(const std::string& name) const;

    // --- sources ---------------------------------------------------------------
    // Loads `path` through the VFS hook and attaches the sound to `groupName`
    // (created at the engine root when missing). Returns kInvalidSound on
    // failure. The sound is stopped and positioned but not started.
    SoundHandle LoadSound(const std::string& path, const std::string& groupName = "master");
    void UnloadSound(SoundHandle sound);
    bool IsSoundLoaded(SoundHandle sound) const;

    void Play(SoundHandle sound);
    void Stop(SoundHandle sound);
    bool IsPlaying(SoundHandle sound) const;

    void SetSoundVolume(SoundHandle sound, f32 volume);
    f32 GetSoundVolume(SoundHandle sound) const;
    void SetSoundPitch(SoundHandle sound, f32 pitch);
    f32 GetSoundPitch(SoundHandle sound) const;
    void SetSoundLooping(SoundHandle sound, bool loop);
    void SetSoundPosition(SoundHandle sound, const Vec3& position);
    Vec3 GetSoundPosition(SoundHandle sound) const;
    void SetSoundDistances(SoundHandle sound, f32 minDistance, f32 maxDistance);
    void SetSoundDoppler(SoundHandle sound, f32 factor);
    u64 GetSoundCursorInPcmFrames(SoundHandle sound) const;

    // --- one-shot pool ------------------------------------------------------------
    // Plays `path` at `position` from a free pool slot, stealing the least
    // recently started slot when the pool is full. Sounds are cached per slot
    // by path, so repeated one-shots of the same file do not re-decode.
    void PlayOneShot(const std::string& path, const Vec3& position, f32 volume = 1.0f,
                     f32 pitch = 1.0f);
    u32 GetActiveOneShotCount() const;

    // Escape hatch for advanced use and tests (read-only intent).
    ma_engine* GetEngine() const;

private:
    struct Impl;
    Scope<Impl> m_pImpl;
    AudioVfs* m_pVfs = nullptr;
};

} // namespace banal::audio