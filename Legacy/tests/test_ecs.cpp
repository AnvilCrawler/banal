// tests/test_ecs.cpp — spec 05 acceptance: entities, components (25), hierarchy,
// deterministic update order, scene save/load round-trip and prefabs.
#include "test_harness.hpp"

#include <banal/ecs/ECS.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

using namespace banal;
using namespace banal::ecs;

namespace {

// A system that only records that it ran, so tests can assert on order.
class OrderSystem : public System {
public:
    OrderSystem(const char* name, i32 priority, std::vector<std::string>* log)
        : m_name(name), m_priority(priority), m_log(log) {}

    const char* GetName() const override { return m_name; }
    i32 GetPriority() const override { return m_priority; }
    void Update(Scene& /*scene*/, f32 /*deltaTime*/) override { m_log->push_back(m_name); }

private:
    const char* m_name;
    i32 m_priority;
    std::vector<std::string>* m_log;
};

// Moves every entity with a Transform and a Velocity-like RigidBody: proves the
// typed component API is writable from a system.
class DriftSystem : public System {
public:
    const char* GetName() const override { return "Drift"; }
    i32 GetPriority() const override { return SystemPriority::Gameplay; }
    void Update(Scene& scene, f32 deltaTime) override {
        scene.ForEach<Transform, MeshRenderer>([&](Entity, Transform& transform, MeshRenderer&) {
            transform.position = transform.position + Vec3{deltaTime, 0.0f, 0.0f};
        });
        scene.InvalidateWorldTransforms();
    }
};

// Counts entities so a test can prove deferred destroy does not run mid-iteration.
class CounterSystem : public System {
public:
    const char* GetName() const override { return "Counter"; }
    void Update(Scene& scene, f32 /*deltaTime*/) override {
        Count = 0;
        scene.ForEach<Transform>([&](Entity, Transform&) { ++Count; });
    }
    int Count = 0;
};

bool NearlyEqual(f32 a, f32 b, f32 epsilon = 1e-4f) { return std::fabs(a - b) < epsilon; }

bool TransformNearlyEqual(const Transform& a, const Transform& b) {
    return NearlyEqual(a.position.x, b.position.x) && NearlyEqual(a.position.y, b.position.y) &&
           NearlyEqual(a.position.z, b.position.z) && NearlyEqual(a.rotation.x, b.rotation.x) &&
           NearlyEqual(a.rotation.y, b.rotation.y) && NearlyEqual(a.rotation.z, b.rotation.z) &&
           NearlyEqual(a.rotation.w, b.rotation.w) && NearlyEqual(a.scale.x, b.scale.x) &&
           NearlyEqual(a.scale.y, b.scale.y) && NearlyEqual(a.scale.z, b.scale.z);
}

std::filesystem::path TempDir(const char* name) {
    std::filesystem::path dir =
        std::filesystem::temp_directory_path() / (std::string("banal_ecs_") + name);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

const char* kPrefabJson = R"({
  "format": "banal.prefab",
  "version": 1,
  "name": "Torch",
  "assetPath": "assets/props/torch.banalprefab",
  "root": {
    "components": {
      "Name": { "value": "Torch" },
      "Transform": { "position": {"x":0,"y":1,"z":0}, "rotation": {"x":0,"y":0,"z":0,"w":1},
                     "scale": {"x":1,"y":1,"z":1} },
      "MeshRenderer": { "meshUuid": "mesh-torch", "materialUuid": "mat-wood",
                        "castShadow": true, "receiveShadow": true, "visible": true,
                        "sortingOrder": 0 },
      "PointLight": { "color": {"r":1,"g":0.6,"b":0.2,"a":1}, "intensity": 2.0, "range": 6.0,
                      "shadowType": 0, "shadowMapSize": 1024, "shadowBias": 0.005,
                      "affectsScene": true }
    },
    "children": [
      { "components": { "Name": { "value": "Flame" },
                        "Transform": { "position": {"x":0,"y":1.5,"z":0},
                                       "rotation": {"x":0,"y":0,"z":0,"w":1},
                                       "scale": {"x":1,"y":1,"z":1} },
                        "AudioSource": { "soundUuid": "sfx-fire", "volume": 0.5, "pitch": 1.0,
                                         "loop": true, "playOnAwake": true, "minDistance": 1,
                                         "maxDistance": 20, "dopplerFactor": 0,
                                         "groupName": "ambience" } },
        "children": [] }
    ]
  }
})";

} // namespace

// ---------------------------------------------------------------------------
// component set
// ---------------------------------------------------------------------------

BS_TEST_CASE(ComponentRegistryHasTheSpecList) {
    ComponentRegistry& registry = ComponentRegistry::Get();
    BS_CHECK_EQ(registry.GetCount(), kExpectedComponentCount);
    BS_CHECK_EQ(kExpectedComponentCount, static_cast<std::size_t>(25));

    // Every one of the 25 must be reflectable and addressable by name.
    const std::vector<std::string> names = registry.GetNames();
    BS_CHECK_EQ(names.size(), kExpectedComponentCount);
    for (const std::string& name : names) {
        const ComponentDescriptor* descriptor = registry.Find(name);
        BS_CHECK(descriptor != nullptr);
        if (descriptor == nullptr) {
            continue;
        }
        BS_CHECK_EQ(descriptor->name, name);
        BS_CHECK(descriptor->reflection != nullptr);
        BS_CHECK(descriptor->reflection() != nullptr);
        BS_CHECK(descriptor->attachDefault != nullptr);
        BS_CHECK(descriptor->has != nullptr);
        BS_CHECK(descriptor->sizeOf() > 0);
    }

    // Spot-check the ones the other layers address by string.
    for (const char* name : {"Transform", "Name", "Active", "PrefabInstance", "Camera",
                             "MeshRenderer", "RigidBody", "Collider", "AudioSource",
                             "ScriptComponent", "ScriptVariables"}) {
        BS_CHECK(registry.Find(name) != nullptr);
    }
    BS_CHECK(registry.Find("NoSuchComponent") == nullptr);
}

