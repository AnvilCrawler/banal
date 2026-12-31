#pragma once
// banal/editor/PlayModeController.hpp — play mode on a scene copy (spec 10).
//
// Play mode runs the simulation on a *copy* of the edited scene, obtained
// through the serializer (the same path a save file uses). Systems are engine
// code and are deliberately not carried over by the clone, so the caller adds
// the game systems to the copy. The edited scene is never touched: play mode is
// isolated by construction, which is the M8 acceptance criterion.
#include <banal/core/Base.hpp>
#include <banal/core/Memory.hpp>
#include <banal/ecs/Entity.hpp>
#include <banal/ecs/Scene.hpp>

namespace banal::editor {

namespace ecs = banal::ecs;

class PlayModeController {
public:
    // Clone the edit scene and start playing. Returns false if already playing
    // or if the clone fails. The edit scene is not modified.
    bool StartPlay(const banal::Ref<ecs::Scene>& editScene);

    // Stop playing and discard the clone. The edit scene is untouched.
    void StopPlay();

    // Pause/resume play without discarding the play clone. The edit scene is
    // still protected while paused.
    bool PausePlay();
    bool ResumePlay();

    bool IsPlaying() const { return m_playing; }
    bool IsPaused() const { return m_paused; }

    // Advance the play scene by one fixed timestep, or by `count` frames.
    void Step(f32 deltaTime);
    void RunFrames(i32 count, f32 deltaTime);

    ecs::Scene& Scene() { return *m_playScene; }
    const ecs::Scene& Scene() const { return *m_playScene; }
    u64 FrameCount() const { return m_frameCount; }

    // Add a system to the play scene (the clone). Safe to call before or during
    // play; the system runs from the next frame.
    template<typename TSystem, typename... TArgs>
    TSystem& AddSystem(TArgs&&... args) {
        return m_playScene->AddSystem<TSystem>(std::forward<TArgs>(args)...);
    }

    // True when play mode is not running, or the edit scene still serializes to
    // exactly the snapshot taken at StartPlay — i.e. play mode never mutated it.
    bool IsolationIntact(const ecs::Scene& editScene) const;

private:
    bool m_playing = false;
    bool m_paused = false;
    u64 m_frameCount = 0;
    banal::Ref<ecs::Scene> m_playScene;
    std::string m_editSnapshot; // SaveToString of the edit scene at StartPlay
};

} // namespace banal::editor
