#pragma once
// banal/editor/EditorCommand.hpp — the undoable command abstraction (spec 10).
//
// Every mutation the editor makes is an EditorCommand: it captures everything
// it needs to reverse itself, so Execute() and Undo() are pure and replayable.
// That replayability is exactly what undo/redo relies on and what the tests
// assert on. A command reports its outcome through Error() rather than returning
// void and failing silently, so the command surface can answer every action and
// nothing fails quietly (spec 20 "nothing fails silently").
//
// The concrete commands live in this header because they are thin wrappers over
// the Scene API; the type-erased base and the error string live in the .cpp so
// the error->string table is defined once.
#include <banal/core/Base.hpp>
#include <banal/core/Json.hpp>
#include <banal/ecs/ECS.hpp>

#include <banal/editor/EditorSelection.hpp>

#include <deque>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace banal::editor {

// The typed outcome of a command. Reporting the specific reason (rather than a
// bare bool or nothing) is what lets the surface surface the failure to the
// console panel and to tests instead of swallowing it.
enum class CommandError {
    None = 0,          // the command succeeded
    EntityNotFound,    // the target entity is not alive
    ComponentNotFound, // the component is unknown or not attached
    ComponentAlreadyPresent,
    InvalidParameter,  // a parameter was invalid (empty name, self-parent, ...)
    NotInEditMode,     // an edit was attempted while in play mode
    AlreadyInPlayMode,
    SceneUnavailable,  // there is no scene to operate on
    TransactionActive,      // an operation conflicts with an open transaction
    TransactionNotActive,   // a transaction-only operation had no transaction
    TransactionFailed,      // a transaction could not commit or roll back
    Unknown,           // the command failed for an unclassified reason
};

// Stable, lowercase-ish name for a command error, for logs and tests.
const char* CommandErrorToString(CommandError error);

// Base class for every undoable editor mutation. Concrete commands capture their
// "before" state in their constructor (or at the start of Execute) and restore
// it in Undo(); the scene and selection they touch are owned by the command
// surface and outlive every command, so raw references are safe.
class EditorCommand {
public:
    virtual ~EditorCommand() = default;

    // Human-readable name (shown in the undo history / console).
    virtual const char* Name() const = 0;
    // A sentence describing what the command did, for the console log.
    virtual std::string Description() const { return Name(); }

    // Run the command. Returns CommandError::None on success; on failure the
    // command is left untouched and is NOT recorded on the undo stack.
    virtual CommandError Execute() = 0;
    // Reverse a successful Execute(). Returns CommandError::None on success.
    virtual CommandError Undo() = 0;

    CommandError Error() const { return m_error; }
    bool Succeeded() const { return m_error == CommandError::None; }

    // --- Entity identity remap ------------------------------------------------
    // Undoing a destroy (or redoing a create) revives the entity under a NEW
    // handle. Every other command that recorded the old handle would silently
    // operate on a dead one — worst of all, undoing the original create then
    // misses the revived entity and leaves it in the scene. The command that
    // performs the revival records the (from, to) pairs via
    // RecordIdentityRemap(); EditorHistory drains them and calls RemapEntity on
    // every command on both stacks so all recorded handles stay current.
    // The queue holds many pairs because one command can revive a whole
    // subtree (round 4 review: a single slot let the child's pair overwrite
    // the parent's, so the parent's create step kept a dead handle).
    virtual void RemapEntity(ecs::Entity from, ecs::Entity to) { (void)from; (void)to; }
    virtual bool TakeIdentityRemap(ecs::Entity* outFrom, ecs::Entity* outTo) {
        if (m_identityRemaps.empty()) {
            return false;
        }
        *outFrom = m_identityRemaps.front().first;
        *outTo = m_identityRemaps.front().second;
        m_identityRemaps.pop_front();
        return true;
    }

protected:
    void SetError(CommandError error) { m_error = error; }
    void RecordIdentityRemap(ecs::Entity from, ecs::Entity to) {
        m_identityRemaps.emplace_back(from, to);
    }
    CommandError m_error = CommandError::None;

private:
    std::deque<std::pair<ecs::Entity, ecs::Entity>> m_identityRemaps;
};

// ===========================================================================
// Composite / transaction command
// ===========================================================================

