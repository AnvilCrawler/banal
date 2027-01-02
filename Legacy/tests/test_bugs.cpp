#include <banal/ecs/Scene.hpp>
#include <banal/ecs/SceneSerializer.hpp>
#include <banal/ecs/Components.hpp>
#include <banal/physics/PhysicsSystem.hpp>
#include <banal/editor/EditorCommandSurface.hpp>
#include <banal/core/Json.hpp>
#include <banal/core/Transform.hpp>
#include "test_harness.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

BS_TEST_CASE(PhysicsGravityAccuracy) {
    banal::ecs::Scene scene;
    auto entity = scene.CreateEntity("box");
    scene.AddComponent<banal::ecs::Transform>(entity) = {{0.0f, 10.0f, 0.0f}, {0.0f,0.0f,0.0f,1.0f}, {1.0f,1.0f,1.0f}};
    auto& rb = scene.AddComponent<banal::ecs::RigidBody>(entity);
    rb.mass = 1.0f;
    rb.bodyType = banal::ecs::BodyType::Dynamic;
    rb.linearDamping = 1.0f;
    rb.angularDamping = 8.0f;
    auto& col = scene.AddComponent<banal::ecs::Collider>(entity);
    col.shape = banal::ecs::ColliderShape::Box;
    col.size = {1.0f,1.0f,1.0f};
    col.center = {0.0f,0.0f,0.0f};

    banal::PhysicsSystem physics;
    for (int i=0; i<60; ++i) {
        physics.Update(scene, 1.0f/60.0f);
    }
    const auto* tf = scene.GetComponent<banal::ecs::Transform>(entity);
    BS_CHECK(tf != nullptr);
    BS_CHECK(tf->position.y > 4.7f);
    BS_CHECK(tf->position.y < 5.1f);
}

BS_TEST_CASE(ScenePartialVectorWrite) {
    banal::ecs::Scene scene;
    auto e = scene.CreateEntity("entity");
    scene.AddComponent<banal::ecs::Transform>(e) = {{1.0f,2.0f,3.0f}, {0.0f,0.0f,0.0f,1.0f}, {1.0f,1.0f,1.0f}};
    scene.SetComponentField(e, "Transform", "position.x", banal::Json(9.0f));
    const auto* tf = scene.GetComponent<banal::ecs::Transform>(e);
    BS_CHECK(tf != nullptr);
    BS_CHECK_EQ(tf->position.x, 9.0f);
    BS_CHECK_EQ(tf->position.y, 2.0f);
    BS_CHECK_EQ(tf->position.z, 3.0f);
}

BS_TEST_CASE(SceneRenamePersistence) {
    banal::ecs::Scene scene("MyScene");
    scene.SetName("MyNewName");
    std::string json = banal::ecs::SceneSerializer::SaveToString(scene);
    auto loaded = banal::ecs::SceneSerializer::LoadFromString(json, nullptr);
    BS_CHECK(loaded != nullptr);
    BS_CHECK_EQ(loaded->GetName(), std::string("MyNewName"));
}

BS_TEST_CASE(EditorUndoCrashFix) {
    auto scene = banal::Ref<banal::ecs::Scene>::Create("Test");
    banal::editor::EditorCommandSurface surface(scene);
    banal::ecs::Scene& sc = *scene;
    auto err = surface.CreateEntity("Enemy");
    BS_CHECK(err == banal::editor::CommandError::None);
    banal::ecs::Entity enemy = sc.GetEntities()[0];
    BS_CHECK(sc.IsAlive(enemy));
    err = surface.SetComponentFieldValue(enemy, "Transform", "position", banal::Json({{"x",0.0f},{"y",0.0f},{"z",0.0f}}));
    BS_CHECK(err == banal::editor::CommandError::None);
    err = surface.DestroyEntity(enemy);
    BS_CHECK(err == banal::editor::CommandError::None);
    BS_CHECK(!sc.IsAlive(enemy));
    for (int i=0; i<3; ++i) {
        err = surface.Undo();
        BS_CHECK(err == banal::editor::CommandError::None);
    }
    // Undoing the create must destroy the entity that undoing the destroy
    // revived -- even though the revival gave it a new handle. A survivor
    // here is the leftover-entity bug.
    BS_CHECK_EQ(sc.GetEntities().size(), 0u);
    // Full redo replays in chronological order (create, edit, destroy) and
    // every recorded handle must be current: back to an empty scene.
    for (int i=0; i<3; ++i) {
        err = surface.Redo();
        BS_CHECK(err == banal::editor::CommandError::None);
        if (i == 0) {
            // Just the create replayed: exactly the new entity exists.
            BS_CHECK_EQ(sc.GetEntities().size(), 1u);
        }
    }
    BS_CHECK_EQ(sc.GetEntities().size(), 0u);
}

