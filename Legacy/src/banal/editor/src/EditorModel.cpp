// banal/editor/src/EditorModel.cpp — the headless-testable editor model (M14).
//
// Derives the hierarchy / inspector / stats views the panels render from the
// command surface. Pure C++ + the existing ECS/reflection/command surface: no
// ImGui, so the model is unit-testable headless.
#include <banal/editor/EditorModel.hpp>

#include <banal/ecs/ComponentRegistry.hpp>

#include <algorithm>
#include <unordered_map>

namespace banal::editor {
namespace {

// Depth-first, pre-order traversal of the scene tree. Roots and children are
// visited in ascending entity-id order so the hierarchy view is deterministic.
std::vector<HierarchyRow> BuildHierarchy(const banal::ecs::Scene& scene) {
    struct Frame {
        banal::ecs::Entity entity;
        int depth;
    };

    std::unordered_map<uint32_t, std::vector<banal::ecs::Entity>> children;
    std::vector<banal::ecs::Entity> roots;
    for (const banal::ecs::Entity e : scene.GetEntities()) {
        if (scene.IsRoot(e)) {
            roots.push_back(e);
        } else if (const banal::ecs::Entity parent = scene.GetParent(e); parent.IsValid()) {
            children[parent.GetId()].push_back(e);
        }
    }
    std::sort(roots.begin(), roots.end());
    for (auto& pair : children) std::sort(pair.second.begin(), pair.second.end());

    std::vector<HierarchyRow> rows;
    std::vector<Frame> stack;
    for (auto it = roots.rbegin(); it != roots.rend(); ++it) stack.push_back({*it, 0});
    while (!stack.empty()) {
        const Frame frame = stack.back();
        stack.pop_back();
        HierarchyRow row;
        row.entity = frame.entity;
        row.depth = frame.depth;
        row.name = scene.GetComponentField(frame.entity, "Name", "value").asString();
        rows.push_back(std::move(row));
        auto childIt = children.find(frame.entity.GetId());
        if (childIt == children.end()) continue;
        for (auto it = childIt->second.rbegin(); it != childIt->second.rend(); ++it) {
            stack.push_back({*it, frame.depth + 1});
        }
    }
    return rows;
}

// Enumerate the reflected fields of every component attached to `entity`, in
// registry order, serializing each field to display text.
std::vector<InspectorField> BuildInspector(const banal::ecs::Scene& scene,
                                           banal::ecs::Entity entity) {
    std::vector<InspectorField> fields;
    if (!entity.IsValid()) return fields;

    const banal::ecs::ComponentRegistry& registry = banal::ecs::ComponentRegistry::Get();
    for (const std::string& component : registry.FilterAttached(scene, entity)) {
        const banal::ecs::ComponentDescriptor* desc = registry.Find(component);
        if (desc == nullptr || desc->reflection == nullptr) continue;
        const banal::TypeReflection* type = desc->reflection();
        if (type == nullptr) continue;
        const void* raw = desc->getRawConst(scene, entity);
        if (raw == nullptr) continue;
        for (const banal::FieldReflection& field : type->fields) {
            InspectorField f;
            f.component = component;
            f.field = field.name;
            f.label = field.name;
            f.text = field.serialize(raw).dump();
            fields.push_back(std::move(f));
        }
    }
    return fields;
}

} // namespace

EditorModel::EditorModel(Ref<banal::ecs::Scene> scene)
    : m_scene(std::move(scene)), m_surface(m_scene) {
    RecomputeHierarchy();
    RecomputeInspector();
}

void EditorModel::Update(double frameTimeMs, std::size_t frameCount) {
    RecomputeHierarchy();
    RecomputeInspector();

    m_stats.frameTimeMs = frameTimeMs;
    m_stats.frameCount = frameCount;
    m_stats.entityCount = m_scene->GetEntityCount();
    m_stats.selectedCount = m_surface.SelectionSize();
    m_stats.consoleCount = m_surface.Console().Size();
}

CommandError EditorModel::Select(banal::ecs::Entity entity) {
    const CommandError error = m_surface.Select(entity);
    if (error == CommandError::None) RecomputeInspector();
    return error;
}

CommandError EditorModel::Deselect(banal::ecs::Entity entity) {
    const CommandError error = m_surface.Deselect(entity);
    if (error == CommandError::None) RecomputeInspector();
    return error;
}

void EditorModel::DeselectAll() {
    m_surface.DeselectAll();
    RecomputeInspector();
}

std::size_t EditorModel::SelectedCount() const { return m_surface.SelectionSize(); }

bool EditorModel::IsSelected(banal::ecs::Entity entity) const { return m_surface.IsSelected(entity); }

std::vector<banal::ecs::Entity> EditorModel::Selected() const { return m_surface.Selected(); }

CommandError EditorModel::Focus(banal::ecs::Entity entity) {
    if (!entity.IsValid()) return CommandError::EntityNotFound;
    m_focused = entity;
    RecomputeInspector();
    return CommandError::None;
}

void EditorModel::RecomputeHierarchy() { m_hierarchy = BuildHierarchy(*m_scene); }

void EditorModel::RecomputeInspector() {
    banal::ecs::Entity focused = m_focused;
    if (!focused.IsValid()) {
        const std::vector<banal::ecs::Entity>& selected = m_surface.Selected();
        if (!selected.empty()) focused = selected.front();
    }
    m_inspector = BuildInspector(*m_scene, focused);
}

} // namespace banal::editor
