// banal/editor/src/EditorCommand.cpp — the command error string table.
#include <banal/editor/EditorCommand.hpp>

namespace banal::editor {

const char* CommandErrorToString(CommandError error) {
    switch (error) {
        case CommandError::None:            return "none";
        case CommandError::EntityNotFound:  return "entity-not-found";
        case CommandError::ComponentNotFound: return "component-not-found";
        case CommandError::ComponentAlreadyPresent: return "component-already-present";
        case CommandError::InvalidParameter: return "invalid-parameter";
        case CommandError::NotInEditMode:   return "not-in-edit-mode";
        case CommandError::AlreadyInPlayMode: return "already-in-play-mode";
        case CommandError::SceneUnavailable: return "scene-unavailable";
        case CommandError::TransactionActive: return "transaction-active";
        case CommandError::TransactionNotActive: return "transaction-not-active";
        case CommandError::TransactionFailed: return "transaction-failed";
        case CommandError::Unknown:         return "unknown";
    }
    return "unknown";
}

} // namespace banal::editor