BS_TEST_CASE(ComponentsRoundTripThroughReflection) {
    Scene scene("RoundTrip");
    const Entity entity = scene.CreateEntity("Test");

    BS_CHECK(scene.AddComponentByName(entity, "Camera"));
    BS_CHECK(scene.HasComponentByName(entity, "Camera"));

    // Fields come back as JSON of the right kinds, which is what the inspector,
    // the RPC schema and Lua all read (spec 03: one registry).
    const Json camera = scene.SerializeComponent(entity, "Camera");
    BS_CHECK(camera.isObject());
    BS_CHECK(camera["projection"].isInt());
    BS_CHECK(camera["fieldOfViewDegrees"].isNumber());
    BS_CHECK(camera["clearColor"].isObject());
    BS_CHECK(camera["clearColor"]["r"].isNumber());
    BS_CHECK(camera["clearDepth"].isBool());
    BS_CHECK(camera["priority"].isInt());

    // Nested value types and enums survive a write through the field API.
    BS_CHECK(scene.SetComponentField(entity, "Camera", "projection", Json(static_cast<i64>(1))));
    BS_CHECK_EQ(scene.GetComponentField(entity, "Camera", "projection").asInt(), 1);
    BS_CHECK(scene.SetComponentField(
        entity, "Camera", "clearColor",
        Json(Json::parse(R"({"r":0.5,"g":0.25,"b":0.125,"a":1})"))));
    BS_CHECK(NearlyEqual(scene.GetComponentField(entity, "Camera", "clearColor")["g"].asFloat(),
                         0.25f));
    BS_CHECK(!scene.SetComponentField(entity, "Camera", "notAField", Json(1.0)));
    BS_CHECK(!scene.SetComponentField(entity, "Nope", "field", Json(1.0)));

    // Attached-component listing is sorted, so two runs produce the same order.
    const std::vector<std::string> attached = scene.GetComponentNames(entity);
    BS_CHECK(std::find(attached.begin(), attached.end(), "Camera") != attached.end());
    BS_CHECK(std::is_sorted(attached.begin(), attached.end()));

    scene.RemoveComponentByName(entity, "Camera");
    BS_CHECK(!scene.HasComponentByName(entity, "Camera"));
}

BS_TEST_CASE(TypedComponentAccess) {
    Scene scene("Typed");
    const Entity entity = scene.CreateEntity("Prop");

    MeshRenderer& renderer = scene.AddComponent<MeshRenderer>(entity);
    renderer.meshUuid = "mesh-1";
    renderer.sortingOrder = 3;
    BS_CHECK_EQ(scene.GetComponent<MeshRenderer>(entity)->meshUuid, std::string("mesh-1"));
    BS_CHECK_EQ(scene.GetComponent<MeshRenderer>(entity)->sortingOrder, 3);

    // Adding the same component again returns the stored one, it does not reset.
    MeshRenderer& again = scene.AddComponent<MeshRenderer>(entity);
    BS_CHECK_EQ(again.meshUuid, std::string("mesh-1"));

    const Entity other = scene.CreateEntity("Other");
    BS_CHECK(scene.GetComponent<MeshRenderer>(other) == nullptr);
    BS_CHECK(!scene.HasComponent<MeshRenderer>(other));
    scene.RemoveComponent<MeshRenderer>(entity);
    BS_CHECK(scene.GetComponent<MeshRenderer>(entity) == nullptr);
    // Removing twice must not assert or crash.
    scene.RemoveComponent<MeshRenderer>(entity);

    // Adding by JSON applies the values, which is the scene-load path.
    BS_CHECK(scene.AddComponentFromJson(
        other, "Collider", Json::parse(R"({"shape":1,"radius":2.5,"isTrigger":true})")));
    const Collider* collider = scene.GetComponent<Collider>(other);
    BS_CHECK(collider != nullptr);
    if (collider != nullptr) {
        BS_CHECK_EQ(static_cast<i32>(collider->shape), 1);
        BS_CHECK(NearlyEqual(collider->radius, 2.5f));
        BS_CHECK(collider->isTrigger);
    }
    BS_CHECK(!scene.AddComponentFromJson(other, "NotAComponent", Json(std::map<std::string, Json>{})));
}

// ---------------------------------------------------------------------------
// entities
// ---------------------------------------------------------------------------

BS_TEST_CASE(EntityCreateAndDestroy) {
    Scene scene("Entities");
    const Entity first = scene.CreateEntity("First");
    const Entity second = scene.CreateEntity("Second");
    BS_CHECK(first.IsValid());
    BS_CHECK(second.IsValid());
    BS_CHECK(first != second);
    BS_CHECK(scene.IsAlive(first));
    BS_CHECK_EQ(scene.GetEntityCount(), static_cast<std::size_t>(2));

    // Every entity starts with Name, Transform and Active (spec 05).
    BS_CHECK(scene.HasComponentByName(first, "Name"));
    BS_CHECK(scene.HasComponentByName(first, "Transform"));
    BS_CHECK(scene.HasComponentByName(first, "Active"));
    BS_CHECK_EQ(scene.GetComponentField(first, "Name", "value").asString(), std::string("First"));

    scene.DestroyEntity(first);
    // Deferred: still alive until the flush, so destroying mid-iteration is safe.
    BS_CHECK(scene.IsAlive(first));
    BS_CHECK_EQ(scene.GetPendingDestroyCount(), static_cast<std::size_t>(1));
    scene.FlushDeferred();
    BS_CHECK(!scene.IsAlive(first));
    BS_CHECK(scene.IsAlive(second));
    BS_CHECK(scene.GetComponent<Active>(first) == nullptr);
    BS_CHECK_EQ(scene.GetEntityCount(), static_cast<std::size_t>(1));

    // Destroying twice, and destroying an invalid handle, are no-ops.
    scene.DestroyEntity(second);
    scene.FlushDeferred();
    scene.DestroyEntity(second);
    scene.DestroyEntityImmediate(Entity());
    scene.FlushDeferred();
    BS_CHECK_EQ(scene.GetEntityCount(), static_cast<std::size_t>(0));
    BS_CHECK(!Entity().IsValid());
    BS_CHECK_EQ(Entity().GetId(), Entity::kNullId);
}

