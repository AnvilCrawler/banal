// banal/editor/tests/test_editor.cpp — the headless editor command/play-mode
// surface (spec 10 + spec 20). Exercises the command surface end to end:
// typed errors, undo/redo, selection, the hierarchy/inspector/console panel
// models, play mode on a scene copy, and the "nothing fails silently" contract.
#include <banal/editor/Editor.hpp>

#include <banal/core/Logging.hpp>

#include "test_harness.hpp"

#include <string>
#include <algorithm>

using namespace banal;
using namespace banal::editor;
using namespace banal::ecs;

// Build a fresh surface over a new scene. The surface owns the scene, so the
// test never has to manage its lifetime.
static std::unique_ptr<EditorCommandSurface> MakeSurface(const char* name = "TestScene") {
    auto scene = Ref<Scene>::Create(name);
    return std::make_unique<EditorCommandSurface>(scene);
}

// Every CommandError stringifies to a stable kebab-case token, so a failure can
// be reported and matched without leaking an enum value.
BS_TEST_CASE(CommandErrorStringifies) {
    BS_CHECK(std::string(CommandErrorToString(CommandError::None)) == "none");
    BS_CHECK(std::string(CommandErrorToString(CommandError::EntityNotFound)) == "entity-not-found");
    BS_CHECK(std::string(CommandErrorToString(CommandError::ComponentNotFound)) == "component-not-found");
    BS_CHECK(std::string(CommandErrorToString(CommandError::ComponentAlreadyPresent)) ==
             "component-already-present");
    BS_CHECK(std::string(CommandErrorToString(CommandError::InvalidParameter)) == "invalid-parameter");
    BS_CHECK(std::string(CommandErrorToString(CommandError::NotInEditMode)) == "not-in-edit-mode");
    BS_CHECK(std::string(CommandErrorToString(CommandError::AlreadyInPlayMode)) == "already-in-play-mode");
    BS_CHECK(std::string(CommandErrorToString(CommandError::SceneUnavailable)) == "scene-unavailable");
    BS_CHECK(std::string(CommandErrorToString(CommandError::TransactionActive)) == "transaction-active");
    BS_CHECK(std::string(CommandErrorToString(CommandError::TransactionNotActive)) ==
             "transaction-not-active");
    BS_CHECK(std::string(CommandErrorToString(CommandError::TransactionFailed)) == "transaction-failed");
    BS_CHECK(std::string(CommandErrorToString(CommandError::Unknown)) == "unknown");
}

BS_TEST_CASE(CreateEntityUndoRedo) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("Foo") == CommandError::None);
    BS_CHECK(surface->Scene().GetEntityCount() == 1);
    BS_CHECK(surface->Scene().GetEntities()[0].IsValid());

    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Scene().GetEntityCount() == 0);
    BS_CHECK(surface->CanUndo() == false);
    BS_CHECK(surface->CanRedo() == true);

    BS_CHECK(surface->Redo() == CommandError::None);
    BS_CHECK(surface->Scene().GetEntityCount() == 1);
    BS_CHECK(surface->CanUndo() == true);
    BS_CHECK(surface->CanRedo() == false);
}

BS_TEST_CASE(EmptyNameIsInvalidParameter) {
    auto surface = MakeSurface();
    // An empty name is a typed InvalidParameter, not a silent no-op: the scene
    // is unchanged and the error is reported.
    BS_CHECK(surface->CreateEntity("") == CommandError::InvalidParameter);
    BS_CHECK(surface->Scene().GetEntityCount() == 0);
    BS_CHECK(surface->CanUndo() == false);
}

BS_TEST_CASE(DestroyEntityRebuildsSubtree) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("Root") == CommandError::None);
    Entity root = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->CreateEntity("Child") == CommandError::None);
    Entity child = surface->Scene().GetEntities().back();
    BS_CHECK(surface->SetParent(child, root) == CommandError::None);

    BS_CHECK(surface->DestroyEntity(root) == CommandError::None);
    BS_CHECK(surface->Scene().GetEntityCount() == 0);

    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Scene().GetEntityCount() == 2);
    auto ents = surface->Scene().GetEntities();
    Entity newRoot = ents[0];
    Entity newChild = ents[1];
    BS_CHECK(surface->Scene().IsRoot(newRoot));
    BS_CHECK(surface->Scene().GetParent(newChild) == newRoot);
    BS_CHECK(surface->Scene().GetChildren(newRoot)[0] == newChild);
}

