// banal/editor/src/Panels.cpp — the panel model implementations.
#include <banal/editor/Panels.hpp>

#include <algorithm>
#include <utility>

namespace banal::editor {

// --- hierarchy --------------------------------------------------------------

std::vector<ecs::Entity> HierarchyPanel::Entities() const {
    if (!m_scene) {
        return {};
    }
    std::vector<ecs::Entity> entities = m_scene->GetEntities();
    std::sort(entities.begin(), entities.end());
    return entities;
}

std::vector<ecs::Entity> HierarchyPanel::Roots() const {
    if (!m_scene) {
        return {};
    }
    std::vector<ecs::Entity> roots;
    for (ecs::Entity entity : Entities()) {
        if (m_scene->IsRoot(entity)) {
            roots.push_back(entity);
        }
    }
    return roots;
}

std::vector<ecs::Entity> HierarchyPanel::Children(ecs::Entity parent) const {
    if (!m_scene) {
        return {};
    }
    return m_scene->GetChildren(parent);
}

std::vector<HierarchyNode> HierarchyPanel::FlatTree() const {
    if (!m_scene) {
        return {};
    }
    std::vector<HierarchyNode> out;
    // Depth-first, roots in canonical order. Children are visited in the order
    // the scene returns them (insertion order), which is stable.
    auto visit = [&](auto& self, ecs::Entity entity, i32 depth) -> void {
        std::string name;
        if (auto* nameComponent = m_scene->GetComponent<ecs::Name>(entity)) {
            name = nameComponent->value;
        }
        out.push_back(HierarchyNode{entity, depth, std::move(name)});
        for (ecs::Entity child : m_scene->GetChildren(entity)) {
            self(self, child, depth + 1);
        }
    };
    for (ecs::Entity root : Roots()) {
        visit(visit, root, 0);
    }
    return out;
}

// --- inspector --------------------------------------------------------------

std::vector<std::string> InspectorPanel::ComponentNames() const {
    if (!m_scene || !m_focused.IsValid()) {
        return {};
    }
    return m_scene->GetComponentNames(m_focused);
}

banal::Json InspectorPanel::FieldValue(const std::string& component,
                                       const std::string& field) const {
    if (!m_scene || !m_focused.IsValid()) {
        return banal::Json();
    }
    if (!m_scene->HasComponentByName(m_focused, component)) {
        return banal::Json();
    }
    return m_scene->GetComponentField(m_focused, component, field);
}

} // namespace banal::editor
