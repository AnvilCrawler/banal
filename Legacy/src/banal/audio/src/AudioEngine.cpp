// src/AudioEngine.cpp — the miniaudio engine wrapper (spec 08).
//
// miniaudio.h is compiled once by miniaudio_impl.cpp; this TU sees the public
// API only. The VFS hook is adapted to ma_vfs_callbacks here: ma_vfs is an
// opaque void* whose first member miniaudio casts to ma_vfs_callbacks, so the
// adapter struct keeps the callbacks table first and a borrowed AudioVfs
// pointer behind it.
#include <banal/audio/AudioEngine.hpp>
#include <banal/core/Logging.hpp>

#include "miniaudio.h"

#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

namespace banal::audio {

namespace {

// --- VFS adapter -------------------------------------------------------------

struct VfsAdapter {
    ma_vfs_callbacks cb; // must be first: ma_vfs_open casts pVFS to this
    AudioVfs* vfs = nullptr;
};

ma_result VfsOnOpen(ma_vfs* pVfs, const char* pPath, ma_uint32 /*openMode*/, ma_vfs_file* pFile) {
    auto* adapter = static_cast<VfsAdapter*>(pVfs);
    u64 handle = 0;
    if (adapter->vfs == nullptr || !adapter->vfs->Open(pPath, &handle)) {
        return MA_DOES_NOT_EXIST;
    }
    *pFile = reinterpret_cast<ma_vfs_file>(static_cast<uintptr_t>(handle));
    return MA_SUCCESS;
}

ma_result VfsOnClose(ma_vfs* pVfs, ma_vfs_file file) {
    auto* adapter = static_cast<VfsAdapter*>(pVfs);
    adapter->vfs->Close(static_cast<u64>(reinterpret_cast<uintptr_t>(file)));
    return MA_SUCCESS;
}

ma_result VfsOnRead(ma_vfs* pVfs, ma_vfs_file file, void* pDst, size_t sizeInBytes,
                    size_t* pBytesRead) {
    auto* adapter = static_cast<VfsAdapter*>(pVfs);
    size_t bytesRead = 0;
    if (!adapter->vfs->Read(static_cast<u64>(reinterpret_cast<uintptr_t>(file)), pDst, sizeInBytes,
                            &bytesRead)) {
        return MA_INVALID_ARGS;
    }
    *pBytesRead = bytesRead;
    // The resource manager treats a zero-length read as end of file.
    return bytesRead == 0 ? MA_AT_END : MA_SUCCESS;
}

ma_result VfsOnSeek(ma_vfs* pVfs, ma_vfs_file file, ma_int64 offset, ma_seek_origin origin) {
    auto* adapter = static_cast<VfsAdapter*>(pVfs);
    AudioVfsSeekOrigin o = AudioVfsSeekOrigin::Start;
    if (origin == ma_seek_origin_current) {
        o = AudioVfsSeekOrigin::Current;
    } else if (origin == ma_seek_origin_end) {
        o = AudioVfsSeekOrigin::End;
    }
    return adapter->vfs->Seek(static_cast<u64>(reinterpret_cast<uintptr_t>(file)),
                              static_cast<i64>(offset), o)
               ? MA_SUCCESS
               : MA_INVALID_ARGS;
}

ma_result VfsOnTell(ma_vfs* pVfs, ma_vfs_file file, ma_int64* pCursor) {
    auto* adapter = static_cast<VfsAdapter*>(pVfs);
    i64 cursor = 0;
    if (!adapter->vfs->Tell(static_cast<u64>(reinterpret_cast<uintptr_t>(file)), &cursor)) {
        return MA_INVALID_ARGS;
    }
    *pCursor = static_cast<ma_int64>(cursor);
    return MA_SUCCESS;
}

ma_result VfsOnInfo(ma_vfs* pVfs, ma_vfs_file file, ma_file_info* pInfo) {
    auto* adapter = static_cast<VfsAdapter*>(pVfs);
    u64 handle = static_cast<u64>(reinterpret_cast<uintptr_t>(file));
    i64 cursor = 0;
    i64 size = 0;
    if (!adapter->vfs->Tell(handle, &cursor) || !adapter->vfs->Seek(handle, 0, AudioVfsSeekOrigin::End) ||
        !adapter->vfs->Tell(handle, &size) ||
        !adapter->vfs->Seek(handle, cursor, AudioVfsSeekOrigin::Start)) {
        return MA_INVALID_ARGS;
    }
    pInfo->sizeInBytes = static_cast<ma_uint64>(size);
    return MA_SUCCESS;
}

// --- engine internals ---------------------------------------------------------

struct SoundEntry {
    ma_sound sound{};
    std::string path;
    std::string group;
    bool loaded = false;
};

struct GroupEntry {
    ma_sound_group group{};
    std::string name;
    f32 volume = 1.0f;
    bool mute = false;
    bool loaded = false;
};

struct OneShotSlot {
    ma_sound sound{};
    std::string path;
    bool loaded = false;
    u64 lastStart = 0;
};

} // namespace

struct AudioEngine::Impl {
    ma_engine engine{};
    bool initialized = false;
    AudioEngineConfig config;