BS_TEST_CASE(SetNameUndoRestores) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("Original") == CommandError::None);
    Entity e = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->Scene().GetComponent<Name>(e)->value == "Original");

    BS_CHECK(surface->SetEntityName(e, "Renamed") == CommandError::None);
    BS_CHECK(surface->Scene().GetComponent<Name>(e)->value == "Renamed");

    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Scene().GetComponent<Name>(e)->value == "Original");
}

BS_TEST_CASE(AddRemoveComponentUndo) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    Entity e = surface->Scene().GetEntities()[0];

    BS_CHECK(surface->AddComponent(e, "MeshRenderer") == CommandError::None);
    BS_CHECK(surface->Scene().HasComponentByName(e, "MeshRenderer"));

    BS_CHECK(surface->RemoveComponent(e, "MeshRenderer") == CommandError::None);
    BS_CHECK(surface->Scene().HasComponentByName(e, "MeshRenderer") == false);

    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Scene().HasComponentByName(e, "MeshRenderer"));

    BS_CHECK(surface->Redo() == CommandError::None);
    BS_CHECK(surface->Scene().HasComponentByName(e, "MeshRenderer") == false);
}

BS_TEST_CASE(SetComponentFieldUndoRestores) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    Entity e = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->Scene().GetComponentField(e, "Name", "value").asString() == std::string("E"));

    BS_CHECK(surface->SetComponentFieldValue(e, "Name", "value", Json(std::string("Changed"))) ==
             CommandError::None);
    BS_CHECK(surface->Scene().GetComponentField(e, "Name", "value").asString() ==
             std::string("Changed"));

    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Scene().GetComponentField(e, "Name", "value").asString() == std::string("E"));
}

BS_TEST_CASE(SetParentUndo) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("A") == CommandError::None);
    Entity a = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->CreateEntity("B") == CommandError::None);
    Entity b = surface->Scene().GetEntities().back();

    BS_CHECK(surface->SetParent(b, a) == CommandError::None);
    BS_CHECK(surface->Scene().GetChildren(a)[0] == b);

    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Scene().GetChildren(a).empty());
    BS_CHECK(surface->Scene().IsAlive(b));
}

BS_TEST_CASE(SelfParentIsInvalidParameter) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("A") == CommandError::None);
    Entity a = surface->Scene().GetEntities()[0];
    // A node cannot be its own parent: typed InvalidParameter, no change.
    BS_CHECK(surface->SetParent(a, a) == CommandError::InvalidParameter);
    BS_CHECK(surface->Scene().GetChildren(a).empty());
}

BS_TEST_CASE(UnknownAndDuplicateComponentErrors) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    Entity e = surface->Scene().GetEntities()[0];

    // Unknown component: typed ComponentNotFound.
    BS_CHECK(surface->AddComponent(e, "Nope") == CommandError::ComponentNotFound);
    BS_CHECK(surface->RemoveComponent(e, "Nope") == CommandError::ComponentNotFound);

    // Duplicate component: typed ComponentAlreadyPresent.
    BS_CHECK(surface->AddComponent(e, "MeshRenderer") == CommandError::None);
    BS_CHECK(surface->AddComponent(e, "MeshRenderer") == CommandError::ComponentAlreadyPresent);
}

BS_TEST_CASE(DeadEntityIsEntityNotFound) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    Entity e = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->DestroyEntity(e) == CommandError::None);

    // Operating on a dead entity is a typed EntityNotFound, not a silent no-op.
    BS_CHECK(surface->SetEntityName(e, "X") == CommandError::EntityNotFound);
    BS_CHECK(surface->AddComponent(e, "MeshRenderer") == CommandError::EntityNotFound);
    BS_CHECK(surface->Select(e) == CommandError::EntityNotFound);
}

BS_TEST_CASE(RedoStackClearsOnNewCommand) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->CanRedo() == true);

    // A new command after an undo clears the redo stack.
    BS_CHECK(surface->CreateEntity("F") == CommandError::None);
    BS_CHECK(surface->CanRedo() == false);
    BS_CHECK(surface->CanUndo() == true);
}

