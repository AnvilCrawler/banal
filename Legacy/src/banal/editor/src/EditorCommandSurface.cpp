// banal/editor/src/EditorCommandSurface.cpp — the shared editor command surface.
#include <banal/editor/EditorCommandSurface.hpp>

#include <banal/editor/EditorCommand.hpp>
#include <banal/editor/EditorHistory.hpp>
#include <banal/editor/EditorSelection.hpp>
#include <banal/editor/Panels.hpp>
#include <banal/editor/PlayModeController.hpp>

#include <utility>

namespace banal::editor {

EditorCommandSurface::EditorCommandSurface(banal::Ref<ecs::Scene> scene)
    : m_scene(std::move(scene)) {
    if (m_scene) {
        m_hierarchy.SetScene(m_scene.get());
        m_inspector.SetScene(m_scene.get());
    }
}

// --- command execution ------------------------------------------------------

CommandError EditorCommandSurface::Execute(std::unique_ptr<EditorCommand> command) {
    if (!command) {
        return CommandError::InvalidParameter;
    }
    if (InTransaction()) {
        return ExecuteInTransaction(std::move(command));
    }
    return ExecuteDirect(std::move(command));
}

CommandError EditorCommandSurface::ExecuteDirect(std::unique_ptr<EditorCommand> command) {
    if (!command) {
        return CommandError::InvalidParameter;
    }
    const std::string name = command->Name();
    CommandError error = m_history.Push(std::move(command));
    if (error == CommandError::None) {
        // Keep the panels reflecting the edit scene after a successful change.
        RefreshPanels();
        Log(banal::LogLevel::Info, std::string("command '") + name + "' succeeded");
    } else {
        // command was moved into history above, so capture its name first.
        Log(banal::LogLevel::Error, std::string("command '") + name + "' failed: " +
                                    CommandErrorToString(error));
    }
    return error;
}

CommandError EditorCommandSurface::ExecuteInTransaction(std::unique_ptr<EditorCommand> command) {
    if (!command || m_transactions.empty()) {
        return command ? CommandError::TransactionNotActive : CommandError::InvalidParameter;
    }

    TransactionContext& transaction = m_transactions.back();
    const std::string name = command->Name();
    CommandError error = command->Execute();
    if (error == CommandError::None) {
        transaction.commands.push_back(std::move(command));
        RefreshPanels();
        Log(banal::LogLevel::Info, std::string("transaction '") + transaction.name +
                                       + "' recorded command '" + name + "'");
        return CommandError::None;
    }

    // A failed command leaves the current transaction in all-or-nothing state:
    // every child already recorded in this transaction is rolled back and the
    // transaction is discarded rather than partially applied.
    TransactionContext failed = std::move(transaction);
    m_transactions.pop_back();
    CommandError rollbackError = RollbackTransaction(failed);
    if (rollbackError != CommandError::None) {
        Log(banal::LogLevel::Error, std::string("transaction '") + failed.name +
                                        + "' rollback failed: " + CommandErrorToString(rollbackError));
        return rollbackError;
    }
    Log(banal::LogLevel::Error, std::string("command '") + name +
                                    + "' failed: " + CommandErrorToString(error));
    return error;
}

CommandError EditorCommandSurface::CreateEntity(const std::string& name) {
    if (!InEditMode()) {
        return CommandError::AlreadyInPlayMode;
    }
    return Execute(std::make_unique<CreateEntityCommand>(*m_scene, name));
}

CommandError EditorCommandSurface::DestroyEntity(ecs::Entity entity) {
    if (!InEditMode()) {
        return CommandError::AlreadyInPlayMode;
    }
    return Execute(std::make_unique<DestroyEntityCommand>(*m_scene, entity));
}

CommandError EditorCommandSurface::SetEntityName(ecs::Entity entity, const std::string& name) {
    if (!InEditMode()) {
        return CommandError::AlreadyInPlayMode;
    }
    return Execute(std::make_unique<SetNameCommand>(*m_scene, entity, name));
}

CommandError EditorCommandSurface::AddComponent(ecs::Entity entity, const std::string& componentName) {
    if (!InEditMode()) {
        return CommandError::AlreadyInPlayMode;
    }
    return Execute(std::make_unique<AddComponentCommand>(*m_scene, entity, componentName));
}

CommandError EditorCommandSurface::RemoveComponent(ecs::Entity entity, const std::string& componentName) {
    if (!InEditMode()) {
        return CommandError::AlreadyInPlayMode;
    }
    return Execute(std::make_unique<RemoveComponentCommand>(*m_scene, entity, componentName));
}

CommandError EditorCommandSurface::SetComponentFieldValue(
    ecs::Entity entity, const std::string& component, const std::string& field, banal::Json value) {
    if (!InEditMode()) {
        return CommandError::AlreadyInPlayMode;
    }
    return Execute(std::make_unique<SetComponentFieldCommand>(*m_scene, entity, component, field,
                                                              std::move(value)));
}

CommandError EditorCommandSurface::SetParent(ecs::Entity child, ecs::Entity parent) {
    if (!InEditMode()) {
        return CommandError::AlreadyInPlayMode;
    }
    return Execute(std::make_unique<SetParentCommand>(*m_scene, child, parent));
}

// --- history ----------------------------------------------------------------

CommandError EditorCommandSurface::Undo() {
    CommandError error = m_history.Undo();
    if (error == CommandError::None) {
        m_scene->FlushDeferred();
        RefreshPanels();
    }
    return error;
}

CommandError EditorCommandSurface::Redo() {
    CommandError error = m_history.Redo();
    if (error == CommandError::None) {
        m_scene->FlushDeferred();
        RefreshPanels();
    }
    return error;
}

CommandError EditorCommandSurface::BeginTransaction(const std::string& name) {
    if (!InEditMode()) {
        return CommandError::AlreadyInPlayMode;
    }
    if (name.empty()) {
        Log(banal::LogLevel::Error, "transaction requires a name");
        return CommandError::InvalidParameter;
    }
    m_transactions.push_back(TransactionContext{name, {}});
    Log(banal::LogLevel::Info, "transaction '" + name + "' started");
    return CommandError::None;
}

CommandError EditorCommandSurface::CommitTransaction() {
    if (m_transactions.empty()) {
        Log(banal::LogLevel::Error, "transaction commit requested with no active transaction");
        return CommandError::TransactionNotActive;
    }

    TransactionContext transaction = std::move(m_transactions.back());
    m_transactions.pop_back();
    if (transaction.commands.empty()) {
        Log(banal::LogLevel::Debug, "empty transaction '" + transaction.name + "' committed");
        return CommandError::None;
    }

    auto composite = std::make_unique<CompositeCommand>(transaction.name, std::move(transaction.commands));
    composite->MarkCommandsExecuted();

    if (!m_transactions.empty()) {
        m_transactions.back().commands.push_back(std::move(composite));
        Log(banal::LogLevel::Info, "nested transaction '" + transaction.name + "' committed into parent");
        return CommandError::None;
    }

    CommandError error = m_history.RecordExecuted(std::move(composite));
    if (error == CommandError::None) {
        Log(banal::LogLevel::Info, "transaction '" + transaction.name + "' committed");
    } else {
        Log(banal::LogLevel::Error, "transaction '" + transaction.name + "' commit failed: " +
                                        CommandErrorToString(error));
    }
    return error;
}

CommandError EditorCommandSurface::AbortTransaction() {
    if (m_transactions.empty()) {
        Log(banal::LogLevel::Error, "transaction abort requested with no active transaction");
        return CommandError::TransactionNotActive;
    }

    TransactionContext transaction = std::move(m_transactions.back());
    m_transactions.pop_back();
    CommandError error = RollbackTransaction(transaction);
    if (error == CommandError::None) {
        Log(banal::LogLevel::Info, "transaction '" + transaction.name + "' aborted");
    } else {
        Log(banal::LogLevel::Error, "transaction '" + transaction.name + "' rollback failed: " +
                                        CommandErrorToString(error));
    }
    return error;
}

CommandError EditorCommandSurface::RollbackTransaction(TransactionContext& transaction) {
    CommandError firstError = CommandError::None;
    for (auto command = transaction.commands.rbegin(); command != transaction.commands.rend(); ++command) {
        CommandError error = (*command)->Undo();
        if (error != CommandError::None && firstError == CommandError::None) {
            firstError = error;
        }
    }
    transaction.commands.clear();
    RefreshPanels();
    return firstError == CommandError::None ? CommandError::None : CommandError::TransactionFailed;
}

void EditorCommandSurface::RefreshPanels() {
    m_hierarchy.SetScene(m_scene.get());
    m_inspector.SetScene(m_scene.get());
}

// --- selection --------------------------------------------------------------

CommandError EditorCommandSurface::Select(ecs::Entity entity) {
    if (!InEditMode()) {
        return CommandError::AlreadyInPlayMode;
    }
    if (!entity.IsValid() || !m_scene->IsAlive(entity)) {
        return CommandError::EntityNotFound;
    }
    return Execute(std::make_unique<SelectEntityCommand>(m_selection, entity));
}

CommandError EditorCommandSurface::Deselect(ecs::Entity entity) {
    if (!InEditMode()) {
        return CommandError::AlreadyInPlayMode;
    }
    return Execute(std::make_unique<DeselectEntityCommand>(m_selection, entity));
}

// --- play mode --------------------------------------------------------------

bool EditorCommandSurface::StartPlay() {
    if (m_play.IsPlaying()) {
        return false;
    }
    if (InTransaction()) {
        Log(banal::LogLevel::Error, "cannot start play mode while a transaction is open");
        return false;
    }
    bool started = m_play.StartPlay(m_scene);
    if (started) {
        Log(banal::LogLevel::Info, "play mode started");
    }
    return started;
}

bool EditorCommandSurface::PausePlay() {
    bool paused = m_play.PausePlay();
    if (paused) {
        Log(banal::LogLevel::Info, "play mode paused");
    }
    return paused;
}

bool EditorCommandSurface::ResumePlay() {
    bool resumed = m_play.ResumePlay();
    if (resumed) {
        Log(banal::LogLevel::Info, "play mode resumed");
    }
    return resumed;
}

void EditorCommandSurface::StopPlay() {
    if (!m_play.IsPlaying()) {
        return;
    }
    m_play.StopPlay();
    Log(banal::LogLevel::Info, "play mode stopped");
}

// --- logging ----------------------------------------------------------------

void EditorCommandSurface::Log(banal::LogLevel level, const std::string& message) {
    m_console.Log(level, message);
    switch (level) {
        case banal::LogLevel::Error:
            bs_error(message);
            break;
        case banal::LogLevel::Warn:
            bs_warn(message);
            break;
        case banal::LogLevel::Info:
            bs_info(message);
            break;
        case banal::LogLevel::Debug:
            bs_debug(message);
            break;
    }
}

} // namespace banal::editor
