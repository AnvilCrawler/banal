#pragma once
// banal/editor/EditorHistory.hpp — the bounded undo/redo stack (spec 10).
//
// Commands are owned here as unique_ptrs. A successful Execute is pushed onto
// the undo stack (and the redo stack is cleared); Undo moves it to the redo
// stack and Redo moves it back. A command that fails Execute is dropped, so the
// stacks only ever hold commands that actually changed the scene. History depth
// is bounded to keep long editor sessions from retaining unbounded scene state.
#include <banal/editor/EditorCommand.hpp>

#include <cstddef>
#include <memory>
#include <vector>

namespace banal::editor {

class EditorHistory {
public:
    static constexpr std::size_t DefaultMaxDepth = 128;

    explicit EditorHistory(std::size_t maxDepth = DefaultMaxDepth) : m_maxDepth(maxDepth) {}

    // Run a command and, on success, record it for undo (clearing redo). The
    // command's own error is returned so the caller can report it.
    CommandError Push(std::unique_ptr<EditorCommand> command) {
        if (!command) {
            return CommandError::InvalidParameter;
        }
        CommandError error = command->Execute();
        if (error == CommandError::None) {
            Record(std::move(command));
        }
        return error;
    }

    // Record a command whose side effects have already run, e.g. the composite
    // produced by committing a transaction. This deliberately does not execute
    // it again.
    CommandError RecordExecuted(std::unique_ptr<EditorCommand> command) {
        if (!command) {
            return CommandError::InvalidParameter;
        }
        Record(std::move(command));
        return CommandError::None;
    }

    bool CanUndo() const { return !m_undo.empty(); }
    bool CanRedo() const { return !m_redo.empty(); }
    std::size_t UndoDepth() const { return m_undo.size(); }
    std::size_t RedoDepth() const { return m_redo.size(); }
    std::size_t MaxDepth() const { return m_maxDepth; }

    void SetMaxDepth(std::size_t maxDepth) {
        m_maxDepth = maxDepth;
        Trim(m_undo);
        Trim(m_redo);
    }

    // Reverse the last command. Returns CommandError::Unknown when there is
    // nothing to undo; otherwise the command's own undo error (usually None).
    CommandError Undo() {
        if (m_undo.empty()) {
            return CommandError::Unknown;
        }
        std::unique_ptr<EditorCommand> command = std::move(m_undo.back());
        CommandError error = command->Undo();
        if (error == CommandError::None) {
            m_undo.pop_back();
            m_redo.push_back(std::move(command));
            Trim(m_redo);
            ApplyIdentityRemaps(m_redo.back().get());
        } else {
            // Restore the command: dropping it would leave a null slot in the
            // stack and the next Undo would dereference it.
            m_undo.push_back(std::move(command));
        }
        return error;
    }

    // Re-apply the last undone command. Same error semantics as Undo().
    CommandError Redo() {
        if (m_redo.empty()) {
            return CommandError::Unknown;
        }
        std::unique_ptr<EditorCommand> command = std::move(m_redo.back());
        CommandError error = command->Execute();
        if (error == CommandError::None) {
            m_redo.pop_back();
            m_undo.push_back(std::move(command));
            Trim(m_undo);
            ApplyIdentityRemaps(m_undo.back().get());
        } else {
            m_redo.push_back(std::move(command));
        }
        return error;
    }

    void Clear() {
        m_undo.clear();
        m_redo.clear();
    }

private:
    // After a successful Undo/Redo, drain any entity-identity remaps the run
    // command recorded (reviving an entity gives it a new handle) and rewrite
    // the recorded handles on every command in both stacks. Without this,
    // commands — above all the original create — would operate on a dead
    // handle and undo could leave the revived entity in the scene forever.
    void ApplyIdentityRemaps(EditorCommand* command) {
        ecs::Entity from;
        ecs::Entity to;
        while (command->TakeIdentityRemap(&from, &to)) {
            for (std::unique_ptr<EditorCommand>& other : m_undo) {
                other->RemapEntity(from, to);
            }
            for (std::unique_ptr<EditorCommand>& other : m_redo) {
                other->RemapEntity(from, to);
            }
        }
    }

    void Record(std::unique_ptr<EditorCommand> command) {
        m_redo.clear();
        m_undo.push_back(std::move(command));
        Trim(m_undo);
    }

    void Trim(std::vector<std::unique_ptr<EditorCommand>>& stack) {
        while (stack.size() > m_maxDepth) {
            stack.erase(stack.begin());
        }
    }

    std::vector<std::unique_ptr<EditorCommand>> m_undo;
    std::vector<std::unique_ptr<EditorCommand>> m_redo;
    std::size_t m_maxDepth = DefaultMaxDepth;
};

} // namespace banal::editor