// Regression: edit a component field, delete the entity, then undo three
// times. The undo stack holds entity ids valid at record time; undoing a
// command whose entity was destroyed must be a safe no-op (entity liveness
// checked before touching the scene) and the history must not be left with a
// null command slot that crashes the next Undo.
BS_TEST_CASE(UndoAfterEntityDestroyIsSafeNoOp) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    Entity e = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->SetComponentFieldValue(e, "Name", "value", Json(std::string("Edited"))) ==
             CommandError::None);
    BS_CHECK(surface->DestroyEntity(e) == CommandError::None);

    // Undo 1: the destroy is undone (entity comes back).
    BS_CHECK(surface->Undo() == CommandError::None);
    // Undo 2: the field edit's entity is the stale handle; safe no-op.
    BS_CHECK(surface->Undo() == CommandError::None);
    // Undo 3: the create is undone; its stale handle is a safe no-op.
    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->CanUndo() == false);
}

BS_TEST_CASE(EmptyHistoryReturnsUnknown) {
    auto surface = MakeSurface();
    // Undo/Redo on empty history returns Unknown and changes nothing.
    BS_CHECK(surface->Undo() == CommandError::Unknown);
    BS_CHECK(surface->Redo() == CommandError::Unknown);
    BS_CHECK(surface->CanUndo() == false);
    BS_CHECK(surface->CanRedo() == false);
}

BS_TEST_CASE(SelectionSortedAndUndoable) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("A") == CommandError::None);
    Entity a = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->CreateEntity("B") == CommandError::None);
    Entity b = surface->Scene().GetEntities()[1];
    BS_CHECK(surface->CreateEntity("C") == CommandError::None);
    Entity c = surface->Scene().GetEntities()[2];

    // Selection is kept in canonical ascending id order.
    BS_CHECK(surface->Select(c) == CommandError::None);
    BS_CHECK(surface->Select(a) == CommandError::None);
    BS_CHECK(surface->Select(b) == CommandError::None);
    auto selected = surface->Selected();
    BS_CHECK(selected.size() == 3);
    BS_CHECK(selected[0] == a);
    BS_CHECK(selected[1] == b);
    BS_CHECK(selected[2] == c);

    // Deselect is undoable.
    BS_CHECK(surface->Deselect(b) == CommandError::None);
    BS_CHECK(surface->Selected().size() == 2);
    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Selected().size() == 3);
}

BS_TEST_CASE(SelectDeadEntityIsEntityNotFound) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    Entity e = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->DestroyEntity(e) == CommandError::None);
    BS_CHECK(surface->Select(e) == CommandError::EntityNotFound);
}

BS_TEST_CASE(HierarchyPanelReflectsTree) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("Root") == CommandError::None);
    Entity root = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->CreateEntity("Child") == CommandError::None);
    Entity child = surface->Scene().GetEntities().back();
    BS_CHECK(surface->SetParent(child, root) == CommandError::None);

    const auto& hierarchy = surface->Hierarchy();
    BS_CHECK(hierarchy.Roots().size() == 1);
    BS_CHECK(hierarchy.Roots()[0] == root);
    BS_CHECK(hierarchy.Children(root).size() == 1);
    BS_CHECK(hierarchy.Children(root)[0] == child);

    auto flat = hierarchy.FlatTree();
    BS_CHECK(flat.size() == 2);
    BS_CHECK(flat[0].entity == root);
    BS_CHECK(flat[0].depth == 0);
    BS_CHECK(flat[1].entity == child);
    BS_CHECK(flat[1].depth == 1);
}