BS_TEST_CASE(EntityHandlesDoNotAliasRecycledIds) {
    Scene scene("Recycle");
    const Entity doomed = scene.CreateEntity("Doomed");
    scene.AddComponent<MeshRenderer>(doomed).meshUuid = "old";
    scene.DestroyEntityImmediate(doomed);
    const Entity born = scene.CreateEntity("Born");

    // EnTT recycles identifiers, so the handle is likely numerically equal; the
    // version bits must make the old handle dead rather than aliasing the new one.
    if (born.GetId() == doomed.GetId()) {
        BS_CHECK(!scene.IsAlive(doomed));
        BS_CHECK(scene.IsAlive(born));
        BS_CHECK(scene.GetComponent<MeshRenderer>(born) == nullptr);
    } else {
        BS_CHECK(born != doomed);
    }
}

BS_TEST_CASE(DestructionTakesTheSubtree) {
    Scene scene("Subtree");
    const Entity root = scene.CreateEntity("Root");
    const Entity child = scene.CreateEntity("Child");
    const Entity grandChild = scene.CreateEntity("GrandChild");
    const Entity sibling = scene.CreateEntity("Sibling");
    scene.SetParent(child, root);
    scene.SetParent(grandChild, child);

    BS_CHECK_EQ(scene.GetEntityCount(), static_cast<std::size_t>(4));
    scene.DestroyEntityImmediate(root);
    BS_CHECK(!scene.IsAlive(child));
    BS_CHECK(!scene.IsAlive(grandChild));
    BS_CHECK(scene.IsAlive(sibling));
    BS_CHECK_EQ(scene.GetEntityCount(), static_cast<std::size_t>(1));
    BS_CHECK(scene.GetRoots().size() == 1);
}

// ---------------------------------------------------------------------------
// hierarchy + world transforms
// ---------------------------------------------------------------------------

BS_TEST_CASE(HierarchyAndWorldTransforms) {
    Scene scene("Hierarchy");
    const Entity parent = scene.CreateEntity("Parent");
    const Entity child = scene.CreateEntity("Child");
    const Entity grandChild = scene.CreateEntity("GrandChild");

    scene.SetParent(child, parent);
    scene.SetParent(grandChild, child);
    BS_CHECK(scene.GetParent(child) == parent);
    BS_CHECK_EQ(scene.GetChildren(parent).size(), static_cast<std::size_t>(1));
    BS_CHECK_EQ(scene.GetChildren(parent)[0], child);
    BS_CHECK(scene.IsRoot(parent));
    BS_CHECK(!scene.IsRoot(child));
    BS_CHECK(scene.IsDescendantOf(grandChild, parent));
    BS_CHECK(!scene.IsDescendantOf(parent, grandChild));

    // Child order is insertion order, everywhere (hierarchy panel, update, save).
    const Entity c2 = scene.CreateEntity("C2");
    const Entity c1 = scene.CreateEntity("C1");
    scene.SetParent(c1, parent);
    scene.SetParent(c2, parent);
    const std::vector<Entity> children = scene.GetChildren(parent);
    BS_CHECK_EQ(children.size(), static_cast<std::size_t>(3));
    BS_CHECK(children[0] == child);
    BS_CHECK(children[1] == c1);
    BS_CHECK(children[2] == c2);

    Transform parentLocal{};
    parentLocal.position = Vec3{10.0f, 0.0f, 0.0f};
    parentLocal.scale = Vec3{2.0f, 2.0f, 2.0f};
    scene.SetLocalTransform(parent, parentLocal);

    Transform childLocal{};
    childLocal.position = Vec3{0.0f, 3.0f, 0.0f};
    scene.SetLocalTransform(child, childLocal);
    scene.SetLocalTransform(grandChild, Transform{});

    // A parent scale scales the child offset; world = parent ∘ local.
    const Transform childWorld = scene.GetWorldTransform(child);
    BS_CHECK(NearlyEqual(childWorld.position.x, 10.0f));
    BS_CHECK(NearlyEqual(childWorld.position.y, 6.0f));
    BS_CHECK(NearlyEqual(childWorld.scale.x, 2.0f));
    BS_CHECK(TransformNearlyEqual(scene.GetWorldTransform(grandChild), childWorld));

    // Rotation composes down the chain: parent 90° about Z, child 90° about Z
    // puts a (1,0,0) offset at (0,1,0) rotated twice → (-1,0,0).
    Transform rotated{};
    rotated.rotation = QuaternionNormalize(QuaternionFromAxisAngle(Vec3{0, 0, 1}, kPi * 0.5f));
    scene.SetLocalTransform(parent, rotated);
    scene.SetLocalTransform(child, rotated);
    const Transform world = scene.GetWorldTransform(grandChild);
    BS_CHECK(NearlyEqual(world.rotation.z, 1.0f));
    BS_CHECK(NearlyEqual(world.rotation.w, 0.0f));

    // Cycles are refused while the chain is intact: parent ← child ← grandChild.
    scene.SetParent(parent, grandChild);
    BS_CHECK(scene.GetParent(parent) != grandChild);
    scene.SetParent(parent, parent); // self-parent
    BS_CHECK(scene.IsRoot(parent));

    // Reparenting detaches from the old parent and resets the world transform.
    scene.SetParent(child, Entity());
    BS_CHECK(scene.IsRoot(child));
    BS_CHECK(NearlyEqual(scene.GetWorldTransform(child).position.x, 0.0f));
}

