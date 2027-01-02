#pragma once
// banal/ecs/Scene.hpp — the scene: entities, components, hierarchy, systems and
// prefabs (spec 05). EnTT sits behind this class: no entt type appears in a
// public signature, and only this header includes <entt/entt.hpp>.
//
// Determinism (spec 05 "deterministic update order"):
//   * systems run in ascending (priority, add-order);
//   * entities are iterated in ascending identifier order, and every entity
//     carries an internal creation sequence so a run that creates and destroys
//     entities still produces the same order in the same run;
//   * destruction is deferred to a deterministic point (end of Update or an
//     explicit FlushDeferred), never in the middle of an iteration;
//   * scene files store entities in that same order, so load → save reproduces
//     the file byte for byte.
#include <banal/core/Base.hpp>
#include <banal/core/Json.hpp>
#include <banal/core/Logging.hpp>
#include <banal/core/Memory.hpp>
#include <banal/core/Reflection.hpp>
#include <banal/core/Serialization.hpp>
#include <banal/ecs/Components.hpp>
#include <banal/ecs/Entity.hpp>
#include <banal/ecs/Math.hpp>
#include <banal/ecs/System.hpp>

#include <entt/entt.hpp>

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace banal::ecs {

class Prefab;

namespace detail {

// Handle conversion. entt::null's integral value is 0xFFFFFFFF for the default
// 32-bit traits, which is exactly Entity::kNullId, so the two nulls coincide.
inline entt::entity ToEntt(Entity entity) {
    return entity.IsValid() ? static_cast<entt::entity>(entity.GetId()) : entt::null;
}

inline Entity FromEntt(entt::entity entity) {
    return entity == entt::null ? Entity() : Entity(static_cast<u32>(entt::to_integral(entity)));
}

// Internal component: monotonically increasing creation order. Not part of the
// 25-component list and never serialized — the scene file's order is the truth.
struct UpdateSequence {
    u64 value = 0;
};

// Internal component: hierarchy links, one per entity that has a parent or
// children. Children keep insertion order, which is the order they are saved,
// iterated and drawn in.
struct HierarchyLink {
    Entity parent;
    std::vector<Entity> children;
};

} // namespace detail

// Scene-level values stored in the scene file next to the entities.
struct SceneSettings {
    std::string name = "Scene";
    Color ambientColor{0.2f, 0.2f, 0.25f, 1.0f};
    Vec3 gravity{0.0f, -9.81f, 0.0f}; // spec 07 default
    f32 fixedTimestep = 1.0f / 60.0f; // spec 07: fixed 60 Hz physics step
    f32 fogDensity = 0.0f;
    bool fogEnabled = false;
};

// One recorded per-field prefab override (spec 05 prefabs: per-field override
// tracking). `instanceId` + `path` address a node inside an instance, `value`
// is the instance's own value for that field.
struct PrefabOverrideRecord {
    std::string instanceId;
    std::string path; // "" = instance root, then "0", "0/1", ...
    std::string component;
    std::string field;
    Json value;

    // Identity of the override, value excluded: one override per field. Newlines
    // cannot appear in an id, path, component or field name, so this is unique.
    std::string Key() const {
        return instanceId + "\n" + path + "\n" + component + "\n" + field;
    }
    bool operator<(const PrefabOverrideRecord& other) const { return Key() < other.Key(); }
};

// One prefab instance root in the scene.
struct PrefabInstanceRecord {
    std::string instanceId;
    std::string assetPath;
    std::string assetUuid;
    Entity root;
};

class Scene {
public:
    explicit Scene(std::string name = "Scene");
    ~Scene();

    // Play mode works on a scene copy (spec 10); the copy goes through the
    // serializer, which is the same path a save file uses. Moving is allowed.
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
    Scene(Scene&&) = default;
    Scene& operator=(Scene&&) = default;

    // --- identity -----------------------------------------------------------
    const std::string& GetName() const { return m_name; }
    // Keep the settings block in sync: the save serializer persists the scene
    // name through SceneSettings.name, so a rename that only updates m_name
    // is lost on save + reload.
    void SetName(const std::string& name) { m_name = name; m_settings.name = name; }
    SceneSettings& GetSettings() { return m_settings; }
    const SceneSettings& GetSettings() const { return m_settings; }

    // --- entities -----------------------------------------------------------
    // The handle stays valid until the entity is destroyed; a destroyed or
    // recycled handle fails IsAlive rather than aliasing a live entity.
    Entity CreateEntity(const std::string& name = "");
    bool IsAlive(Entity entity) const;
    std::size_t GetEntityCount() const;

    // Entities in canonical order (ascending identifier). Used by the serializer
    // and by anything that needs a stable sweep.
    std::vector<Entity> GetEntities() const;

    // Queued destruction: the entity keeps working until the queue is flushed
    // (end of Update, or FlushDeferred), so destroying from inside an iteration
    // is safe. Children are destroyed with the entity, deepest first.
    void DestroyEntity(Entity entity);
    // Immediate recursive destroy; use only outside an iteration.
    void DestroyEntityImmediate(Entity entity);
    // Applies queued destroys and queued prefab propagation.
    void FlushDeferred();
    std::size_t GetPendingDestroyCount() const { return m_destroyQueue.size(); }

    // --- components, typed --------------------------------------------------
    template<typename TComponent>
    TComponent& AddComponent(Entity entity) {
        entt::entity entt = detail::ToEntt(entity);
        if (!m_registry.valid(entt)) {
            bs_error("Scene::AddComponent: entity is not alive");
            static TComponent s_missing{};
            return s_missing;
        }
        m_worldTransformsDirty = true;
        if (m_registry.all_of<TComponent>(entt)) {
            bs_warn("Scene::AddComponent: component already present, returning it");
            return m_registry.get<TComponent>(entt);
        }
        return m_registry.emplace_or_replace<TComponent>(entt);
    }

    template<typename TComponent>
    TComponent& AddComponent(Entity entity, const TComponent& initial) {
        entt::entity entt = detail::ToEntt(entity);
        if (!m_registry.valid(entt)) {
            bs_error("Scene::AddComponent: entity is not alive");
            static TComponent s_missing{};
            return s_missing;
        }
        m_worldTransformsDirty = true;
        // Emplace-or-replace: re-adding with an initial value is a reset, which
        // is what the scene loader and the inspector's "add" action expect.
        return m_registry.emplace_or_replace<TComponent>(entt, initial);
    }

    template<typename TComponent>
    bool HasComponent(Entity entity) const {
        entt::entity entt = detail::ToEntt(entity);
        return m_registry.valid(entt) && m_registry.all_of<TComponent>(entt);
    }

    template<typename TComponent>
    TComponent* GetComponent(Entity entity) {
        entt::entity entt = detail::ToEntt(entity);
        return m_registry.valid(entt) ? m_registry.try_get<TComponent>(entt) : nullptr;
    }

    template<typename TComponent>
    const TComponent* GetComponent(Entity entity) const {
        entt::entity entt = detail::ToEntt(entity);
        return m_registry.valid(entt) ? m_registry.try_get<const TComponent>(entt) : nullptr;
    }

    template<typename TComponent>
    void RemoveComponent(Entity entity) {
        entt::entity entt = detail::ToEntt(entity);
        if (m_registry.valid(entt) && m_registry.all_of<TComponent>(entt)) {
            m_worldTransformsDirty = true;
            m_registry.remove<TComponent>(entt); // EnTT asserts on a missing component
        }
    }

    // --- components by name (inspector, RPC, scene loading) -----------------
    // These go through the component registry, which is built from the
    // reflection registrations, so a component added in C++ is immediately
    // addressable by string from the editor, the RPC server and Lua.
    //
    // The mutating ones are non-const because the registry hands back a mutable
    // pointer into the storage; the read ones are const and go through the
    // const raw accessor, which is the same path the inspector uses to display
    // a value.
    bool AddComponentByName(Entity entity, const std::string& componentName);
    bool AddComponentFromJson(Entity entity, const std::string& componentName, const Json& json);
    bool HasComponentByName(Entity entity, const std::string& componentName) const;
    void RemoveComponentByName(Entity entity, const std::string& componentName);
    Json SerializeComponent(Entity entity, const std::string& componentName) const;
    // Names of every registered component currently attached, in registry order.
    std::vector<std::string> GetComponentNames(Entity entity) const;

    // Single-field access for the inspector and for prefab override bookkeeping.
    Json GetComponentField(Entity entity, const std::string& componentName,
                           const std::string& fieldName) const;
    // Writes the field, and — when the entity is a prefab instance — records the
    // per-field override so propagation will not overwrite it again (spec 05).
    bool SetComponentField(Entity entity, const std::string& componentName,
                           const std::string& fieldName, const Json& value);

    // --- hierarchy (spec 05 parent/child) ----------------------------------
    // Passing an invalid parent detaches the entity to the root level. Children
    // are appended in call order and keep that order everywhere.
    void SetParent(Entity child, Entity parent);
    Entity GetParent(Entity entity) const;
    std::vector<Entity> GetChildren(Entity entity) const;
    bool IsRoot(Entity entity) const;
    std::vector<Entity> GetRoots() const; // ascending identifier order
    bool IsDescendantOf(Entity entity, Entity ancestor) const;

    // Local TRS (identity when the entity has no Transform component).
    Transform GetLocalTransform(Entity entity) const;
    void SetLocalTransform(Entity entity, const Transform& transform);
    // Cached world TRS, recomputed depth-first from the roots in canonical
    // order (parents before children, children in insertion order).
    Transform GetWorldTransform(Entity entity) const;
    void UpdateWorldTransforms() const;
    // The cache is invalidated by Scene::SetParent, SetLocalTransform and
    // Add/RemoveComponent. Code that writes through a raw component pointer
    // (GetRegistry(), the physics sync in spec 07) must call this afterwards.
    void InvalidateWorldTransforms() const { m_worldTransformsDirty = true; }

    // --- systems ------------------------------------------------------------
    template<typename TSystem, typename... TArgs>
    TSystem& AddSystem(TArgs&&... args) {
        TSystem* system = new TSystem(std::forward<TArgs>(args)...);
        system->SetSequence(m_nextSystemSequence++);
        m_systems.push_back(Scope<System>(system));
        std::stable_sort(m_systems.begin(), m_systems.end(),
                         [](const Scope<System>& a, const Scope<System>& b) {
                             return a->GetPriority() < b->GetPriority();
                         });
        TSystem& created = *system; // the object is heap-owned, so this is stable
        created.OnAttach(*this);
        return created;
    }

    std::size_t GetSystemCount() const { return m_systems.size(); }
    std::vector<std::string> GetSystemOrder() const; // execution order, for tests/panel
    // The first system of type TSystem in execution order, or null. The RPC
    // control plane and the editor use this to reach the subsystem systems
    // (Script, Physics, Audio) without the scene knowing their types.
    template<typename TSystem>
    TSystem* GetSystem() const {
        for (const Scope<System>& system : m_systems) {
            if (TSystem* found = dynamic_cast<TSystem*>(system.get())) {
                return found;
            }
        }
        return nullptr;
    }

    // World transforms, then systems in order, then the deferred queues.
    void Update(f32 deltaTime);
    u64 GetFrameCount() const { return m_frameCount; }

    // --- deterministic iteration -------------------------------------------
    // Collects the matching entities, sorts them by identifier and then calls
    // func(Entity, TArgs&...) in that order. Entities destroyed or emptied of
    // the requested components during the call are skipped, not dereferenced.
    template<typename... TArgs, typename TFunc>
    void ForEach(TFunc&& func) {
        auto view = m_registry.template view<TArgs...>();
        std::vector<entt::entity> matches;
        for (const entt::entity entity : view) {
            matches.push_back(entity);
        }
        std::sort(matches.begin(), matches.end(), [](entt::entity a, entt::entity b) {
            return entt::to_integral(a) < entt::to_integral(b);
        });
        for (const entt::entity entity : matches) {
            if (!m_registry.valid(entity) || !m_registry.template all_of<TArgs...>(entity)) {
                continue;
            }
            func(detail::FromEntt(entity), *m_registry.template try_get<TArgs>(entity)...);
        }
    }

    // --- prefabs (spec 05: basic prefab asset, deferred propagation) --------
    // Builds the prefab's subtree in this scene under `parent` and tags every
    // node with PrefabInstance. Returns the new root (invalid on failure).
    Entity Instantiate(const Prefab& prefab, Entity parent = Entity());

    // An instance root recorded at load time, so a loaded scene can propagate
    // and revert overrides exactly like a freshly instantiated one.
    void RegisterPrefabInstance(const std::string& instanceId, const std::string& assetPath,
                                const std::string& assetUuid, Entity root);
    std::vector<PrefabInstanceRecord> GetPrefabInstances() const;
    std::size_t GetPrefabInstanceCount() const;
    // The instance root an entity belongs to (invalid if it is not instanced).
    Entity GetPrefabRoot(Entity entity) const;
    std::string GetPrefabInstanceId(Entity entity) const;
    // "" for the instance root, then "0", "1", "0/1", ... by child order.
    std::string GetPrefabPath(Entity entity) const;

    // Remember that an instanced field was edited, so propagation keeps it.
    void RecordPrefabOverride(Entity entity, const std::string& componentName,
                              const std::string& fieldName);
    bool HasPrefabOverride(Entity entity, const std::string& componentName,
                           const std::string& fieldName) const;
    // Drop the override and restore the source value right away.
    bool RevertPrefabOverride(Entity entity, const std::string& componentName,
                              const std::string& fieldName);
    std::vector<PrefabOverrideRecord> GetPrefabOverrideRecords() const;
    void SetPrefabOverrideRecords(const std::vector<PrefabOverrideRecord>& records);

    // Deferred propagation: marking a source dirty never touches instances
    // here; PropagatePrefabs (run by Update, or by hand outside a frame) does.
    void MarkPrefabSourceDirty(const Prefab& prefab);
    void MarkPrefabSourceDirtyFromPath(const std::string& assetPath);
    std::vector<std::string> GetDirtyPrefabSources() const; // for save
    void SetDirtyPrefabSources(const std::vector<std::string>& sources); // from load
    std::size_t GetPendingPrefabPropagationCount() const;
    void PropagatePrefabs();

    // --- escape hatch (engine subsystems only, never gameplay/scripting) ----
    entt::registry& GetRegistry() { return m_registry; }
    const entt::registry& GetRegistry() const { return m_registry; }

private:
    void DestroySubtree(Entity root);
    void DetachFromParent(Entity child);
    void UpdateWorldTransformsInternal() const;
    void PrunePrefabRecordsFor(Entity entity);
    std::string ResolvePrefabAssetPath(const std::string& assetPath) const;
    std::string MakePrefabInstanceId(const std::string& assetName);
    bool ApplyPrefabNode(const Json& node, Entity entity, const std::string& instanceId,
                         const std::string& assetPath, const std::string& assetUuid,
                         const std::string& path);
    void PropagateNode(const Json& node, Entity entity, const std::string& instanceId,
                       const std::string& path);
    bool LoadPrefabSource(const std::string& assetPath, Json& outDocument) const;
    // Field write that never records an override (propagation uses this).
    bool ApplyComponentField(Entity entity, const std::string& componentName,
                             const std::string& fieldName, const Json& value);

    entt::registry m_registry;
    std::string m_name;
    SceneSettings m_settings;

    std::vector<Scope<System>> m_systems;
    u64 m_nextSystemSequence = 0;
    u64 m_frameCount = 0;

    std::vector<Entity> m_destroyQueue;
    mutable bool m_entityOrderDirty = true;
    mutable std::vector<Entity> m_entityOrder;

    u64 m_nextEntitySequence = 0;
    mutable bool m_worldTransformsDirty = true;
    mutable std::map<u32, Transform> m_worldTransforms; // entity id -> world TRS

    std::map<std::string, PrefabInstanceRecord> m_prefabInstances; // by instance id
    std::map<std::string, std::vector<std::string>> m_prefabInstancesByAsset;
    std::map<std::string, PrefabOverrideRecord> m_prefabOverrides; // PrefabOverrideRecord::Key
    std::map<std::string, Json> m_pendingPrefabDocs;               // asset path -> source doc
    u32 m_nextPrefabInstanceId = 1;
};

} // namespace banal::ecs