BS_TEST_CASE(InspectorPanelReportsComponents) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    Entity e = surface->Scene().GetEntities()[0];

    BS_CHECK(surface->Inspector().HasFocus() == false);
    surface->Inspector().Focus(e);
    BS_CHECK(surface->Inspector().HasFocus());
    BS_CHECK(surface->Inspector().Focused() == e);

    auto components = surface->Inspector().ComponentNames();
    BS_CHECK(components.size() >= 2);
    BS_CHECK(std::find(components.begin(), components.end(), "Name") != components.end());
    BS_CHECK(std::find(components.begin(), components.end(), "Transform") != components.end());

    BS_CHECK(surface->AddComponent(e, "MeshRenderer") == CommandError::None);
    components = surface->Inspector().ComponentNames();
    BS_CHECK(std::find(components.begin(), components.end(), "MeshRenderer") != components.end());

    // The focused entity's component fields are readable.
    BS_CHECK(surface->Inspector().FieldValue("Name", "value").isString());
    // A missing component/field reports a null value, not a crash.
    BS_CHECK(surface->Inspector().FieldValue("Nope", "field").isNull());
}

BS_TEST_CASE(ConsolePanelRecordsErrors) {
    auto surface = MakeSurface();
    // A failed command logs an error entry.
    BS_CHECK(surface->CreateEntity("") == CommandError::InvalidParameter);
    BS_CHECK(surface->Console().CountByLevel(LogLevel::Error) == 1);
    BS_CHECK(surface->Console().Size() == 1);

    // A successful command logs an info entry.
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    BS_CHECK(surface->Console().CountByLevel(LogLevel::Info) == 1);
    BS_CHECK(surface->Console().Size() == 2);
}

BS_TEST_CASE(PlayModeRunsOnClone) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    Entity e = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->SetComponentFieldValue(e, "Name", "value", Json(std::string("Before"))) ==
             CommandError::None);

    BS_CHECK(surface->StartPlay() == true);
    BS_CHECK(surface->IsPlaying());
    BS_CHECK(surface->PlayScene().GetEntityCount() == 1);

    // Advancing play frames mutates the clone only.
    surface->PlayFrames(3, 0.016f);
    BS_CHECK(surface->PlayFrameCount() == 3);

    // The edit scene is untouched: play mode ran on a copy.
    BS_CHECK(surface->PlayIsolationIntact());
    BS_CHECK(surface->Scene().GetComponentField(e, "Name", "value").asString() == std::string("Before"));

    surface->StopPlay();
    BS_CHECK(surface->IsPlaying() == false);
}

BS_TEST_CASE(PlayModeCannotStartTwice) {
    auto surface = MakeSurface();
    BS_CHECK(surface->StartPlay() == true);
    // Starting again is a no-op that reports failure.
    BS_CHECK(surface->StartPlay() == false);
    // Stop is idempotent: a second stop is a silent no-op.
    surface->StopPlay();
    surface->StopPlay();
}

BS_TEST_CASE(FailedCommandsNotRecorded) {
    auto surface = MakeSurface();
    // A failed command is not recorded on the undo stack.
    BS_CHECK(surface->CreateEntity("") == CommandError::InvalidParameter);
    BS_CHECK(surface->CanUndo() == false);
    BS_CHECK(surface->CanRedo() == false);
}

BS_TEST_CASE(TransactionUndoesAsOneUnit) {
    auto surface = MakeSurface();
    BS_CHECK(surface->BeginTransaction("Build pair") == CommandError::None);
    BS_CHECK(surface->CreateEntity("A") == CommandError::None);
    BS_CHECK(surface->CreateEntity("B") == CommandError::None);
    BS_CHECK(surface->InTransaction() == true);
    BS_CHECK(surface->CommitTransaction() == CommandError::None);
    BS_CHECK(surface->InTransaction() == false);

    BS_CHECK(surface->Scene().GetEntityCount() == 2);
    BS_CHECK(surface->UndoDepth() == 1);

    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Scene().GetEntityCount() == 0);
    BS_CHECK(surface->CanUndo() == false);

    BS_CHECK(surface->Redo() == CommandError::None);
    BS_CHECK(surface->Scene().GetEntityCount() == 2);
    BS_CHECK(surface->CanRedo() == false);
}

BS_TEST_CASE(FailedCommandRollsBackTransaction) {
    auto surface = MakeSurface();
    BS_CHECK(surface->BeginTransaction("Build") == CommandError::None);
    BS_CHECK(surface->CreateEntity("Valid") == CommandError::None);
    BS_CHECK(surface->CreateEntity("") == CommandError::InvalidParameter);

    BS_CHECK(surface->InTransaction() == false);
    BS_CHECK(surface->Scene().GetEntityCount() == 0);
    BS_CHECK(surface->CanUndo() == false);
    BS_CHECK(surface->CanRedo() == false);
}