BS_TEST_CASE(WorldTransformCachesInvalidateOnEdit) {
    Scene scene("Cache");
    const Entity entity = scene.CreateEntity("Moving");
    BS_CHECK(NearlyEqual(scene.GetWorldTransform(entity).position.x, 0.0f));
    Transform local{};
    local.position = Vec3{4.0f, 0.0f, 0.0f};
    scene.SetLocalTransform(entity, local);
    BS_CHECK(NearlyEqual(scene.GetWorldTransform(entity).position.x, 4.0f));

    // Writing through a raw pointer (what the physics sync does, spec 07) needs
    // an explicit invalidation.
    Transform* raw = scene.GetComponent<Transform>(entity);
    BS_CHECK(raw != nullptr);
    raw->position = raw->position + Vec3{1.0f, 0.0f, 0.0f};
    BS_CHECK(NearlyEqual(scene.GetWorldTransform(entity).position.x, 4.0f));
    scene.InvalidateWorldTransforms();
    BS_CHECK(NearlyEqual(scene.GetWorldTransform(entity).position.x, 5.0f));
}

// ---------------------------------------------------------------------------
// determinism
// ---------------------------------------------------------------------------

BS_TEST_CASE(SystemOrderIsPriorityThenAddition) {
    Scene scene("Systems");
    std::vector<std::string> log;
    scene.AddSystem<OrderSystem>("Late", 100, &log);
    scene.AddSystem<OrderSystem>("First", -1000, &log);
    scene.AddSystem<OrderSystem>("MiddleZeroA", 0, &log);
    scene.AddSystem<OrderSystem>("MiddleZeroB", 0, &log);

    const std::vector<std::string> expectedOrder = {"First", "MiddleZeroA", "MiddleZeroB", "Late"};
    BS_CHECK(scene.GetSystemOrder() == expectedOrder);
    scene.Update(1.0f / 60.0f);
    BS_CHECK(log == expectedOrder);

    // Two scenes built the same way run the same order — the frame is
    // reproducible, which is what replays and lockstep need.
    Scene other("Systems");
    std::vector<std::string> otherLog;
    other.AddSystem<OrderSystem>("Late", 100, &otherLog);
    other.AddSystem<OrderSystem>("First", -1000, &otherLog);
    other.AddSystem<OrderSystem>("MiddleZeroA", 0, &otherLog);
    other.AddSystem<OrderSystem>("MiddleZeroB", 0, &otherLog);
    other.Update(1.0f / 60.0f);
    BS_CHECK(otherLog == expectedOrder);
    BS_CHECK_EQ(other.GetSystemCount(), static_cast<std::size_t>(4));
}

BS_TEST_CASE(ForEachOrderIsStableAcrossRuns) {
    std::vector<u32> firstRun;
    std::vector<u32> secondRun;

    for (int pass = 0; pass < 2; ++pass) {
        Scene scene("Stable");
        std::vector<Entity> created;
        for (int index = 0; index < 12; ++index) {
            created.push_back(scene.CreateEntity("E" + std::to_string(index)));
            scene.AddComponent<MeshRenderer>(created.back()).sortingOrder = index;
        }
        // Churn: destroying entities must not change the order of the rest.
        scene.DestroyEntityImmediate(created[3]);
        scene.DestroyEntityImmediate(created[7]);

        std::vector<u32>& out = pass == 0 ? firstRun : secondRun;
        scene.ForEach<MeshRenderer>(
            [&](Entity entity, MeshRenderer&) { out.push_back(entity.GetId()); });

        BS_CHECK_EQ(out.size(), static_cast<std::size_t>(10));
        BS_CHECK(std::is_sorted(out.begin(), out.end()));
        BS_CHECK(std::adjacent_find(out.begin(), out.end()) == out.end()); // no duplicates
    }
    BS_CHECK(firstRun == secondRun);
}

BS_TEST_CASE(ForEachSkipsEntitiesEmptiedDuringIteration) {
    Scene scene("Mutate");
    std::vector<Entity> entities;
    for (int index = 0; index < 6; ++index) {
        entities.push_back(scene.CreateEntity("E" + std::to_string(index)));
        scene.AddComponent<MeshRenderer>(entities.back());
    }

    int visited = 0;
    scene.ForEach<MeshRenderer>([&](Entity entity, MeshRenderer&) {
        ++visited;
        // Destroying and removing components from inside the loop must not
        // dereference freed storage; the loop just skips what is gone.
        scene.RemoveComponent<MeshRenderer>(entity);
        if (entities[1] == entity) {
            scene.DestroyEntity(entities[2]);
        }
    });
    BS_CHECK_EQ(visited, 6); // the snapshot was taken up front
    scene.FlushDeferred();
    BS_CHECK(!scene.IsAlive(entities[2]));

    int remaining = 0;
    scene.ForEach<MeshRenderer>([&](Entity, MeshRenderer&) { ++remaining; });
    BS_CHECK_EQ(remaining, 0);
}

BS_TEST_CASE(SystemUpdateRunsTransformPropagationAndDefersDestroy) {
    Scene scene("Frame");
    scene.AddSystem<DriftSystem>();
    const Entity renderer = scene.CreateEntity("Drifting");
    Transform drift{};
    drift.position = Vec3{1.0f, 2.0f, 3.0f};
    scene.AddComponent<Transform>(renderer, drift);
    scene.AddComponent<MeshRenderer>(renderer);
    const Entity doomed = scene.CreateEntity("Doomed");

    CounterSystem& counter = scene.AddSystem<CounterSystem>();
    scene.Update(0.5f);

    // The drift system (priority 0, added first) ran before the counter, so the
    // half-second step is already applied and visible.
    BS_CHECK(NearlyEqual(scene.GetWorldTransform(renderer).position.x, 1.5f));
    BS_CHECK_EQ(counter.Count, static_cast<i32>(scene.GetEntityCount()));

    // A system that destroys an entity sees it alive in its own frame only.
    scene.DestroyEntity(doomed);
    BS_CHECK(scene.IsAlive(doomed));
    scene.Update(0.5f);
    BS_CHECK(!scene.IsAlive(doomed));
    BS_CHECK_EQ(scene.GetFrameCount(), static_cast<u64>(2));
}

// ---------------------------------------------------------------------------
// scene file
// ---------------------------------------------------------------------------