// Runs a group of commands as one undoable unit. If one child fails, the group
// rolls back every child it already executed and the group records no error
// state that can later be undone.
class CompositeCommand : public EditorCommand {
public:
    CompositeCommand(std::string name, std::vector<std::unique_ptr<EditorCommand>> commands)
        : m_name(std::move(name)), m_commands(std::move(commands)) {}

    const char* Name() const override { return m_name.c_str(); }
    std::string Description() const override {
        return m_name + " (" + std::to_string(m_commands.size()) + " commands)";
    }

    CommandError Execute() override {
        while (m_executed < m_commands.size()) {
            EditorCommand& command = *m_commands[m_executed];
            CommandError error = command.Execute();
            if (error != CommandError::None) {
                return FailWithRollback(error);
            }
            ++m_executed;
        }
        SetError(CommandError::None);
        return CommandError::None;
    }

    CommandError Undo() override {
        while (m_executed > 0) {
            EditorCommand& command = *m_commands[m_executed - 1];
            CommandError error = command.Undo();
            if (error != CommandError::None) {
                SetError(error);
                return error;
            }
            --m_executed;
        }
        SetError(CommandError::None);
        return CommandError::None;
    }

    // Used by transaction commit: child commands have already executed, so the
    // composite starts in their completed state without re-running side effects.
    void MarkCommandsExecuted() { m_executed = m_commands.size(); }
    std::size_t CommandCount() const { return m_commands.size(); }
    std::size_t ExecutedCommandCount() const { return m_executed; }

    // A composite forwards handle remaps to its children, and reports any
    // pending child remap (one per call; the history drains them in a loop).
    void RemapEntity(ecs::Entity from, ecs::Entity to) override {
        for (const std::unique_ptr<EditorCommand>& command : m_commands) {
            command->RemapEntity(from, to);
        }
    }
    bool TakeIdentityRemap(ecs::Entity* outFrom, ecs::Entity* outTo) override {
        for (const std::unique_ptr<EditorCommand>& command : m_commands) {
            if (command->TakeIdentityRemap(outFrom, outTo)) {
                return true;
            }
        }
        return false;
    }

private:
    CommandError FailWithRollback(CommandError originalError) {
        CommandError rollbackError = CommandError::None;
        while (m_executed > 0) {
            EditorCommand& command = *m_commands[m_executed - 1];
            CommandError error = command.Undo();
            if (error != CommandError::None && rollbackError == CommandError::None) {
                rollbackError = error;
            }
            --m_executed;
        }
        SetError(rollbackError == CommandError::None ? originalError : rollbackError);
        return m_error;
    }

    std::string m_name;
    std::vector<std::unique_ptr<EditorCommand>> m_commands;
    std::size_t m_executed = 0;
};

// ===========================================================================
// Concrete commands
// ===========================================================================

// Create a new root or child entity. Undo destroys it immediately.
class CreateEntityCommand : public EditorCommand {
public:
    CreateEntityCommand(ecs::Scene& scene, std::string name)
        : m_scene(scene), m_name(std::move(name)) {}

    const char* Name() const override { return "CreateEntity"; }
    std::string Description() const override { return "Create entity '" + m_name + "'"; }

    CommandError Execute() override {
        if (m_name.empty()) {
            SetError(CommandError::InvalidParameter);
            return m_error;
        }
        const ecs::Entity previous = m_entity;
        m_entity = m_scene.CreateEntity(m_name);
        if (!m_entity.IsValid()) {
            SetError(CommandError::Unknown);
            return m_error;
        }
        // On redo this recreates the entity under a fresh handle; every command
        // that recorded the old handle must learn the new one.
        if (previous.IsValid() && !(m_entity == previous)) {
            RecordIdentityRemap(previous, m_entity);
        }
        return m_error;
    }

    CommandError Undo() override {
        if (!m_entity.IsValid()) {
            SetError(CommandError::Unknown);
            return m_error;
        }
        m_scene.DestroyEntityImmediate(m_entity);
        // m_entity keeps the (now dead) handle on purpose: a later redo
        // announces the replacement handle through RecordIdentityRemap.
        return m_error;
    }

    void RemapEntity(ecs::Entity from, ecs::Entity to) override {
        if (m_entity == from) {
            m_entity = to;
        }
    }

private:
    ecs::Scene& m_scene;
    std::string m_name;
    ecs::Entity m_entity;
};

