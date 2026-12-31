#pragma once
// banal/editor/EditorHistory.hpp — the undo/redo stack (spec 10).
//
// Commands are owned here as unique_ptrs. A successful Execute is pushed onto
// the undo stack (and the redo stack is cleared); Undo moves it to the redo
// stack and Redo moves it back. A command that fails Execute is dropped, so the
// stacks only ever hold commands that actually changed the scene.
#include <banal/editor/EditorCommand.hpp>

#include <memory>
#include <vector>

namespace banal::editor {

class EditorHistory {
public:
    // Run a command and, on success, record it for undo (clearing redo). The
    // command's own error is returned so the caller can report it.
    CommandError Push(std::unique_ptr<EditorCommand> command) {
        CommandError error = command->Execute();
        if (error == CommandError::None) {
            m_redo.clear();
            m_undo.push_back(std::move(command));
        }
        return error;
    }

    bool CanUndo() const { return !m_undo.empty(); }
    bool CanRedo() const { return !m_redo.empty(); }
    std::size_t UndoDepth() const { return m_undo.size(); }
    std::size_t RedoDepth() const { return m_redo.size(); }

    // Reverse the last command. Returns CommandError::Unknown when there is
    // nothing to undo; otherwise the command's own undo error (usually None).
    CommandError Undo() {
        if (m_undo.empty()) {
            return CommandError::Unknown;
        }
        std::unique_ptr<EditorCommand>& command = m_undo.back();
        CommandError error = command->Undo();
        if (error == CommandError::None) {
            m_redo.push_back(std::move(command));
            m_undo.pop_back();
        }
        return error;
    }

    // Re-apply the last undone command. Same error semantics as Undo().
    CommandError Redo() {
        if (m_redo.empty()) {
            return CommandError::Unknown;
        }
        std::unique_ptr<EditorCommand>& command = m_redo.back();
        CommandError error = command->Execute();
        if (error == CommandError::None) {
            m_undo.push_back(std::move(command));
            m_redo.pop_back();
        }
        return error;
    }

    void Clear() {
        m_undo.clear();
        m_redo.clear();
    }

private:
    std::vector<std::unique_ptr<EditorCommand>> m_undo;
    std::vector<std::unique_ptr<EditorCommand>> m_redo;
};

} // namespace banal::editor