BS_TEST_CASE(AbortTransactionDiscardsWork) {
    auto surface = MakeSurface();
    BS_CHECK(surface->BeginTransaction("Temporary") == CommandError::None);
    BS_CHECK(surface->CreateEntity("Discard") == CommandError::None);
    BS_CHECK(surface->AbortTransaction() == CommandError::None);

    BS_CHECK(surface->Scene().GetEntityCount() == 0);
    BS_CHECK(surface->CanUndo() == false);
    BS_CHECK(surface->CanRedo() == false);
}

BS_TEST_CASE(NestedTransactionsCommitIntoParent) {
    auto surface = MakeSurface();
    BS_CHECK(surface->BeginTransaction("Outer") == CommandError::None);
    BS_CHECK(surface->CreateEntity("Root") == CommandError::None);
    BS_CHECK(surface->BeginTransaction("Inner") == CommandError::None);
    BS_CHECK(surface->CreateEntity("Child") == CommandError::None);
    BS_CHECK(surface->CommitTransaction() == CommandError::None);
    BS_CHECK(surface->TransactionDepth() == 1);
    BS_CHECK(surface->CommitTransaction() == CommandError::None);

    BS_CHECK(surface->Scene().GetEntityCount() == 2);
    BS_CHECK(surface->UndoDepth() == 1);
    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Scene().GetEntityCount() == 0);
}

BS_TEST_CASE(HistoryDepthIsBounded) {
    auto surface = MakeSurface();
    surface->SetHistoryLimit(2);
    BS_CHECK(surface->HistoryLimit() == 2);

    for (int i = 0; i < 4; ++i) {
        BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    }
    BS_CHECK(surface->Scene().GetEntityCount() == 4);
    BS_CHECK(surface->UndoDepth() == 2);

    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Undo() == CommandError::None);
    BS_CHECK(surface->Scene().GetEntityCount() == 2);
    BS_CHECK(surface->CanUndo() == false);

    BS_CHECK(surface->RedoDepth() == 2);
    BS_CHECK(surface->CreateEntity("New") == CommandError::None);
    BS_CHECK(surface->RedoDepth() == 0);
}

BS_TEST_CASE(PlayPauseResumeIsolatesFrames) {
    auto surface = MakeSurface();
    BS_CHECK(surface->CreateEntity("E") == CommandError::None);
    Entity editEntity = surface->Scene().GetEntities()[0];
    BS_CHECK(surface->SetComponentFieldValue(editEntity, "Name", "value", Json(std::string("Before"))) ==
             CommandError::None);

    BS_CHECK(surface->StartPlay() == true);
    surface->PlayFrames(2, 0.016f);
    BS_CHECK(surface->PlayFrameCount() == 2);

    BS_CHECK(surface->PausePlay() == true);
    BS_CHECK(surface->IsPlaying() == true);
    BS_CHECK(surface->IsPaused() == true);
    surface->PlayFrames(3, 0.016f);
    BS_CHECK(surface->PlayFrameCount() == 2);

    Entity playEntity = surface->PlayScene().GetEntities()[0];
    BS_CHECK(surface->PlayScene().GetComponentField(playEntity, "Name", "value").asString() ==
             std::string("Before"));
    surface->PlayScene().SetComponentField(playEntity, "Name", "value", Json(std::string("DuringPlay")));
    BS_CHECK(surface->PlayIsolationIntact());

    BS_CHECK(surface->CreateEntity("ShouldBeBlocked") == CommandError::AlreadyInPlayMode);

    BS_CHECK(surface->ResumePlay() == true);
    BS_CHECK(surface->IsPaused() == false);
    surface->PlayFrames(2, 0.016f);
    BS_CHECK(surface->PlayFrameCount() == 4);

    surface->StopPlay();
    BS_CHECK(surface->IsPlaying() == false);
    BS_CHECK(surface->Scene().GetComponentField(editEntity, "Name", "value").asString() ==
             std::string("Before"));
    BS_CHECK(surface->Scene().GetEntityCount() == 1);
}