// Destroy an entity (and its subtree). Undo rebuilds the subtree from the
// serialized node captured before the destroy, re-parented under the captured
// parent.
class DestroyEntityCommand : public EditorCommand {
public:
    DestroyEntityCommand(ecs::Scene& scene, ecs::Entity entity) : m_scene(scene), m_entity(entity) {
        if (m_scene.IsAlive(m_entity)) {
            m_parent = m_scene.GetParent(m_entity);
            m_node = ecs::SceneSerializer::BuildNode(m_scene, m_entity);
        }
    }

    const char* Name() const override { return "DestroyEntity"; }
    std::string Description() const override { return "Destroy entity"; }

    CommandError Execute() override {
        if (!m_scene.IsAlive(m_entity)) {
            SetError(CommandError::EntityNotFound);
            return m_error;
        }
        // Snapshot the whole subtree's handles before they die: the undo
        // revives every one of them under a new handle.
        m_oldHandles.clear();
        CollectSubtree(m_entity, m_oldHandles);
        m_scene.DestroyEntityImmediate(m_entity);
        return m_error;
    }

    CommandError Undo() override {
        if (m_scene.IsAlive(m_entity)) {
            SetError(CommandError::Unknown);
            return m_error;
        }
        ecs::Entity recreated = ecs::SceneSerializer::ApplyNode(m_scene, m_node, m_parent, nullptr);
        if (!recreated.IsValid()) {
            SetError(CommandError::Unknown);
            return m_error;
        }
        m_entity = recreated;
        // Every revived entity carries a new handle; anyone still holding a
        // destroyed one (the create commands of the subtree, field edits on
        // any member, ...) has to be redirected or undo/redo silently
        // operates on dead handles. Round 4 review: only the ROOT was
        // remapped, so commands touching a CHILD kept its dead handle -
        // undoing the child's create "succeeded" while doing nothing and
        // the revived child stayed in the scene forever.
        // ApplyNode restores children in serialization (insertion) order, so
        // two preorder walks line the entities up pairwise.
        std::vector<ecs::Entity> revived;
        CollectSubtree(recreated, revived);
        const size_t paired = m_oldHandles.size() < revived.size() ? m_oldHandles.size()
                                                                   : revived.size();
        for (size_t i = 0; i < paired; ++i) {
            if (!(m_oldHandles[i] == revived[i])) {
                RecordIdentityRemap(m_oldHandles[i], revived[i]);
            }
        }
        return m_error;
    }

    void RemapEntity(ecs::Entity from, ecs::Entity to) override {
        if (m_entity == from) {
            m_entity = to;
        }
        if (m_parent == from) {
            m_parent = to;
        }
    }

private:
    // Preorder: root first, then each child subtree in insertion order -
    // matching how the serializer walks the hierarchy.
    void CollectSubtree(ecs::Entity entity, std::vector<ecs::Entity>& out) const {
        out.push_back(entity);
        for (ecs::Entity child : m_scene.GetChildren(entity)) {
            CollectSubtree(child, out);
        }
    }

    ecs::Scene& m_scene;
    ecs::Entity m_entity;
    ecs::Entity m_parent;
    banal::Json m_node;
    std::vector<ecs::Entity> m_oldHandles;
};

// Rename an entity (its Name component). Undo restores the previous name.
class SetNameCommand : public EditorCommand {
public:
    SetNameCommand(ecs::Scene& scene, ecs::Entity entity, std::string name)
        : m_scene(scene), m_entity(entity), m_newName(std::move(name)) {
        if (ecs::Name* nameComponent = m_scene.GetComponent<ecs::Name>(m_entity)) {
            m_oldName = nameComponent->value;
        }
    }

    const char* Name() const override { return "SetName"; }
    std::string Description() const override {
        return "Rename entity to '" + m_newName + "'";
    }

    CommandError Execute() override {
        if (!m_scene.IsAlive(m_entity)) {
            SetError(CommandError::EntityNotFound);
            return m_error;
        }
        if (ecs::Name* nameComponent = m_scene.GetComponent<ecs::Name>(m_entity)) {
            nameComponent->value = m_newName;
        } else {
            m_scene.AddComponent<ecs::Name>(m_entity, ecs::Name{m_newName});
        }
        return m_error;
    }

    CommandError Undo() override {
        if (ecs::Name* nameComponent = m_scene.GetComponent<ecs::Name>(m_entity)) {
            nameComponent->value = m_oldName;
        }
        return m_error;
    }

