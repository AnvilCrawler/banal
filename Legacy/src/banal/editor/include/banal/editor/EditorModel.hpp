#pragma once
// banal/editor/EditorModel.hpp — the headless-testable editor model (spec 10, M14).
//
// This is the plain-C++ view of the editor that the ImGui panels render. It owns
// the command surface and derives the hierarchy / inspector / stats views the
// panels draw. It contains NO ImGui types so it can be unit-tested headless; the
// ImGui host (EditorHost) calls into it and never touches the surface directly.
#include <banal/core/Base.hpp>
#include <banal/ecs/Entity.hpp>
#include <banal/ecs/Scene.hpp>

#include <banal/editor/EditorCommandSurface.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace banal::editor {

// One row of the hierarchy panel: an entity, its depth in the tree, its name.
struct HierarchyRow {
    banal::ecs::Entity entity;
    int depth = 0;
    std::string name;
};

// One editable field of the inspector panel: which component + field it is, the
// label, and the current value as display text.
struct InspectorField {
    std::string component;
    std::string field;
    std::string label;
    std::string text;
};

// A live snapshot of the editor stats the stats panel shows.
struct EditorStats {
    double frameTimeMs = 0.0;
    std::size_t frameCount = 0;
    std::size_t entityCount = 0;
    std::size_t selectedCount = 0;
    std::size_t consoleCount = 0;
};

// The editor model. Holds the command surface and derives the panel views.
//
// The model is the single source of truth the panels render: ImGui draw code
// calls Hierarchy()/Inspector()/Stats() and routes user input through Select()/
// Deselect()/Focus(). Nothing in this header knows ImGui exists.
class EditorModel {
public:
    explicit EditorModel(Ref<banal::ecs::Scene> scene);

    // Recompute the derived views + stats for one frame. frameTimeMs is the
    // previous frame's duration; frameCount is the running frame counter.
    void Update(double frameTimeMs, std::size_t frameCount);

    // The command surface the model drives (edit-mode commands go through here).
    EditorCommandSurface& Surface() { return m_surface; }
    const EditorCommandSurface& Surface() const { return m_surface; }

    // Derived panel views (valid after Update()).
    const std::vector<HierarchyRow>& Hierarchy() const { return m_hierarchy; }
    const std::vector<InspectorField>& Inspector() const { return m_inspector; }
    const EditorStats& Stats() const { return m_stats; }

    // Selection state (plain, unit-testable). Selecting/deselecting a dead
    // entity is a typed failure, not a silent no-op.
    CommandError Select(banal::ecs::Entity entity);
    CommandError Deselect(banal::ecs::Entity entity);
    void DeselectAll();
    std::size_t SelectedCount() const;
    bool IsSelected(banal::ecs::Entity entity) const;
    std::vector<banal::ecs::Entity> Selected() const;

    // The inspector focuses on one entity; when none is focused it falls back to
    // the lowest-id selected entity.
    CommandError Focus(banal::ecs::Entity entity);
    banal::ecs::Entity Focused() const { return m_focused; }

private:
    void RecomputeHierarchy();
    void RecomputeInspector();

    Ref<banal::ecs::Scene> m_scene;
    EditorCommandSurface m_surface;
    std::vector<HierarchyRow> m_hierarchy;
    std::vector<InspectorField> m_inspector;
    EditorStats m_stats;
    banal::ecs::Entity m_focused;
};

} // namespace banal::editor