// Regression: renaming a scene must survive save + reload. The save format
// persists the scene name through SceneSettings.name, so SetName has to keep
// both in sync or the reloaded scene reverts to the old name.
BS_TEST_CASE(SceneRenameSurvivesSaveLoad) {
    Scene scene("OldName");
    scene.SetName("NewName");
    const std::string saved = SceneSerializer::SaveToString(scene);
    std::string error;
    Ref<Scene> loaded = SceneSerializer::LoadFromString(saved, &error);
    BS_CHECK(loaded != nullptr);
    if (loaded == nullptr) {
        std::printf("    load error: %s\n", error.c_str());
        return;
    }
    BS_CHECK_EQ(loaded->GetName(), std::string("NewName"));
}

// Regression: writing one field of a component (e.g. only x of a position)
// must preserve the untouched fields. The reflected-type path used to
// deserialize into a fresh temporary and assign the whole struct, zeroing
// every field the JSON did not mention.
BS_TEST_CASE(PartialComponentFieldWritePreservesSiblings) {
    Scene scene;
    const Entity entity = scene.CreateEntity("E");
    scene.AddComponent<Transform>(entity);
    BS_CHECK(scene.SetComponentField(entity, "Transform", "position",
                                     Json(std::map<std::string, Json>{{"x", Json(1.0)}, {"y", Json(2.0)}, {"z", Json(3.0)}})));
    const auto* tf = scene.GetComponent<Transform>(entity);
    BS_CHECK(tf != nullptr);
    BS_CHECK(tf->position.x == 1.0f);
    BS_CHECK(tf->position.y == 2.0f);
    BS_CHECK(tf->position.z == 3.0f);

    // Now write only x: y and z must keep their values.
    BS_CHECK(scene.SetComponentField(entity, "Transform", "position",
                                     Json(std::map<std::string, Json>{{"x", Json(5.0)}})));
    BS_CHECK(tf->position.x == 5.0f);
    BS_CHECK(tf->position.y == 2.0f);
    BS_CHECK(tf->position.z == 3.0f);
}

// Regression: a scene holding a non-finite float and a name with quotes and
// backslashes must survive save -> load. Non-finite values are serialized as
// quoted string tokens ("inf"/"-inf"/"nan") and restored on parse; strings
// and keys are JSON-escaped on dump.
BS_TEST_CASE(SceneRoundTripsNonFiniteAndQuotedNames) {
    Scene scene;
    const Entity entity = scene.CreateEntity("Weird \"Name\" \\ Backslash");
    scene.AddComponent<Transform>(entity);
    const f64 inf = std::numeric_limits<f64>::infinity();
    BS_CHECK(scene.SetComponentField(entity, "Transform", "position",
                                     Json(std::map<std::string, Json>{{"x", Json(inf)}, {"y", Json(2.0)}, {"z", Json(3.0)}})));

    const std::string saved = SceneSerializer::SaveToString(scene);
    std::string error;
    Ref<Scene> loaded = SceneSerializer::LoadFromString(saved, &error);
    BS_CHECK(loaded != nullptr);
    if (loaded == nullptr) {
        std::printf("    load error: %s\n", error.c_str());
        return;
    }
    Entity loadedEntity;
    for (const Entity candidate : loaded->GetEntities()) {
        if (loaded->GetComponentField(candidate, "Name", "value").asString() ==
            std::string("Weird \"Name\" \\ Backslash")) {
            loadedEntity = candidate;
        }
    }
    BS_CHECK(loadedEntity.IsValid());
    const auto* tf = loaded->GetComponent<Transform>(loadedEntity);
    BS_CHECK(tf != nullptr);
    if (tf == nullptr) {
        return;
    }
    BS_CHECK(std::isinf(tf->position.x));
    BS_CHECK(tf->position.x > 0.0f);
    BS_CHECK(tf->position.y == 2.0f);
    BS_CHECK(tf->position.z == 3.0f);
}