    void RemapEntity(ecs::Entity from, ecs::Entity to) override {
        if (m_entity == from) {
            m_entity = to;
        }
    }

private:
    ecs::Scene& m_scene;
    ecs::Entity m_entity;
    std::string m_newName;
    std::string m_oldName;
};

// Attach a component (by reflection name) to an entity. Undo removes it.
class AddComponentCommand : public EditorCommand {
public:
    AddComponentCommand(ecs::Scene& scene, ecs::Entity entity, std::string componentName)
        : m_scene(scene), m_entity(entity), m_componentName(std::move(componentName)) {}

    const char* Name() const override { return "AddComponent"; }
    std::string Description() const override {
        return "Add component '" + m_componentName + "'";
    }

    CommandError Execute() override {
        if (!m_scene.IsAlive(m_entity)) {
            SetError(CommandError::EntityNotFound);
            return m_error;
        }
        if (m_scene.HasComponentByName(m_entity, m_componentName)) {
            SetError(CommandError::ComponentAlreadyPresent);
            return m_error;
        }
        if (!m_scene.AddComponentByName(m_entity, m_componentName)) {
            SetError(CommandError::ComponentNotFound);
            return m_error;
        }
        return m_error;
    }

    CommandError Undo() override {
        m_scene.RemoveComponentByName(m_entity, m_componentName);
        return m_error;
    }

    void RemapEntity(ecs::Entity from, ecs::Entity to) override {
        if (m_entity == from) {
            m_entity = to;
        }
    }

private:
    ecs::Scene& m_scene;
    ecs::Entity m_entity;
    std::string m_componentName;
};

// Remove a component from an entity. Undo re-attaches it from the serialized
// value captured before the removal.
class RemoveComponentCommand : public EditorCommand {
public:
    RemoveComponentCommand(ecs::Scene& scene, ecs::Entity entity, std::string componentName)
        : m_scene(scene), m_entity(entity), m_componentName(std::move(componentName)) {
        if (m_scene.IsAlive(m_entity) && m_scene.HasComponentByName(m_entity, m_componentName)) {
            m_serialized = m_scene.SerializeComponent(m_entity, m_componentName);
        }
    }

    const char* Name() const override { return "RemoveComponent"; }
    std::string Description() const override {
        return "Remove component '" + m_componentName + "'";
    }

    CommandError Execute() override {
        if (!m_scene.IsAlive(m_entity)) {
            SetError(CommandError::EntityNotFound);
            return m_error;
        }
        if (!m_scene.HasComponentByName(m_entity, m_componentName)) {
            SetError(CommandError::ComponentNotFound);
            return m_error;
        }
        m_scene.RemoveComponentByName(m_entity, m_componentName);
        return m_error;
    }

    CommandError Undo() override {
        if (m_scene.HasComponentByName(m_entity, m_componentName)) {
            SetError(CommandError::ComponentAlreadyPresent);
            return m_error;
        }
        if (!m_scene.AddComponentFromJson(m_entity, m_componentName, m_serialized)) {
            SetError(CommandError::Unknown);
            return m_error;
        }
        return m_error;
    }

    void RemapEntity(ecs::Entity from, ecs::Entity to) override {
        if (m_entity == from) {
            m_entity = to;
        }
    }

private:
    ecs::Scene& m_scene;
    ecs::Entity m_entity;
    std::string m_componentName;
    banal::Json m_serialized;
};

// Write one field of one component. Undo restores the previous field value.
class SetComponentFieldCommand : public EditorCommand {
public:
    SetComponentFieldCommand(ecs::Scene& scene, ecs::Entity entity, std::string componentName,
                             std::string fieldName, banal::Json value)
        : m_scene(scene), m_entity(entity), m_componentName(std::move(componentName)),
          m_fieldName(std::move(fieldName)), m_newValue(std::move(value)) {
        if (m_scene.IsAlive(m_entity) && m_scene.HasComponentByName(m_entity, m_componentName)) {
            m_oldValue = m_scene.GetComponentField(m_entity, m_componentName, m_fieldName);
        }
    }

    const char* Name() const override { return "SetComponentField"; }
    std::string Description() const override {
        return "Set " + m_componentName + "." + m_fieldName;
    }

