// banal/ecs/src/Scene.cpp — entity/component/hierarchy/system storage (spec 05).
#include <banal/ecs/Scene.hpp>

#include <banal/ecs/ComponentRegistry.hpp>
#include <banal/ecs/FileUtil.hpp>
#include <banal/ecs/Prefab.hpp>
#include <banal/physics/Transform.hpp>

#include <algorithm>
#include <utility>

namespace banal::ecs {
namespace {

// Depth-first walk that visits parents before children and children in
// insertion order. Used by world-transform propagation and subtree destroy
// (the latter walks the result in reverse for deepest-first removal).
void CollectDepthFirst(const Scene& scene, Entity root, std::vector<Entity>& out) {
    std::vector<Entity> stack{root};
    while (!stack.empty()) {
        const Entity entity = stack.back();
        stack.pop_back();
        out.push_back(entity);
        const std::vector<Entity> children = scene.GetChildren(entity);
        stack.insert(stack.end(), children.rbegin(), children.rend());
    }
}

// Index of `child` inside its parent's child list; the prefab path component
// for that node.
i32 IndexInParent(const std::vector<Entity>& siblings, Entity child) {
    for (i32 index = 0; index < static_cast<i32>(siblings.size()); ++index) {
        if (siblings[static_cast<std::size_t>(index)] == child) {
            return index;
        }
    }
    return -1;
}

std::string JoinPrefabPath(const std::string& path, i32 childIndex) {
    return path.empty() ? std::to_string(childIndex) : path + "/" + std::to_string(childIndex);
}

// Last path element without its extension, used to make readable instance ids.
std::string BaseName(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    std::string base = slash == std::string::npos ? path : path.substr(slash + 1);
    const std::size_t dot = base.find_last_of('.');
    if (dot != std::string::npos && dot > 0) {
        base = base.substr(0, dot);
    }
    return base.empty() ? std::string("Prefab") : base;
}

} // namespace

Scene::Scene(std::string name) : m_name(std::move(name)) {
    m_settings.name = m_name;
}

Scene::~Scene() {
    // Detach in reverse execution order so a system can rely on the ones that
    // ran before it still being alive.
    for (auto system = m_systems.rbegin(); system != m_systems.rend(); ++system) {
        (*system)->OnDetach(*this);
    }
}

// ===========================================================================
// Entities
// ===========================================================================

Entity Scene::CreateEntity(const std::string& name) {
    const entt::entity entt = m_registry.create();

    // Three components come with every entity: a name so the hierarchy panel and
    // scene files are readable, a local TRS so hierarchy math always works, and
    // an Active flag so systems can skip it without removing anything.
    m_registry.emplace_or_replace<Name>(entt, Name{name});
    m_registry.emplace_or_replace<Transform>(entt, Transform{});
    m_registry.emplace_or_replace<Active>(entt, Active{});
    m_registry.emplace_or_replace<detail::UpdateSequence>(entt,
                                      detail::UpdateSequence{m_nextEntitySequence++});

    m_entityOrderDirty = true;
    m_worldTransformsDirty = true;
    return detail::FromEntt(entt);
}

bool Scene::IsAlive(Entity entity) const {
    const entt::entity entt = detail::ToEntt(entity);
    return entt != entt::null && m_registry.valid(entt);
}

std::size_t Scene::GetEntityCount() const { return GetEntities().size(); }

std::vector<Entity> Scene::GetEntities() const {
    if (m_entityOrderDirty) {
        std::vector<Entity> order;
        auto view = m_registry.view<entt::entity>();
        for (const entt::entity entity : view) {
            order.push_back(detail::FromEntt(entity));
        }
        std::sort(order.begin(), order.end(),
                  [](Entity a, Entity b) { return a.GetId() < b.GetId(); });
        m_entityOrder = std::move(order);
        m_entityOrderDirty = false;
    }
    return m_entityOrder;
}

void Scene::DestroyEntity(Entity entity) {
    if (!IsAlive(entity)) {
        return;
    }
    if (std::find(m_destroyQueue.begin(), m_destroyQueue.end(), entity) != m_destroyQueue.end()) {
        return;
    }
    m_destroyQueue.push_back(entity);
}

void Scene::DestroyEntityImmediate(Entity entity) {
    if (!IsAlive(entity)) {
        return;
    }
    // Drop a queued request for the same entity so a later flush does not
    // destroy whatever recycled the identifier.
    m_destroyQueue.erase(std::remove(m_destroyQueue.begin(), m_destroyQueue.end(), entity),
                         m_destroyQueue.end());
    DestroySubtree(entity);
}

void Scene::FlushDeferred() {
    if (!m_destroyQueue.empty()) {
        // Deterministic order, and a snapshot: destroying a subtree may have
        // queued nothing new, and anything queued during the flush waits for
        // the next flush rather than extending this one unpredictably.
        std::vector<Entity> queue = m_destroyQueue;
        m_destroyQueue.clear();
        std::sort(queue.begin(), queue.end(),
                  [](Entity a, Entity b) { return a.GetId() < b.GetId(); });
        for (const Entity entity : queue) {
            if (IsAlive(entity)) {
                DestroySubtree(entity);
            }
        }
    }
    PropagatePrefabs();
}

void Scene::DestroySubtree(Entity root) {
    std::vector<Entity> subtree;
    subtree.reserve(8);
    CollectDepthFirst(*this, root, subtree);

    // Deepest first, so a child never sees a destroyed parent, and in reverse
    // sibling order so the order is a function of the tree, not of memory.
    for (auto it = subtree.rbegin(); it != subtree.rend(); ++it) {
        const Entity entity = *it;
        if (!IsAlive(entity)) {
            continue;
        }
        DetachFromParent(entity);
        PrunePrefabRecordsFor(entity);
        m_worldTransforms.erase(entity.GetId());
        m_registry.destroy(detail::ToEntt(entity));
        m_entityOrderDirty = true;
        m_worldTransformsDirty = true;
    }
}

void Scene::DetachFromParent(Entity child) {
    const Entity parent = GetParent(child);
    if (!parent.IsValid()) {
        return;
    }
    if (entt::entity enttParent = detail::ToEntt(parent); m_registry.valid(enttParent)) {
        if (auto* link = m_registry.try_get<detail::HierarchyLink>(enttParent)) {
            auto& children = link->children;
            children.erase(std::remove(children.begin(), children.end(), child), children.end());
        }
    }
    if (entt::entity enttChild = detail::ToEntt(child); m_registry.valid(enttChild)) {
        if (auto* link = m_registry.try_get<detail::HierarchyLink>(enttChild)) {
            link->parent = Entity();
        }
    }
    m_worldTransformsDirty = true;
}

// ===========================================================================
// Components by name
// ===========================================================================

bool Scene::AddComponentByName(Entity entity, const std::string& componentName) {
    if (!IsAlive(entity)) {
        bs_warn("Scene::AddComponentByName: entity is not alive");
        return false;
    }
    return ComponentRegistry::Get().AttachDefault(*this, entity, componentName);
}

bool Scene::AddComponentFromJson(Entity entity, const std::string& componentName, const Json& json) {
    if (!IsAlive(entity)) {
        bs_warn("Scene::AddComponentFromJson: entity is not alive");
        return false;
    }
    return ComponentRegistry::Get().AttachFromJson(*this, entity, componentName, json);
}

bool Scene::HasComponentByName(Entity entity, const std::string& componentName) const {
    if (!IsAlive(entity)) {
        return false;
    }
    return ComponentRegistry::Get().Has(*this, entity, componentName);
}

void Scene::RemoveComponentByName(Entity entity, const std::string& componentName) {
    if (IsAlive(entity)) {
        ComponentRegistry::Get().Remove(*this, entity, componentName);
    }
}

Json Scene::SerializeComponent(Entity entity, const std::string& componentName) const {
    if (!IsAlive(entity)) {
        return Json(nullptr);
    }
    return ComponentRegistry::Get().SerializeComponent(*this, entity, componentName);
}

std::vector<std::string> Scene::GetComponentNames(Entity entity) const {
    if (!IsAlive(entity)) {
        return {};
    }
    return ComponentRegistry::Get().FilterAttached(*this, entity);
}

Json Scene::GetComponentField(Entity entity, const std::string& componentName,
                              const std::string& fieldName) const {
    const Json component = SerializeComponent(entity, componentName);
    if (!component.isObject()) {
        return Json(nullptr);
    }
    return component[fieldName];
}

bool Scene::ApplyComponentField(Entity entity, const std::string& componentName,
                                const std::string& fieldName, const Json& value) {
    void* instance = ComponentRegistry::Get().GetRaw(*this, entity, componentName);
    if (instance == nullptr) {
        return false;
    }
    const ComponentDescriptor* descriptor = ComponentRegistry::Get().Find(componentName);
    const TypeReflection* reflection = descriptor->reflection();
    if (reflection == nullptr) {
        return false;
    }
    const FieldReflection* field = reflection->FindField(fieldName);
    if (field == nullptr || !field->deserialize) {
        bs_warn("Scene::SetComponentField: '" + componentName + "' has no field '" + fieldName + "'");
        return false;
    }
    field->deserialize(instance, value);
    m_worldTransformsDirty = true;
    return true;
}

bool Scene::SetComponentField(Entity entity, const std::string& componentName,
                              const std::string& fieldName, const Json& value) {
    if (!IsAlive(entity)) {
        return false;
    }
    // Handle nested field names like Transform.position.x
    if (fieldName.find('.') != std::string::npos) {
        std::string dot = fieldName.substr(0, fieldName.find('.'));
        std::string sub = fieldName.substr(fieldName.find('.') + 1);
        if (componentName == "Transform") {
            void* instance = ComponentRegistry::Get().GetRaw(*this, entity, componentName);
            if (!instance) return false;
            Transform* t = static_cast<Transform*>(instance);
            if (dot == "position") {
                if (sub == "x") t->position.x = value.asFloat();
                else if (sub == "y") t->position.y = value.asFloat();
                else if (sub == "z") t->position.z = value.asFloat();
                else return false;
                m_worldTransformsDirty = true;
                if (!GetPrefabInstanceId(entity).empty() && componentName != "PrefabInstance") {
                    RecordPrefabOverride(entity, componentName, fieldName);
                }
                return true;
            }
        }
    }
    if (!ApplyComponentField(entity, componentName, fieldName, value)) {
        return false;
    }
    // Editing a field on an instance is exactly what makes it an override
    // (spec 05 per-field override tracking); propagation then leaves it alone.
    if (!GetPrefabInstanceId(entity).empty() && componentName != "PrefabInstance") {
        RecordPrefabOverride(entity, componentName, fieldName);
    }
    return true;
}

// ===========================================================================
// Hierarchy
// ===========================================================================

void Scene::SetParent(Entity child, Entity parent) {
    if (!IsAlive(child)) {
        bs_warn("Scene::SetParent: child is not alive");
        return;
    }
    if (parent.IsValid() && !IsAlive(parent)) {
        bs_warn("Scene::SetParent: parent is not alive");
        return;
    }
    if (parent == child) {
        bs_warn("Scene::SetParent: an entity cannot be its own parent");
        return;
    }
    if (parent.IsValid() && IsDescendantOf(parent, child)) {
        bs_warn("Scene::SetParent: rejected, it would create a cycle");
        return;
    }

    DetachFromParent(child);

    entt::entity enttChild = detail::ToEntt(child);
    auto* childLink = m_registry.try_get<detail::HierarchyLink>(enttChild);
    if (childLink == nullptr) {
        childLink = &m_registry.emplace_or_replace<detail::HierarchyLink>(enttChild);
    }
    childLink->parent = parent;

    if (parent.IsValid()) {
        entt::entity enttParent = detail::ToEntt(parent);
        auto* parentLink = m_registry.try_get<detail::HierarchyLink>(enttParent);
        if (parentLink == nullptr) {
            parentLink = &m_registry.emplace_or_replace<detail::HierarchyLink>(enttParent);
        }
        parentLink->children.push_back(child); // insertion order is the draw/update order
    }

    m_worldTransformsDirty = true;
}

Entity Scene::GetParent(Entity entity) const {
    if (!IsAlive(entity)) {
        return Entity();
    }
    const auto* link = m_registry.try_get<detail::HierarchyLink>(detail::ToEntt(entity));
    return link != nullptr ? link->parent : Entity();
}

std::vector<Entity> Scene::GetChildren(Entity entity) const {
    if (!IsAlive(entity)) {
        return {};
    }
    const auto* link = m_registry.try_get<detail::HierarchyLink>(detail::ToEntt(entity));
    return link != nullptr ? link->children : std::vector<Entity>{};
}

bool Scene::IsRoot(Entity entity) const { return !GetParent(entity).IsValid(); }

std::vector<Entity> Scene::GetRoots() const {
    std::vector<Entity> roots;
    for (const Entity entity : GetEntities()) {
        if (IsRoot(entity)) {
            roots.push_back(entity);
        }
    }
    return roots;
}

bool Scene::IsDescendantOf(Entity entity, Entity ancestor) const {
    if (!entity.IsValid() || !ancestor.IsValid()) {
        return false;
    }
    Entity current = GetParent(entity);
    // Hierarchy cycles are prevented on write, but a malformed edit path must
    // not hang the editor: bail out after a generous number of hops.
    for (int hops = 0; current.IsValid() && hops < 100000; ++hops) {
        if (current == ancestor) {
            return true;
        }
        current = GetParent(current);
    }
    return false;
}

Transform Scene::GetLocalTransform(Entity entity) const {
    const Transform* transform = GetComponent<Transform>(entity);
    return transform != nullptr ? *transform : Transform{};
}

void Scene::SetLocalTransform(Entity entity, const Transform& transform) {
    if (!IsAlive(entity)) {
        return;
    }
    if (Transform* existing = GetComponent<Transform>(entity)) {
        *existing = transform;
    } else {
        AddComponent<Transform>(entity, transform);
    }
    m_worldTransformsDirty = true;
}

void Scene::UpdateWorldTransforms() const {
    if (m_worldTransformsDirty) {
        UpdateWorldTransformsInternal();
    }
}

void Scene::UpdateWorldTransformsInternal() const {
    m_worldTransforms.clear();
    for (const Entity root : GetRoots()) {
        std::vector<Entity> subtree;
        subtree.reserve(16);
        CollectDepthFirst(*this, root, subtree); // parents before children
        for (const Entity entity : subtree) {
            const Entity parent = GetParent(entity);
            Transform world = GetLocalTransform(entity);
            if (parent.IsValid()) {
                auto it = m_worldTransforms.find(parent.GetId());
                if (it != m_worldTransforms.end()) {
                    world = TransformCompose(it->second, world);
                }
            }
            m_worldTransforms[entity.GetId()] = world;
        }
    }
    m_worldTransformsDirty = false;
}

Transform Scene::GetWorldTransform(Entity entity) const {
    if (!IsAlive(entity)) {
        return Transform{};
    }
    UpdateWorldTransforms();
    auto it = m_worldTransforms.find(entity.GetId());
    return it != m_worldTransforms.end() ? it->second : GetLocalTransform(entity);
}

// ===========================================================================
// Systems and the frame
// ===========================================================================

std::vector<std::string> Scene::GetSystemOrder() const {
    std::vector<std::string> names;
    names.reserve(m_systems.size());
    for (const Scope<System>& system : m_systems) {
        names.push_back(system->GetName());
    }
    return names;
}

void Scene::Update(f32 deltaTime) {
    UpdateWorldTransforms();

    // m_systems is kept sorted by (priority, insertion) by AddSystem's
    // stable_sort, so the order below is fixed for the lifetime of the scene.
    for (const Scope<System>& system : m_systems) {
        system->Update(*this, deltaTime);
    }

    FlushDeferred();
    ++m_frameCount;
}

// ===========================================================================
// Prefabs
// ===========================================================================

std::string Scene::MakePrefabInstanceId(const std::string& assetName) {
    std::string id;
    do {
        id = assetName + "#" + std::to_string(m_nextPrefabInstanceId++);
    } while (m_prefabInstances.find(id) != m_prefabInstances.end());
    return id;
}

bool Scene::ApplyPrefabNode(const Json& node, Entity entity, const std::string& instanceId,
                            const std::string& assetPath, const std::string& assetUuid,
                            const std::string& path) {
    (void)path; // paths are derived from the tree; kept for signature symmetry
    if (!node.isObject() || !IsAlive(entity)) {
        return false;
    }

    // Every node of an instance carries the tag, not just the root: the editor
    // has to grey out the whole subtree and a single click can land on a child.
    PrefabInstance marker;
    marker.assetPath = assetPath;
    marker.assetUuid = assetUuid;
    marker.instanceId = instanceId;
    marker.isVariant = node["isVariant"].isBool() ? node["isVariant"].asBool() : false;
    AddComponent<PrefabInstance>(entity, marker);

    if (node["name"].isString() && !node["name"].asString().empty()) {
        if (Name* name = GetComponent<Name>(entity)) {
            name->value = node["name"].asString();
        }
    }

    const Json components = node["components"];
    if (components.isObject()) {
        // std::map iteration: sorted component names, so the same values are
        // applied in the same order on every machine and every run.
        for (const auto& [componentName, values] : components.asObject()) {
            if (componentName == "PrefabInstance") {
                continue; // owned above
            }
            AddComponentFromJson(entity, componentName, values);
        }
    }

    const Json children = node["children"];
    if (children.isArray()) {
        i32 index = 0;
        for (const Json& childNode : children.asArray()) {
            const Entity child = CreateEntity();
            if (!ApplyPrefabNode(childNode, child, instanceId, assetPath, assetUuid,
                                 JoinPrefabPath(path, index))) {
                return false;
            }
            SetParent(child, entity);
            ++index;
        }
    }
    return true;
}

Entity Scene::Instantiate(const Prefab& prefab, Entity parent) {
    if (!prefab.IsValid() || !prefab.GetRootNode().isObject()) {
        bs_warn("Scene::Instantiate: prefab has no root node");
        return Entity();
    }
    if (parent.IsValid() && !IsAlive(parent)) {
        bs_warn("Scene::Instantiate: parent entity is not alive");
        return Entity();
    }

    const std::string assetPath = prefab.GetAssetPath();
    const std::string instanceId = MakePrefabInstanceId(BaseName(assetPath.empty() ? prefab.GetName() : assetPath));

    const Entity root = CreateEntity();
    if (!ApplyPrefabNode(prefab.GetRootNode(), root, instanceId, assetPath,
                         prefab.GetDocument()["assetUuid"].asString(), std::string())) {
        bs_error("Scene::Instantiate: failed to build '" + prefab.GetName() + "'");
        DestroyEntityImmediate(root);
        return Entity();
    }

    if (parent.IsValid()) {
        SetParent(root, parent);
    }

    PrefabInstanceRecord record;
    record.instanceId = instanceId;
    record.assetPath = assetPath;
    record.assetUuid = prefab.GetDocument()["assetUuid"].asString();
    record.root = root;
    m_prefabInstances[instanceId] = record;
    m_prefabInstancesByAsset[assetPath].push_back(instanceId);
    return root;
}

void Scene::RegisterPrefabInstance(const std::string& instanceId, const std::string& assetPath,
                                   const std::string& assetUuid, Entity root) {
    if (instanceId.empty() || !IsAlive(root)) {
        return;
    }
    m_prefabInstances[instanceId] = PrefabInstanceRecord{instanceId, assetPath, assetUuid, root};
    auto& group = m_prefabInstancesByAsset[assetPath];
    if (std::find(group.begin(), group.end(), instanceId) == group.end()) {
        group.push_back(instanceId);
    }
    // Keep the counter ahead of any id that came from a file, so a fresh
    // instantiate cannot collide with a loaded one.
    const std::size_t hash = instanceId.find_last_of('#');
    if (hash != std::string::npos) {
        try {
            const u32 parsed = static_cast<u32>(std::stoul(instanceId.substr(hash + 1)));
            if (parsed >= m_nextPrefabInstanceId) {
                m_nextPrefabInstanceId = parsed + 1;
            }
        } catch (const std::exception&) {
            // Not a numeric suffix (hand-authored file): nothing to sync.
        }
    }
}

std::vector<PrefabInstanceRecord> Scene::GetPrefabInstances() const {
    std::vector<PrefabInstanceRecord> records;
    records.reserve(m_prefabInstances.size());
    for (const auto& [instanceId, record] : m_prefabInstances) {
        records.push_back(record);
    }
    return records;
}

std::size_t Scene::GetPrefabInstanceCount() const { return m_prefabInstances.size(); }

Entity Scene::GetPrefabRoot(Entity entity) const {
    const std::string instanceId = GetPrefabInstanceId(entity);
    if (instanceId.empty()) {
        return Entity();
    }
    Entity current = entity;
    for (int hops = 0; hops < 100000; ++hops) {
        const Entity parent = GetParent(current);
        if (!parent.IsValid() || GetPrefabInstanceId(parent) != instanceId) {
            break;
        }
        current = parent;
    }
    return current;
}

std::string Scene::GetPrefabInstanceId(Entity entity) const {
    const PrefabInstance* marker = GetComponent<PrefabInstance>(entity);
    return marker != nullptr ? marker->instanceId : std::string();
}

std::string Scene::GetPrefabPath(Entity entity) const {
    const Entity root = GetPrefabRoot(entity);
    if (!root.IsValid()) {
        return std::string();
    }
    std::string path;
    Entity current = entity;
    // Walk up to the root collecting child indices, then reverse them.
    std::vector<i32> indices;
    while (current != root && current.IsValid()) {
        const Entity parent = GetParent(current);
        if (!parent.IsValid()) {
            break;
        }
        const i32 index = IndexInParent(GetChildren(parent), current);
        if (index < 0) {
            break;
        }
        indices.push_back(index);
        current = parent;
    }
    for (auto it = indices.rbegin(); it != indices.rend(); ++it) {
        path = JoinPrefabPath(path, *it);
    }
    return path;
}

void Scene::RecordPrefabOverride(Entity entity, const std::string& componentName,
                                 const std::string& fieldName) {
    const std::string instanceId = GetPrefabInstanceId(entity);
    if (instanceId.empty()) {
        return; // not an instance: nothing to track
    }
    PrefabOverrideRecord record;
    record.instanceId = instanceId;
    record.path = GetPrefabPath(entity);
    record.component = componentName;
    record.field = fieldName;
    record.value = GetComponentField(entity, componentName, fieldName);
    m_prefabOverrides[record.Key()] = record;
}

bool Scene::HasPrefabOverride(Entity entity, const std::string& componentName,
                              const std::string& fieldName) const {
    const std::string instanceId = GetPrefabInstanceId(entity);
    if (instanceId.empty()) {
        return false;
    }
    PrefabOverrideRecord probe;
    probe.instanceId = instanceId;
    probe.path = GetPrefabPath(entity);
    probe.component = componentName;
    probe.field = fieldName;
    return m_prefabOverrides.find(probe.Key()) != m_prefabOverrides.end();
}

bool Scene::RevertPrefabOverride(Entity entity, const std::string& componentName,
                                 const std::string& fieldName) {
    const std::string instanceId = GetPrefabInstanceId(entity);
    if (instanceId.empty()) {
        return false;
    }
    PrefabOverrideRecord probe;
    probe.instanceId = instanceId;
    probe.path = GetPrefabPath(entity);
    probe.component = componentName;
    probe.field = fieldName;

    auto it = m_prefabOverrides.find(probe.Key());
    if (it == m_prefabOverrides.end()) {
        return false;
    }

    // Restore the source value from the asset, then forget the override.
    auto record = m_prefabInstances.find(instanceId);
    Json source;
    if (record != m_prefabInstances.end() && LoadPrefabSource(record->second.assetPath, source)) {
        // Walk the path by value: each step copies the node out of the document,
        // which keeps the JSON alive without aliasing a temporary.
        Json node = source["root"];
        std::size_t cursor = 0;
        while (node.isObject() && cursor < probe.path.size()) {
            const std::size_t slash = probe.path.find('/', cursor);
            const std::string part = probe.path.substr(
                cursor, slash == std::string::npos ? std::string::npos : slash - cursor);
            std::size_t index = 0;
            try {
                index = static_cast<std::size_t>(std::stoul(part));
            } catch (const std::exception&) {
                node = Json(nullptr);
                break;
            }
            const Json children = node["children"];
            node = (children.isArray() && index < children.size()) ? children[index] : Json(nullptr);
            cursor += part.size() + 1;
        }
        if (node.isObject()) {
            const Json fields = node["components"][componentName];
            if (fields.isObject() && fields.contains(fieldName)) {
                ApplyComponentField(entity, componentName, fieldName, fields[fieldName]);
            }
        }
    }

    m_prefabOverrides.erase(it);
    return true;
}

std::vector<PrefabOverrideRecord> Scene::GetPrefabOverrideRecords() const {
    std::vector<PrefabOverrideRecord> records;
    records.reserve(m_prefabOverrides.size());
    for (const auto& [key, record] : m_prefabOverrides) {
        records.push_back(record);
    }
    return records;
}

void Scene::SetPrefabOverrideRecords(const std::vector<PrefabOverrideRecord>& records) {
    m_prefabOverrides.clear();
    for (const PrefabOverrideRecord& record : records) {
        m_prefabOverrides[record.Key()] = record;
    }
}

void Scene::MarkPrefabSourceDirty(const Prefab& prefab) {
    // The caller has the document in memory (the editor just edited it), so the
    // propagation step does not have to read it back from disk.
    m_pendingPrefabDocs[prefab.GetAssetPath()] = prefab.GetDocument();
}

void Scene::MarkPrefabSourceDirtyFromPath(const std::string& assetPath) {
    m_pendingPrefabDocs[assetPath] = Json(nullptr); // null = read from disk on flush
}

std::vector<std::string> Scene::GetDirtyPrefabSources() const {
    std::vector<std::string> sources;
    sources.reserve(m_pendingPrefabDocs.size());
    for (const auto& [assetPath, document] : m_pendingPrefabDocs) {
        sources.push_back(assetPath);
    }
    return sources;
}

void Scene::SetDirtyPrefabSources(const std::vector<std::string>& sources) {
    for (const std::string& source : sources) {
        m_pendingPrefabDocs[source] = Json(nullptr);
    }
}

std::size_t Scene::GetPendingPrefabPropagationCount() const { return m_pendingPrefabDocs.size(); }

bool Scene::LoadPrefabSource(const std::string& assetPath, Json& outDocument) const {
    const std::string resolved = ResolvePrefabAssetPath(assetPath);
    if (resolved.empty()) {
        return false;
    }
    std::string text;
    if (!file::ReadAllText(resolved, text)) {
        bs_warn("Scene: could not read prefab asset '" + resolved + "'");
        return false;
    }
    try {
        outDocument = Json::parse(text);
    } catch (const std::exception& error) {
        bs_warn("Scene: prefab '" + resolved + "' is not valid JSON: " + error.what());
        return false;
    }
    return outDocument.isObject() && outDocument["root"].isObject();
}

std::string Scene::ResolvePrefabAssetPath(const std::string& assetPath) const {
    if (assetPath.empty()) {
        return std::string();
    }
    if (file::Exists(assetPath)) {
        return assetPath;
    }
    // Relative asset references resolve against the conventional assets folder,
    // which is how the editor stores them (spec 04).
    const std::string prefixed = "assets/" + assetPath;
    if (file::Exists(prefixed)) {
        return prefixed;
    }
    bs_warn("Scene: prefab asset '" + assetPath + "' was not found");
    return std::string();
}

void Scene::PropagatePrefabs() {
    if (m_pendingPrefabDocs.empty()) {
        return;
    }
    // Snapshot the queue: propagation must not be extended by work it triggers.
    std::map<std::string, Json> queue;
    queue.swap(m_pendingPrefabDocs);

    for (const auto& [assetPath, provided] : queue) {
        Json document = provided;
        if (!document.isObject() && !LoadPrefabSource(assetPath, document)) {
            bs_warn("Scene: skipping prefab propagation for '" + assetPath + "'");
            continue;
        }
        const Json root = document["root"];
        if (!root.isObject()) {
            continue;
        }
        auto group = m_prefabInstancesByAsset.find(assetPath);
        if (group == m_prefabInstancesByAsset.end()) {
            continue;
        }
        for (const std::string& instanceId : group->second) {
            auto instance = m_prefabInstances.find(instanceId);
            if (instance == m_prefabInstances.end() || !IsAlive(instance->second.root)) {
                continue;
            }
            PropagateNode(root, instance->second.root, instanceId, std::string());
        }
    }
}

void Scene::PropagateNode(const Json& node, Entity entity, const std::string& instanceId,
                          const std::string& path) {
    if (!node.isObject() || !IsAlive(entity)) {
        return;
    }

    // Fields the user edited on this instance win over the source (spec 05
    // per-field override tracking); everything else follows the asset.
    const Json components = node["components"];
    if (components.isObject()) {
        for (const auto& [componentName, fields] : components.asObject()) {
            if (componentName == "PrefabInstance" || !fields.isObject()) {
                continue;
            }
            for (const auto& [fieldName, value] : fields.asObject()) {
                PrefabOverrideRecord probe;
                probe.instanceId = instanceId;
                probe.path = path;
                probe.component = componentName;
                probe.field = fieldName;
                if (m_prefabOverrides.find(probe.Key()) != m_prefabOverrides.end()) {
                    continue;
                }
                if (!HasComponentByName(entity, componentName)) {
                    AddComponentFromJson(entity, componentName, fields);
                    break; // the whole component came from the source
                }
                ApplyComponentField(entity, componentName, fieldName, value);
            }
        }
    }

    // Structure: new children are added, existing ones are followed by index.
    // Children removed from the asset are *not* deleted — with propagation
    // deferred in 1.0, silently deleting user content is the worse failure.
    const Json sourceChildren = node["children"];
    if (sourceChildren.isArray()) {
        std::vector<Entity> children = GetChildren(entity);
        const std::size_t shared = std::min(children.size(), sourceChildren.size());
        for (std::size_t index = 0; index < shared; ++index) {
            PropagateNode(sourceChildren[index], children[index], instanceId,
                          JoinPrefabPath(path, static_cast<i32>(index)));
        }
        for (std::size_t index = shared; index < sourceChildren.size(); ++index) {
            const Entity child = CreateEntity();
            const std::string childPath = JoinPrefabPath(path, static_cast<i32>(index));
            const PrefabInstance* marker = GetComponent<PrefabInstance>(entity);
            if (ApplyPrefabNode(sourceChildren[index], child, instanceId,
                                marker ? marker->assetPath : std::string(),
                                marker ? marker->assetUuid : std::string(), childPath)) {
                SetParent(child, entity);
            } else {
                DestroyEntityImmediate(child);
            }
        }
    }
}

void Scene::PrunePrefabRecordsFor(Entity entity) {
    const PrefabInstance* marker = GetComponent<PrefabInstance>(entity);
    if (marker == nullptr) {
        return;
    }
    const std::string instanceId = marker->instanceId;
    auto instance = m_prefabInstances.find(instanceId);
    if (instance == m_prefabInstances.end() || instance->second.root != entity) {
        return; // not the instance root: overrides for siblings stay valid
    }

    m_prefabInstances.erase(instance);
    for (auto& [assetPath, group] : m_prefabInstancesByAsset) {
        group.erase(std::remove(group.begin(), group.end(), instanceId), group.end());
    }
    for (auto it = m_prefabOverrides.begin(); it != m_prefabOverrides.end();) {
        it = (it->second.instanceId == instanceId) ? m_prefabOverrides.erase(it) : std::next(it);
    }
}

} // namespace banal::ecs
