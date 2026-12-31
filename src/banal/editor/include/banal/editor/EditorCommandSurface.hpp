#pragma once
// banal/editor/EditorCommandSurface.hpp — the shared editor command surface
// (spec 10 + spec 20).
//
// This is the one object a non-GUI caller (the headless editor-app, an agent,
// a test) uses to drive the editor. It owns the edit scene, the undo/redo
// history, the selection, the three panel models and the play-mode controller,
// and it routes every mutation through the history so undo/redo just works.
//
// The defining property is "nothing fails silently": every command reports a
// typed CommandError, which the surface returns to the caller and records in
// the console panel. A command never returns void and swallows a failure.
#include <banal/core/Base.hpp>
#include <banal/core/Json.hpp>
#include <banal/core/Memory.hpp>
#include <banal/core/Logging.hpp>
#include <banal/ecs/Entity.hpp>
#include <banal/ecs/Scene.hpp>

#include <banal/editor/EditorCommand.hpp>
#include <banal/editor/EditorHistory.hpp>
#include <banal/editor/EditorSelection.hpp>
#include <banal/editor/Panels.hpp>
#include <banal/editor/PlayModeController.hpp>

#include <memory>
#include <string>
#include <vector>

namespace banal::editor {

namespace ecs = banal::ecs;

class EditorCommandSurface {
public:
    explicit EditorCommandSurface(banal::Ref<ecs::Scene> scene);

    // --- the edit scene -----------------------------------------------------
    ecs::Scene& Scene() { return *m_scene; }
    const ecs::Scene& Scene() const { return *m_scene; }
    const std::string& SceneName() const { return m_scene->GetName(); }
    bool HasScene() const { return m_scene != nullptr; }

    // --- command execution --------------------------------------------------
    // Run any command through the history. Returns the typed error; None means
    // the command succeeded and is now undoable.
    CommandError Execute(std::unique_ptr<EditorCommand> command);

    // Convenience factories: build a concrete command and run it. Each returns
    // the typed error so the caller can react instead of guessing.
    CommandError CreateEntity(const std::string& name);
    CommandError DestroyEntity(ecs::Entity entity);
    CommandError SetEntityName(ecs::Entity entity, const std::string& name);
    CommandError AddComponent(ecs::Entity entity, const std::string& componentName);
    CommandError RemoveComponent(ecs::Entity entity, const std::string& componentName);
    CommandError SetComponentFieldValue(ecs::Entity entity, const std::string& component,
                                        const std::string& field, banal::Json value);
    CommandError SetParent(ecs::Entity child, ecs::Entity parent);

    // --- history ------------------------------------------------------------
    CommandError Undo();
    CommandError Redo();
    bool CanUndo() const { return m_history.CanUndo(); }
    bool CanRedo() const { return m_history.CanRedo(); }
    std::size_t UndoDepth() const { return m_history.UndoDepth(); }
    std::size_t RedoDepth() const { return m_history.RedoDepth(); }
    std::size_t HistoryLimit() const { return m_history.MaxDepth(); }
    void SetHistoryLimit(std::size_t limit) { m_history.SetMaxDepth(limit); }
    void ClearHistory() { m_history.Clear(); }

    // --- transactions -------------------------------------------------------
    // Commands executed between Begin and Commit become one undo/redo unit.
    // A failed command automatically rolls back the current transaction, so a
    // partially applied group is never recorded.
    CommandError BeginTransaction(const std::string& name);
    CommandError CommitTransaction();
    CommandError AbortTransaction();
    bool InTransaction() const { return !m_transactions.empty(); }
    std::size_t TransactionDepth() const { return m_transactions.size(); }

    // --- selection ----------------------------------------------------------
    CommandError Select(ecs::Entity entity);
    CommandError Deselect(ecs::Entity entity);
    void DeselectAll() { m_selection.DeselectAll(); }
    std::vector<ecs::Entity> Selected() const { return m_selection.Selected(); }
    bool IsSelected(ecs::Entity entity) const { return m_selection.IsSelected(entity); }
    std::size_t SelectionSize() const { return m_selection.Size(); }

    // --- play mode ----------------------------------------------------------
    // Starts play on a copy of the edit scene. Returns false if already playing
    // or the clone failed. While playing, edit commands are rejected.
    bool StartPlay();
    bool PausePlay();
    bool ResumePlay();
    void StopPlay();
    bool IsPlaying() const { return m_play.IsPlaying(); }
    bool IsPaused() const { return m_play.IsPaused(); }
    ecs::Scene& PlayScene() { return m_play.Scene(); }
    const ecs::Scene& PlayScene() const { return m_play.Scene(); }
    u64 PlayFrameCount() const { return m_play.FrameCount(); }
    void PlayStep(f32 deltaTime) { m_play.Step(deltaTime); }
    void PlayFrames(i32 count, f32 deltaTime) { m_play.RunFrames(count, deltaTime); }
    // True when play mode is not running or the edit scene is byte-identical to
    // its pre-play snapshot (i.e. play mode left it alone).
    bool PlayIsolationIntact() const { return m_play.IsolationIntact(*m_scene); }

    // --- panels -------------------------------------------------------------
    HierarchyPanel& Hierarchy() { return m_hierarchy; }
    InspectorPanel& Inspector() { return m_inspector; }
    ConsolePanel& Console() { return m_console; }

    // --- logging ------------------------------------------------------------
    // Record a line in the console panel. Errors and warnings are also routed
    // to the global logger so a headless run prints them.
    void Log(banal::LogLevel level, const std::string& message);

private:
    // Edit commands are not allowed while playing: the edit scene is the thing
    // play mode protects, so it must not be reachable during play.
    bool InEditMode() const { return !m_play.IsPlaying(); }

    struct TransactionContext {
        std::string name;
        std::vector<std::unique_ptr<EditorCommand>> commands;
    };

    CommandError ExecuteDirect(std::unique_ptr<EditorCommand> command);
    CommandError ExecuteInTransaction(std::unique_ptr<EditorCommand> command);
    CommandError RollbackTransaction(TransactionContext& transaction);
    void RefreshPanels();

    banal::Ref<ecs::Scene> m_scene;
    EditorHistory m_history;
    EditorSelection m_selection;
    PlayModeController m_play;
    HierarchyPanel m_hierarchy;
    InspectorPanel m_inspector;
    ConsolePanel m_console;
    std::vector<TransactionContext> m_transactions;
};

} // namespace banal::editor