    CommandError Execute() override {
        if (!m_scene.IsAlive(m_entity)) {
            SetError(CommandError::EntityNotFound);
            return m_error;
        }
        if (!m_scene.HasComponentByName(m_entity, m_componentName)) {
            SetError(CommandError::ComponentNotFound);
            return m_error;
        }
        if (!m_scene.SetComponentField(m_entity, m_componentName, m_fieldName, m_newValue)) {
            SetError(CommandError::InvalidParameter);
            return m_error;
        }
        return m_error;
    }

    CommandError Undo() override {
        // The entity may have been destroyed after this command was recorded;
        // undoing against a dead handle is a safe no-op, not an error.
        if (!m_scene.IsAlive(m_entity)) {
            return m_error;
        }
        if (!m_scene.SetComponentField(m_entity, m_componentName, m_fieldName, m_oldValue)) {
            SetError(CommandError::Unknown);
            return m_error;
        }
        return m_error;
    }

    void RemapEntity(ecs::Entity from, ecs::Entity to) override {
        if (m_entity == from) {
            m_entity = to;
        }
    }

private:
    ecs::Scene& m_scene;
    ecs::Entity m_entity;
    std::string m_componentName;
    std::string m_fieldName;
    banal::Json m_newValue;
    banal::Json m_oldValue;
};

// Reparent an entity. Undo restores the previous parent (root when it was a
// root).
class SetParentCommand : public EditorCommand {
public:
    SetParentCommand(ecs::Scene& scene, ecs::Entity child, ecs::Entity parent)
        : m_scene(scene), m_child(child), m_newParent(parent) {
        m_oldParent = m_scene.GetParent(m_child);
    }

    const char* Name() const override { return "SetParent"; }
    std::string Description() const override { return "Reparent entity"; }

    CommandError Execute() override {
        if (!m_scene.IsAlive(m_child)) {
            SetError(CommandError::EntityNotFound);
            return m_error;
        }
        if (m_newParent.IsValid() && !m_scene.IsAlive(m_newParent)) {
            SetError(CommandError::EntityNotFound);
            return m_error;
        }
        if (m_newParent == m_child) {
            SetError(CommandError::InvalidParameter);
            return m_error;
        }
        m_scene.SetParent(m_child, m_newParent);
        return m_error;
    }

    CommandError Undo() override {
        m_scene.SetParent(m_child, m_oldParent);
        return m_error;
    }

    void RemapEntity(ecs::Entity from, ecs::Entity to) override {
        if (m_child == from) {
            m_child = to;
        }
        if (m_newParent == from) {
            m_newParent = to;
        }
        if (m_oldParent == from) {
            m_oldParent = to;
        }
    }

private:
    ecs::Scene& m_scene;
    ecs::Entity m_child;
    ecs::Entity m_newParent;
    ecs::Entity m_oldParent;
};

// ===========================================================================
// Selection commands (operate on the selection, not the scene)
// ===========================================================================

// Add an entity to the selection. Undo removes it.
class SelectEntityCommand : public EditorCommand {
public:
    SelectEntityCommand(EditorSelection& selection, ecs::Entity entity)
        : m_selection(selection), m_entity(entity) {}

    const char* Name() const override { return "SelectEntity"; }
    std::string Description() const override { return "Select entity"; }

    CommandError Execute() override {
        m_selection.Select(m_entity);
        return m_error;
    }

    CommandError Undo() override {
        m_selection.Deselect(m_entity);
        return m_error;
    }

    void RemapEntity(ecs::Entity from, ecs::Entity to) override {
        if (m_entity == from) {
            m_entity = to;
        }
    }

private:
    EditorSelection& m_selection;
    ecs::Entity m_entity;
};

// Remove an entity from the selection. Undo re-adds it.
class DeselectEntityCommand : public EditorCommand {
public:
    DeselectEntityCommand(EditorSelection& selection, ecs::Entity entity)
        : m_selection(selection), m_entity(entity) {}

    const char* Name() const override { return "DeselectEntity"; }
    std::string Description() const override { return "Deselect entity"; }

    CommandError Execute() override {
        m_selection.Deselect(m_entity);
        return m_error;
    }

    CommandError Undo() override {
        m_selection.Select(m_entity);
        return m_error;
    }

    void RemapEntity(ecs::Entity from, ecs::Entity to) override {
        if (m_entity == from) {
            m_entity = to;
        }
    }

private:
    EditorSelection& m_selection;
    ecs::Entity m_entity;
};

} // namespace banal::editor