    VfsAdapter vfsAdapter{};
    // deque, not vector: miniaudio's node graph keeps pointers to the
    // ma_sound/ma_sound_group structs, so their addresses must stay stable
    // across later insertions (vector push_back would realloc and dangle).
    std::deque<SoundEntry> sounds;
    std::deque<GroupEntry> groups; // index 0 is always "master"
    std::array<OneShotSlot, kOneShotPoolSize> oneShots{};
    u64 oneShotTick = 0;

    f32 masterVolume = 1.0f;
    f32 listenerVolume = 1.0f;

    // Scratch for the null-backend pump; one second of stereo f32 is plenty.
    std::vector<f32> pumpBuffer;

    GroupEntry* FindGroup(const std::string& name) {
        for (size_t i = 0; i < groups.size(); ++i) {
            if (groups[i].loaded && groups[i].name == name) {
                return &groups[i];
            }
        }
        return nullptr;
    }

    SoundEntry* FindSound(SoundHandle handle) {
        if (handle == kInvalidSound || handle >= sounds.size()) {
            return nullptr;
        }
        SoundEntry& entry = sounds[handle];
        return entry.loaded ? &entry : nullptr;
    }

    void ApplyMasterVolume() {
        if (initialized) {
            ma_engine_set_volume(&engine, masterVolume * listenerVolume);
        }
    }
};

AudioEngine::AudioEngine() : m_pImpl(new Impl()) {}

AudioEngine::~AudioEngine() {
    Shutdown();
}

bool AudioEngine::Init(const AudioEngineConfig& config) {
    if (m_pImpl->initialized) {
        return true;
    }
    m_pImpl->config = config;
    m_pImpl->masterVolume = config.masterVolume;
    m_pImpl->listenerVolume = 1.0f;

    ma_engine_config engineConfig = ma_engine_config_init();
    engineConfig.channels = config.channels;
    engineConfig.sampleRate = config.sampleRate;
    if (config.nullBackend) {
        // No device at all: the graph is pumped by Update() through
        // ma_engine_read_pcm_frames. Deterministic and headless.
        engineConfig.noDevice = MA_TRUE;
    }
    if (m_pVfs != nullptr) {
        m_pImpl->vfsAdapter.vfs = m_pVfs;
        m_pImpl->vfsAdapter.cb.onOpen = &VfsOnOpen;
        m_pImpl->vfsAdapter.cb.onOpenW = nullptr;
        m_pImpl->vfsAdapter.cb.onClose = &VfsOnClose;
        m_pImpl->vfsAdapter.cb.onRead = &VfsOnRead;
        m_pImpl->vfsAdapter.cb.onWrite = nullptr;
        m_pImpl->vfsAdapter.cb.onSeek = &VfsOnSeek;
        m_pImpl->vfsAdapter.cb.onTell = &VfsOnTell;
        m_pImpl->vfsAdapter.cb.onInfo = &VfsOnInfo;
        engineConfig.pResourceManagerVFS = reinterpret_cast<ma_vfs*>(&m_pImpl->vfsAdapter);
    }

    const ma_result result = ma_engine_init(&engineConfig, &m_pImpl->engine);
    if (result != MA_SUCCESS) {
        bs_error("AudioEngine: ma_engine_init failed (" + std::to_string(result) + ")");
        return false;
    }
    m_pImpl->initialized = true;
    m_pImpl->pumpBuffer.resize(
        static_cast<size_t>(m_pImpl->engine.sampleRate) * m_pImpl->config.channels * 2);

    // The master group always exists so sources can attach to it by name.
    EnsureGroup("master");
    return true;
}

void AudioEngine::Shutdown() {
    if (!m_pImpl->initialized) {
        return;
    }
    for (auto& slot : m_pImpl->oneShots) {
        if (slot.loaded) {
            ma_sound_uninit(&slot.sound);
            slot.loaded = false;
            slot.path.clear();
        }
    }
    for (auto& sound : m_pImpl->sounds) {
        if (sound.loaded) {
            ma_sound_uninit(&sound.sound);
            sound.loaded = false;
        }
    }
    for (auto& group : m_pImpl->groups) {
        if (group.loaded) {
            ma_sound_group_uninit(&group.group);
            group.loaded = false;
        }
    }
    ma_engine_uninit(&m_pImpl->engine);
    m_pImpl->initialized = false;
    m_pImpl->sounds.clear();
    m_pImpl->groups.clear();
}

bool AudioEngine::IsInitialized() const {
    return m_pImpl->initialized;
}

void AudioEngine::Update(f32 deltaTime) {
    if (!m_pImpl->initialized || !m_pImpl->config.nullBackend) {
        return; // a real device drives the graph on its own thread
    }
    const u64 frames = static_cast<u64>(
        std::llround(static_cast<f64>(deltaTime) * static_cast<f64>(m_pImpl->engine.sampleRate)));
    if (frames == 0) {
        return;
    }
    const u64 capacity = m_pImpl->pumpBuffer.size() / m_pImpl->config.channels;
    const u64 chunk = frames < capacity ? frames : capacity;
    ma_uint64 read = 0;
    ma_engine_read_pcm_frames(&m_pImpl->engine, m_pImpl->pumpBuffer.data(), chunk, &read);
}

void AudioEngine::SetMasterVolume(f32 volume) {
    m_pImpl->masterVolume = volume;
    m_pImpl->ApplyMasterVolume();
}

f32 AudioEngine::GetMasterVolume() const {
    return m_pImpl->masterVolume;
}

void AudioEngine::SetListenerPosition(const Vec3& position) {
    if (m_pImpl->initialized) {
        ma_engine_listener_set_position(&m_pImpl->engine, 0, position.x, position.y, position.z);
    }
}

Vec3 AudioEngine::GetListenerPosition() const {
    if (!m_pImpl->initialized) {
        return {};
    }
    const ma_vec3f p = ma_engine_listener_get_position(&m_pImpl->engine, 0);
    return {p.x, p.y, p.z};
}

void AudioEngine::SetListenerVolume(f32 volume) {
    m_pImpl->listenerVolume = volume;
    m_pImpl->ApplyMasterVolume();
}

f32 AudioEngine::GetListenerVolume() const {
    return m_pImpl->listenerVolume;
}

GroupHandle AudioEngine::EnsureGroup(const std::string& name, const std::string& parent) {
    for (size_t i = 0; i < m_pImpl->groups.size(); ++i) {
        if (m_pImpl->groups[i].loaded && m_pImpl->groups[i].name == name) {
            return static_cast<GroupHandle>(i);
        }
    }
    m_pImpl->groups.emplace_back();
    GroupEntry& entry = m_pImpl->groups.back(); // deque: address stays stable
    entry.name = name;
    ma_sound_group* pParent = nullptr;
    if (name != "master") {
        for (size_t i = 0; i < m_pImpl->groups.size(); ++i) {
            if (m_pImpl->groups[i].loaded && m_pImpl->groups[i].name == parent) {
                pParent = &m_pImpl->groups[i].group;
                break;
            }
        }
        if (pParent == nullptr && parent != "master") {
            bs_warn("AudioEngine: unknown parent group '" + parent + "', attaching to master");
        }
        if (pParent == nullptr) {
            pParent = &m_pImpl->groups.front().group;
        }
    }
    const ma_result result = ma_sound_group_init(&m_pImpl->engine, 0, pParent, &entry.group);
    if (result != MA_SUCCESS) {
        bs_error("AudioEngine: ma_sound_group_init('" + name + "') failed");
        m_pImpl->groups.pop_back();
        return kInvalidGroup;
    }
    entry.loaded = true;
    return static_cast<GroupHandle>(m_pImpl->groups.size() - 1);
}

bool AudioEngine::HasGroup(const std::string& name) const {
    return m_pImpl->FindGroup(name) != nullptr;
}

GroupHandle AudioEngine::FindGroup(const std::string& name) const {
    for (size_t i = 0; i < m_pImpl->groups.size(); ++i) {
        if (m_pImpl->groups[i].loaded && m_pImpl->groups[i].name == name) {
            return static_cast<GroupHandle>(i);
        }
    }
    return kInvalidGroup;
}

std::vector<std::string> AudioEngine::ListGroups() const {
    std::vector<std::string> names;
    for (const GroupEntry& group : m_pImpl->groups) {
        if (group.loaded) {
            names.push_back(group.name);
        }
    }
    return names;
}

void AudioEngine::SetGroupVolume(const std::string& name, f32 volume) {
    if (GroupEntry* group = m_pImpl->FindGroup(name)) {
        group->volume = volume;
        ma_sound_group_set_volume(&group->group, group->mute ? 0.0f : volume);
    }
}

f32 AudioEngine::GetGroupVolume(const std::string& name) const {
    const GroupEntry* group = m_pImpl->FindGroup(name);
    return group == nullptr ? 0.0f : ma_sound_group_get_volume(&group->group);
}

void AudioEngine::SetGroupMute(const std::string& name, bool mute) {
    if (GroupEntry* group = m_pImpl->FindGroup(name)) {
        group->mute = mute;
        ma_sound_group_set_volume(&group->group, mute ? 0.0f : group->volume);
    }
}

bool AudioEngine::IsGroupMuted(const std::string& name) const {
    const GroupEntry* group = m_pImpl->FindGroup(name);
    return group != nullptr && group->mute;
}

SoundHandle AudioEngine::LoadSound(const std::string& path, const std::string& groupName) {
    if (!m_pImpl->initialized) {
        return kInvalidSound;
    }
    GroupEntry* group = m_pImpl->FindGroup(groupName);
    if (group == nullptr) {
        EnsureGroup(groupName);
        group = m_pImpl->FindGroup(groupName);
    }

    m_pImpl->sounds.emplace_back();
    SoundEntry& entry = m_pImpl->sounds.back(); // deque: address stays stable
    entry.path = path;
    entry.group = groupName;
    const ma_result result =
        ma_sound_init_from_file(&m_pImpl->engine, path.c_str(), 0,
                                group != nullptr ? &group->group : nullptr, nullptr, &entry.sound);
    if (result != MA_SUCCESS) {
        bs_error("AudioEngine: failed to load sound '" + path + "'");
        m_pImpl->sounds.pop_back();
        return kInvalidSound;
    }
    entry.loaded = true;
    return static_cast<SoundHandle>(m_pImpl->sounds.size() - 1);
}

void AudioEngine::UnloadSound(SoundHandle sound) {
    if (SoundEntry* entry = m_pImpl->FindSound(sound)) {
        ma_sound_uninit(&entry->sound);
        entry->loaded = false;
        entry->path.clear();
    }
}

bool AudioEngine::IsSoundLoaded(SoundHandle sound) const {
    return m_pImpl->FindSound(sound) != nullptr;
}

void AudioEngine::Play(SoundHandle sound) {
    if (SoundEntry* entry = m_pImpl->FindSound(sound)) {
        ma_sound_start(&entry->sound);
    }
}

void AudioEngine::Stop(SoundHandle sound) {
    if (SoundEntry* entry = m_pImpl->FindSound(sound)) {
        ma_sound_stop(&entry->sound);
    }
}

bool AudioEngine::IsPlaying(SoundHandle sound) const {
    const SoundEntry* entry = m_pImpl->FindSound(sound);
    return entry != nullptr && ma_sound_is_playing(&entry->sound) == MA_TRUE;
}

void AudioEngine::SetSoundVolume(SoundHandle sound, f32 volume) {
    if (SoundEntry* entry = m_pImpl->FindSound(sound)) {
        ma_sound_set_volume(&entry->sound, volume);
    }
}

f32 AudioEngine::GetSoundVolume(SoundHandle sound) const {
    const SoundEntry* entry = m_pImpl->FindSound(sound);
    return entry == nullptr ? 0.0f : ma_sound_get_volume(&entry->sound);
}

void AudioEngine::SetSoundPitch(SoundHandle sound, f32 pitch) {
    if (SoundEntry* entry = m_pImpl->FindSound(sound)) {
        ma_sound_set_pitch(&entry->sound, pitch);
    }
}

f32 AudioEngine::GetSoundPitch(SoundHandle sound) const {
    const SoundEntry* entry = m_pImpl->FindSound(sound);
    return entry == nullptr ? 0.0f : ma_sound_get_pitch(&entry->sound);
}

void AudioEngine::SetSoundLooping(SoundHandle sound, bool loop) {
    if (SoundEntry* entry = m_pImpl->FindSound(sound)) {
        ma_sound_set_looping(&entry->sound, loop ? MA_TRUE : MA_FALSE);
    }
}

void AudioEngine::SetSoundPosition(SoundHandle sound, const Vec3& position) {
    if (SoundEntry* entry = m_pImpl->FindSound(sound)) {
        ma_sound_set_position(&entry->sound, position.x, position.y, position.z);
    }
}

Vec3 AudioEngine::GetSoundPosition(SoundHandle sound) const {
    if (const SoundEntry* entry = m_pImpl->FindSound(sound)) {
        const ma_vec3f p = ma_sound_get_position(&entry->sound);
        return {p.x, p.y, p.z};
    }
    return {};
}

void AudioEngine::SetSoundDistances(SoundHandle sound, f32 minDistance, f32 maxDistance) {
    if (SoundEntry* entry = m_pImpl->FindSound(sound)) {
        ma_sound_set_min_distance(&entry->sound, minDistance);
        ma_sound_set_max_distance(&entry->sound, maxDistance);
    }
}

void AudioEngine::SetSoundDoppler(SoundHandle sound, f32 factor) {
    if (SoundEntry* entry = m_pImpl->FindSound(sound)) {
        ma_sound_set_doppler_factor(&entry->sound, factor);
    }
}

u64 AudioEngine::GetSoundCursorInPcmFrames(SoundHandle sound) const {
    if (const SoundEntry* entry = m_pImpl->FindSound(sound)) {
        ma_uint64 cursor = 0;
        ma_sound_get_cursor_in_pcm_frames(&entry->sound, &cursor);
        return cursor;
    }
    return 0;
}

void AudioEngine::PlayOneShot(const std::string& path, const Vec3& position, f32 volume,
                              f32 pitch) {
    if (!m_pImpl->initialized) {
        return;
    }
    OneShotSlot* slot = nullptr;
    for (auto& candidate : m_pImpl->oneShots) {
        if (!candidate.loaded || ma_sound_is_playing(&candidate.sound) != MA_TRUE) {
            slot = &candidate;
            break;
        }
    }
    if (slot == nullptr) {
        // Pool exhausted: steal the least recently started slot.
        slot = &m_pImpl->oneShots[0];
        for (auto& candidate : m_pImpl->oneShots) {
            if (candidate.lastStart < slot->lastStart) {
                slot = &candidate;
            }
        }
        ma_sound_stop(&slot->sound);
    }
    if (!slot->loaded || slot->path != path) {
        if (slot->loaded) {
            ma_sound_uninit(&slot->sound);
        }
        const ma_result result =
            ma_sound_init_from_file(&m_pImpl->engine, path.c_str(), 0, nullptr, nullptr, &slot->sound);
        if (result != MA_SUCCESS) {
            bs_error("AudioEngine: one-shot load failed for '" + path + "'");
            slot->loaded = false;
            return;
        }
        slot->loaded = true;
        slot->path = path;
    }
    ma_sound_set_position(&slot->sound, position.x, position.y, position.z);
    ma_sound_set_volume(&slot->sound, volume);
    ma_sound_set_pitch(&slot->sound, pitch);
    ma_sound_start(&slot->sound);
    slot->lastStart = ++m_pImpl->oneShotTick;
}

u32 AudioEngine::GetActiveOneShotCount() const {
    u32 count = 0;
    for (const auto& slot : m_pImpl->oneShots) {
        if (slot.loaded && ma_sound_is_playing(&slot.sound) == MA_TRUE) {
            ++count;
        }
    }
    return count;
}

ma_engine* AudioEngine::GetEngine() const {
    return m_pImpl->initialized ? &m_pImpl->engine : nullptr;
}

} // namespace banal::audio