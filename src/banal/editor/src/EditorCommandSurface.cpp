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
    const std::string name = command->Name();
    CommandError error = m_history.Push(std::move(command));
    if (error == CommandError::None) {
        // Keep the panels reflecting the edit scene after a successful change.
        m_hierarchy.SetScene(m_scene.get());
        m_inspector.SetScene(m_scene.get());
        Log(banal::LogLevel::Info, std::string("command '") + name + "' succeeded");
    } else {
        // command was moved into history above, so capture its name first.
        Log(banal::LogLevel::Error, std::string("command '") + name + "' failed: " +
                                    CommandErrorToString(error));
    }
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
        m_hierarchy.SetScene(m_scene.get());
        m_inspector.SetScene(m_scene.get());
    }
    return error;
}

CommandError EditorCommandSurface::Redo() {
    CommandError error = m_history.Redo();
    if (error == CommandError::None) {
        m_hierarchy.SetScene(m_scene.get());
        m_inspector.SetScene(m_scene.get());
    }
    return error;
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
    bool started = m_play.StartPlay(m_scene);
    if (started) {
        Log(banal::LogLevel::Info, "play mode started");
    }
    return started;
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