BS_TEST_CASE(UndoOfChildCreateAfterParentRevivalIsEmptyScene) {
    // External review round 4: after deleting a parent and restoring it, the
    // child's create step reported success while doing nothing - only the
    // parent's handle was remapped after the revival, so everything still
    // referencing the child held a dead handle. Undoing the whole history
    // left the revived child in the scene.
    auto scene = banal::Ref<banal::ecs::Scene>::Create("Test");
    banal::editor::EditorCommandSurface surface(scene);
    banal::ecs::Scene& sc = *scene;
    auto err = surface.CreateEntity("Parent");
    BS_CHECK(err == banal::editor::CommandError::None);
    banal::ecs::Entity parent = sc.GetEntities()[0];
    err = surface.CreateEntity("Child");
    BS_CHECK(err == banal::editor::CommandError::None);
    banal::ecs::Entity child = sc.GetEntities()[1];
    err = surface.SetParent(child, parent);
    BS_CHECK(err == banal::editor::CommandError::None);
    err = surface.DestroyEntity(parent);
    BS_CHECK(err == banal::editor::CommandError::None);
    BS_CHECK(!sc.IsAlive(parent));
    BS_CHECK(!sc.IsAlive(child));

    // Undo the destroy: parent and child return under fresh handles.
    err = surface.Undo();
    BS_CHECK(err == banal::editor::CommandError::None);
    BS_CHECK_EQ(sc.GetEntities().size(), 2u);

    // Undo the child's parent edit, then the child's create: the child must
    // actually leave the scene, not just report success.
    err = surface.Undo();
    BS_CHECK(err == banal::editor::CommandError::None);
    err = surface.Undo();
    BS_CHECK(err == banal::editor::CommandError::None);
    BS_CHECK_EQ(sc.GetEntities().size(), 1u);
    // Undo the parent's create: scene fully empty.
    err = surface.Undo();
    BS_CHECK(err == banal::editor::CommandError::None);
    BS_CHECK_EQ(sc.GetEntities().size(), 0u);
}
BS_TEST_CASE(NonFiniteWordsAsEntityNamesSurviveSaveLoad) {
    // The non-finite JSON tokens ("inf", "-inf", "nan") must not eat entity
    // names: a string stays a string. Regression for the fix that moved the
    // token restoration from the parser to Json::asFloat.
    banal::ecs::Scene scene("Tokens");
    scene.CreateEntity("inf");
    scene.CreateEntity("-inf");
    scene.CreateEntity("nan");
    const std::string json = banal::ecs::SceneSerializer::SaveToString(scene);
    const auto loaded = banal::ecs::SceneSerializer::LoadFromString(json, nullptr);
    BS_CHECK(loaded != nullptr);
    const auto entities = loaded->GetEntities();
    BS_CHECK_EQ(entities.size(), static_cast<std::size_t>(3));
    std::vector<std::string> names;
    for (const auto& e : entities) names.push_back(loaded->GetComponent<banal::ecs::Name>(e)->value);
    BS_CHECK(std::find(names.begin(), names.end(), "inf") != names.end());
    BS_CHECK(std::find(names.begin(), names.end(), "-inf") != names.end());
    BS_CHECK(std::find(names.begin(), names.end(), "nan") != names.end());
}

BS_TEST_CASE(NonFiniteFloatFieldsStillRoundTrip) {
    // While strings stay strings, component float fields holding the quoted
    // non-finite tokens must still deserialize to real infinity/NaN.
    const banal::Json parsed = banal::Json::parse(R"({"position":{"x":"inf","y":"-inf","z":"nan"}})");
    banal::Transform tf{};
    const banal::TypeReflection* refl = ::g_reflected<banal::Transform>;
    BS_CHECK(refl != nullptr);
    ::banal::DeserializeInto(&tf, *refl, parsed);
    BS_CHECK(std::isinf(tf.position.x)); BS_CHECK(tf.position.x > 0.0f);
    BS_CHECK(std::isinf(tf.position.y)); BS_CHECK(tf.position.y < 0.0f);
    BS_CHECK(std::isnan(tf.position.z));
}

