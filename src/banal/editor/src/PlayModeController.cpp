// banal/editor/src/PlayModeController.cpp — play mode on a scene copy.
#include <banal/editor/PlayModeController.hpp>
#include <banal/ecs/SceneSerializer.hpp>

namespace banal::editor {

bool PlayModeController::StartPlay(const banal::Ref<ecs::Scene>& editScene) {
    if (m_playing) {
        return false;
    }
    if (!editScene) {
        return false;
    }
    // Clone through the serializer: this is the same path a save file uses, so
    // systems are not carried over and the edit scene is never referenced by
    // the play scene. The edit scene is captured as a snapshot so isolation can
    // be verified later.
    m_playScene = ecs::SceneSerializer::Clone(*editScene);
    if (!m_playScene) {
        return false;
    }
    m_editSnapshot = ecs::SceneSerializer::SaveToString(*editScene);
    m_playing = true;
    m_paused = false;
    m_frameCount = 0;
    return true;
}

void PlayModeController::StopPlay() {
    if (!m_playing) {
        return;
    }
    m_playScene = nullptr;
    m_editSnapshot.clear();
    m_playing = false;
    m_paused = false;
    m_frameCount = 0;
}

bool PlayModeController::PausePlay() {
    if (!m_playing || m_paused) {
        return false;
    }
    m_paused = true;
    return true;
}

bool PlayModeController::ResumePlay() {
    if (!m_playing || !m_paused) {
        return false;
    }
    m_paused = false;
    return true;
}

void PlayModeController::Step(f32 deltaTime) {
    if (!m_playing || m_paused) {
        return;
    }
    m_playScene->Update(deltaTime);
    ++m_frameCount;
}

void PlayModeController::RunFrames(i32 count, f32 deltaTime) {
    for (i32 i = 0; i < count && m_playing; ++i) {
        Step(deltaTime);
    }
}

bool PlayModeController::IsolationIntact(const ecs::Scene& editScene) const {
    if (!m_playing) {
        return true;
    }
    return ecs::SceneSerializer::SaveToString(editScene) == m_editSnapshot;
}

} // namespace banal::editor