BS_TEST_CASE(SceneSaveLoadRoundTrip) {
    Scene scene("Levels/Test");
    scene.GetSettings().gravity = Vec3{0.0f, -3.7f, 0.0f};
    scene.GetSettings().ambientColor = Color{0.1f, 0.2f, 0.3f, 1.0f};
    scene.GetSettings().fixedTimestep = 1.0f / 30.0f;
    scene.GetSettings().fogEnabled = true;
    scene.GetSettings().fogDensity = 0.02f;

    const Entity sun = scene.CreateEntity("Sun");
    scene.AddComponent<DirectionalLight>(sun).intensity = 3.25f;
    scene.AddComponent<Name>(scene.CreateEntity("IgnoreMeAlreadyHasOne"));

    const Entity camera = scene.CreateEntity("MainCamera");
    scene.AddComponent<Camera>(camera).farPlane = 250.0f;
    Transform cameraTransform{};
    cameraTransform.position = Vec3{0.0f, 1.7f, -4.0f};
    cameraTransform.rotation = QuaternionNormalize(QuaternionFromAxisAngle(Vec3{1, 0, 0}, 0.3f));
    scene.SetLocalTransform(camera, cameraTransform);

    const Entity level = scene.CreateEntity("Level");
    const Entity floor = scene.CreateEntity("Floor");
    const Entity crate = scene.CreateEntity("Crate");
    scene.SetParent(floor, level);
    scene.SetParent(crate, level);
    scene.AddComponent<Collider>(crate).shape = ColliderShape::Sphere;
    scene.AddComponent<AudioGroup>(floor).name = "world";
    scene.AddComponent<ScriptVariables>(crate).variablesJson = R"({"health":3})";
    scene.SetComponentField(crate, "Name", "value", Json(std::string("Crated")));

    const std::string saved = SceneSerializer::SaveToString(scene);
    BS_CHECK(saved.find("\"format\":\"banal.scene\"") != std::string::npos);
    BS_CHECK(saved.find("\"version\":1") != std::string::npos);
    BS_CHECK(saved.find("\"Crated\"") != std::string::npos);
    BS_CHECK(saved.find("\"children\"") != std::string::npos);

    std::string error;
    Ref<Scene> loaded = SceneSerializer::LoadFromString(saved, &error);
    BS_CHECK(loaded != nullptr);
    if (loaded == nullptr) {
        std::printf("    load error: %s\n", error.c_str());
        return;
    }
    BS_CHECK_EQ(loaded->GetName(), std::string("Levels/Test"));
    BS_CHECK_EQ(loaded->GetEntityCount(), scene.GetEntityCount());
    BS_CHECK(NearlyEqual(loaded->GetSettings().gravity.y, -3.7f));
    BS_CHECK(NearlyEqual(loaded->GetSettings().ambientColor.g, 0.2f));
    BS_CHECK(NearlyEqual(loaded->GetSettings().fixedTimestep, 1.0f / 30.0f));
    BS_CHECK(loaded->GetSettings().fogEnabled);
    BS_CHECK(NearlyEqual(loaded->GetSettings().fogDensity, 0.02f));

    // Hierarchy, component values and world transforms all come back.
    // Sun, IgnoreMeAlreadyHasOne, MainCamera and Level are the roots; Floor and
    // Crated hang off Level.
    BS_CHECK_EQ(loaded->GetRoots().size(), static_cast<std::size_t>(4));
    Entity loadedLevel;
    Entity loadedCrate;
    for (const Entity entity : loaded->GetEntities()) {
        const std::string name = loaded->GetComponentField(entity, "Name", "value").asString();
        if (name == "Level") {
            loadedLevel = entity;
        }
        if (name == "Crated") {
            loadedCrate = entity;
        }
    }
    BS_CHECK(loadedLevel.IsValid());
    BS_CHECK(loadedCrate.IsValid());
    BS_CHECK_EQ(loaded->GetChildren(loadedLevel).size(), static_cast<std::size_t>(2));
    BS_CHECK_EQ(loaded->GetComponentField(loadedCrate, "Collider", "shape").asInt(),
                static_cast<i64>(static_cast<i32>(ColliderShape::Sphere)));
    BS_CHECK(NearlyEqual(loaded->GetComponentField(loadedCrate, "ScriptVariables", "variablesJson")
                             .asString() == R"({"health":3})"
                             ? 1.0f
                             : 0.0f,
                         1.0f));
    BS_CHECK(TransformNearlyEqual(loaded->GetWorldTransform(loadedCrate),
                                  scene.GetWorldTransform(crate)));

    // Determinism: a loaded scene saves byte-identically, so load → save → load
    // reproduces both the file and the simulation order.
    // Determinism: a loaded scene saves byte-identically, so load -> save -> load
    // reproduces both the file and the simulation order.
    BS_CHECK_EQ(SceneSerializer::SaveToString(*loaded), saved);

    // The file is human-editable: reordering entities is allowed, unknown
    // component names are skipped rather than fatal.
    Json tampered = Json::parse(saved);
    tampered["entities"][0]["components"]["TotallyUnknown"] = Json(std::map<std::string, Json>{});
    Ref<Scene> tolerant = SceneSerializer::LoadFromString(tampered.dump(), &error);
    BS_CHECK(tolerant != nullptr);

    // A scene with an entity added after loading also round-trips.
    loaded->CreateEntity("Late");
    const std::string again = SceneSerializer::SaveToString(*loaded);
    Ref<Scene> reloaded = SceneSerializer::LoadFromString(again, &error);
    BS_CHECK(reloaded != nullptr);
    BS_CHECK_EQ(SceneSerializer::SaveToString(*reloaded), again);
}

BS_TEST_CASE(SceneFileRejectsBadDocuments) {
    std::string error;
    BS_CHECK(SceneSerializer::LoadFromString("{not json", &error) == nullptr);
    BS_CHECK(!error.empty());
    error.clear();
    BS_CHECK(SceneSerializer::LoadFromString(R"({"format":"other","version":1,"entities":[]})",
                                            &error) == nullptr);
    BS_CHECK(error.find("banal.scene") != std::string::npos);
    BS_CHECK(SceneSerializer::LoadFromString(
                 R"({"format":"banal.scene","version":99,"entities":[]})", &error) == nullptr);
    BS_CHECK(error.find("newer") != std::string::npos);
    BS_CHECK(SceneSerializer::LoadFromString(R"({"format":"banal.scene","version":1})", &error) ==
             nullptr);

    // An unversioned prototype document migrates instead of failing.
    Json legacy = Json::parse(R"({"entities":[{"components":{"Name":{"value":"Old"}},"children":[]}],"settings":{}})");
    BS_CHECK(SceneSerializer::UpgradeDocument(legacy, &error));
    Ref<Scene> migrated = SceneSerializer::LoadFromString(legacy.dump(), &error);
    BS_CHECK(migrated != nullptr);
    if (migrated != nullptr) {
        BS_CHECK_EQ(migrated->GetEntityCount(), static_cast<std::size_t>(1));
    }
}

BS_TEST_CASE(SceneFilesRoundTripThroughDisk) {
    const std::filesystem::path dir = TempDir("disk");
    const std::filesystem::path path = dir / "level.banalscene";

    Scene scene("Disk");
    const Entity root = scene.CreateEntity("Root");
    scene.AddComponent<PointLight>(root).range = 42.0f;
    scene.SetParent(scene.CreateEntity("Child"), root);

    std::string error;
    BS_CHECK(SceneSerializer::SaveToFile(scene, path.string(), &error));
    BS_CHECK(std::filesystem::exists(path));

    Ref<Scene> loaded = SceneSerializer::LoadFromFile(path.string(), &error);
    BS_CHECK(loaded != nullptr);
    if (loaded != nullptr) {
        BS_CHECK_EQ(SceneSerializer::SaveToString(*loaded), SceneSerializer::SaveToString(scene));
        BS_CHECK(NearlyEqual(loaded->GetComponentField(loaded->GetEntities()[0], "PointLight",
                                                       "range")
                                 .asFloat(),
                             42.0f));
    }

    // Play mode clones through the serializer (spec 10); systems are engine code
    // and are deliberately not carried over.
    scene.AddSystem<DriftSystem>();
    Ref<Scene> copy = SceneSerializer::Clone(scene);
    BS_CHECK(copy != nullptr);
    if (copy != nullptr) {
        BS_CHECK_EQ(copy->GetEntityCount(), scene.GetEntityCount());
        BS_CHECK_EQ(copy->GetSystemCount(), static_cast<std::size_t>(0));
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// ---------------------------------------------------------------------------
// prefabs
// ---------------------------------------------------------------------------

BS_TEST_CASE(PrefabAssetParsesAndCaptures) {
    std::string error;
    Ref<Prefab> prefab = Prefab::Parse(kPrefabJson, "assets/props/torch.banalprefab", &error);
    BS_CHECK(prefab != nullptr);
    if (prefab == nullptr) {
        std::printf("    prefab parse error: %s\n", error.c_str());
        return;
    }
    BS_CHECK_EQ(prefab->GetName(), std::string("Torch"));
    BS_CHECK_EQ(prefab->GetVersion(), 1);
    BS_CHECK_EQ(prefab->CountNodes(), static_cast<std::size_t>(2));

    BS_CHECK(Prefab::Parse("{bad", "x", &error) == nullptr);
    BS_CHECK(Prefab::Parse(R"({"format":"banal.scene","version":1,"root":{}})", "x", &error) ==
             nullptr);

    // Capture: a scene subtree becomes a prefab asset, instance tags stripped.
    Scene scene("Capture");
    const Entity root = scene.CreateEntity("Lantern");
    scene.AddComponent<MeshRenderer>(root).meshUuid = "mesh-lantern";
    const Entity child = scene.CreateEntity("Glow");
    scene.SetParent(child, root);
    scene.AddComponent<PointLight>(child);

    Ref<Prefab> captured = Prefab::Capture(scene, root, "props/lantern.banalprefab");
    BS_CHECK(captured != nullptr);
    if (captured != nullptr) {
        BS_CHECK_EQ(captured->CountNodes(), static_cast<std::size_t>(2));
        BS_CHECK(captured->Dump().find("PrefabInstance") == std::string::npos);
        const std::string name = captured->GetRootNode()["components"]["Name"]["value"].asString();
        BS_CHECK_EQ(name, std::string("Lantern"));
    }

    // Prefab assets are scene-shaped JSON, so the same node format loads back.
    const std::filesystem::path dir = TempDir("prefab");
    const std::filesystem::path path = dir / "torch.banalprefab";
    BS_CHECK(prefab->SaveToFile(path.string(), &error));
    Ref<Prefab> fromDisk = Prefab::LoadFromFile(path.string(), &error);
    BS_CHECK(fromDisk != nullptr);
    if (fromDisk != nullptr) {
        BS_CHECK_EQ(fromDisk->Dump(), prefab->Dump());
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

BS_TEST_CASE(PrefabInstantiateAndDeferredPropagation) {
    const std::filesystem::path dir = TempDir("propagate");
    const std::filesystem::path assetPath = dir / "torch.banalprefab";
    {
        std::ofstream out(assetPath);
        out << kPrefabJson;
    }

    std::string error;
    Ref<Prefab> prefab = Prefab::LoadFromFile(assetPath.string(), &error);
    BS_CHECK(prefab != nullptr);
    if (prefab == nullptr) {
        return;
    }

    Scene scene("PREFABS");
    const Entity placed = scene.Instantiate(*prefab, Entity());
    BS_CHECK(placed.IsValid());
    BS_CHECK_EQ(scene.GetPrefabInstanceCount(), static_cast<std::size_t>(1));
    BS_CHECK_EQ(scene.GetEntityCount(), static_cast<std::size_t>(2));
    BS_CHECK(scene.HasComponentByName(placed, "PrefabInstance"));
    BS_CHECK_EQ(scene.GetComponentField(placed, "Name", "value").asString(), std::string("Torch"));
    BS_CHECK(scene.GetPrefabInstanceId(placed) == scene.GetPrefabInstanceId(scene.GetChildren(placed)[0]));
    BS_CHECK_EQ(scene.GetPrefabPath(placed), std::string(""));
    BS_CHECK_EQ(scene.GetPrefabPath(scene.GetChildren(placed)[0]), std::string("0"));
    BS_CHECK(scene.GetPrefabRoot(scene.GetChildren(placed)[0]) == placed);

    // Deferred: marking the source dirty must not touch instances right away.
    scene.SetComponentField(placed, "PointLight", "range", Json(99.0));
    const std::string instanceId = scene.GetPrefabInstanceId(placed);
    BS_CHECK(!instanceId.empty());
    BS_CHECK(scene.HasPrefabOverride(placed, "PointLight", "range"));

    Json edited = Json::parse(kPrefabJson);
    edited["root"]["components"]["PointLight"]["intensity"] = Json(7.5);
    edited["root"]["components"]["PointLight"]["color"]["g"] = Json(0.9);
    edited["root"]["components"]["Name"]["value"] = Json(std::string("Torch"));
    {
        std::ofstream out(assetPath);
        out << edited.dump();
    }
    scene.MarkPrefabSourceDirtyFromPath(assetPath.string());
    BS_CHECK_EQ(scene.GetPendingPrefabPropagationCount(), static_cast<std::size_t>(1));
    BS_CHECK(NearlyEqual(scene.GetComponentField(placed, "PointLight", "intensity").asFloat(), 2.0f));
    BS_CHECK_EQ(scene.GetDirtyPrefabSources().size(), static_cast<std::size_t>(1));
    scene.PropagatePrefabs(); // normally the tail of Scene::Update
    BS_CHECK_EQ(scene.GetPendingPrefabPropagationCount(), static_cast<std::size_t>(0));
    BS_CHECK(NearlyEqual(scene.GetComponentField(placed, "PointLight", "intensity").asFloat(), 7.5f));
    BS_CHECK(NearlyEqual(scene.GetComponentField(placed, "PointLight", "color")["g"].asFloat(),
                         0.9f));
    // The edited field is an override, so propagation leaves the instance alone.
    BS_CHECK(NearlyEqual(scene.GetComponentField(placed, "PointLight", "range").asFloat(), 99.0f));

    // New children in the source are added; nothing existing is deleted.
    Json withChild = edited;
    withChild["root"]["children"].push_back(Json(Json::parse(
        R"({"components":{"Name":{"value":"Handle"},"Transform":{"position":{"x":0,"y":0,"z":0},"rotation":{"x":0,"y":0,"z":0,"w":1},"scale":{"x":1,"y":1,"z":1}}},"children":[]})")));
    {
        std::ofstream out(assetPath);
        out << withChild.dump();
    }
    scene.MarkPrefabSourceDirtyFromPath(assetPath.string());
    scene.PropagatePrefabs();
    BS_CHECK_EQ(scene.GetChildren(placed).size(), static_cast<std::size_t>(2));
    BS_CHECK_EQ(scene.GetComponentField(scene.GetChildren(placed)[1], "Name", "value").asString(),
                std::string("Handle"));
    BS_CHECK(!scene.GetPrefabInstanceId(scene.GetChildren(placed)[1]).empty());

    // Revert restores the source value and forgets the override.
    BS_CHECK(scene.RevertPrefabOverride(placed, "PointLight", "range"));
    BS_CHECK(!scene.HasPrefabOverride(placed, "PointLight", "range"));
    BS_CHECK(NearlyEqual(scene.GetComponentField(placed, "PointLight", "range").asFloat(), 6.0f));

    // Instances and overrides survive save/load, and the whole thing saves
    // byte-identically.
    const std::string saved = SceneSerializer::SaveToString(scene);
    BS_CHECK(saved.find("\"prefabs\"") != std::string::npos);
    Ref<Scene> loaded = SceneSerializer::LoadFromString(saved, &error);
    BS_CHECK(loaded != nullptr);
    if (loaded != nullptr) {
        BS_CHECK_EQ(loaded->GetPrefabInstanceCount(), static_cast<std::size_t>(1));
        BS_CHECK_EQ(SceneSerializer::SaveToString(*loaded), saved);
        Entity loadedRoot;
        for (const Entity entity : loaded->GetEntities()) {
            if (loaded->GetPrefabInstanceId(entity) == instanceId && loaded->IsRoot(entity)) {
                loadedRoot = entity;
            }
        }
        BS_CHECK(loadedRoot.IsValid());
        BS_CHECK_EQ(loaded->GetChildren(loadedRoot).size(), static_cast<std::size_t>(2));

        // A pending propagation is remembered across a save/load, and the loaded
        // instance still follows the (changed) source.
        loaded->MarkPrefabSourceDirtyFromPath(assetPath.string());
        BS_CHECK_EQ(loaded->GetPendingPrefabPropagationCount(), static_cast<std::size_t>(1));
        loaded->PropagatePrefabs();
        BS_CHECK_EQ(loaded->GetComponentField(loadedRoot, "Name", "value").asString(),
                    std::string("Torch"));
    }

    // Destroying the instance root drops its bookkeeping records.
    scene.DestroyEntityImmediate(placed);
    BS_CHECK_EQ(scene.GetPrefabInstanceCount(), static_cast<std::size_t>(0));
    BS_CHECK_EQ(scene.GetPrefabOverrideRecords().size(), static_cast<std::size_t>(0));

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

BS_TEST_CASE(PrefabPropagationStaysDeferredAcrossFrames) {
    const std::filesystem::path dir = TempDir("deferred");
    const std::filesystem::path assetPath = dir / "torch.banalprefab";
    {
        std::ofstream out(assetPath);
        out << kPrefabJson;
    }
    std::string error;
    Ref<Prefab> prefab = Prefab::LoadFromFile(assetPath.string(), &error);
    BS_CHECK(prefab != nullptr);
    if (prefab == nullptr) {
        return;
    }

    Scene scene("DeferredFrames");
    const Entity placed = scene.Instantiate(*prefab);
    BS_CHECK(placed.IsValid());

    // Two sources marked in one frame propagate once, at the end of Update.
    Json edited = Json::parse(kPrefabJson);
    edited["root"]["components"]["MeshRenderer"]["meshUuid"] = Json(std::string("mesh-torch-v2"));
    {
        std::ofstream out(assetPath);
        out << edited.dump();
    }
    scene.MarkPrefabSourceDirtyFromPath(assetPath.string());
    scene.MarkPrefabSourceDirtyFromPath(assetPath.string());
    BS_CHECK_EQ(scene.GetPendingPrefabPropagationCount(), static_cast<std::size_t>(1));

    scene.AddSystem<CounterSystem>();
    scene.Update(1.0f / 60.0f);
    BS_CHECK_EQ(scene.GetPendingPrefabPropagationCount(), static_cast<std::size_t>(0));
    BS_CHECK_EQ(scene.GetComponentField(placed, "MeshRenderer", "meshUuid").asString(),
                std::string("mesh-torch-v2"));

    // A missing source is a warning, not a crash, and leaves the instance as is.
    scene.MarkPrefabSourceDirtyFromPath((dir / "missing.banalprefab").string());
    scene.FlushDeferred();
    BS_CHECK_EQ(scene.GetPendingPrefabPropagationCount(), static_cast<std::size_t>(0));
    BS_CHECK_EQ(scene.GetComponentField(placed, "MeshRenderer", "meshUuid").asString(),
                std::string("mesh-torch-v2"));

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

BS_TEST_CASE(EntityInstantiateRejectsGarbage) {
    Scene scene("Invalid");
    Prefab empty;
    BS_CHECK(!scene.Instantiate(empty).IsValid());
    BS_CHECK(!scene.Instantiate(empty, Entity()).IsValid());

    std::string error;
    Ref<Prefab> prefab = Prefab::Parse(kPrefabJson, "torch.banalprefab", &error);
    BS_CHECK(prefab != nullptr);
    if (prefab != nullptr) {
        // A dead parent is refused rather than dangling.
        const Entity doomed = scene.CreateEntity("Dead");
        scene.DestroyEntityImmediate(doomed);
        BS_CHECK(!scene.Instantiate(*prefab, doomed).IsValid());
    }
}
