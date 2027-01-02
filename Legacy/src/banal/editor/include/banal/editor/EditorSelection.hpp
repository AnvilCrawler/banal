#pragma once
// banal/editor/EditorSelection.hpp — the set of selected entities (spec 10).
//
// Selection is a plain set keyed by entity id, kept sorted so the selected list
// is in canonical (ascending id) order everywhere it is read — the inspector,
// the console and tests all see the same order.
#include <banal/ecs/Entity.hpp>

#include <set>
#include <vector>

namespace banal::editor {

class EditorSelection {
public:
    void Select(ecs::Entity entity) { m_selection.insert(entity); }
    void Deselect(ecs::Entity entity) { m_selection.erase(entity); }
    void DeselectAll() { m_selection.clear(); }

    bool IsSelected(ecs::Entity entity) const {
        return m_selection.find(entity) != m_selection.end();
    }
    std::vector<ecs::Entity> Selected() const {
        return std::vector<ecs::Entity>(m_selection.begin(), m_selection.end());
    }
    std::size_t Size() const { return m_selection.size(); }
    bool Empty() const { return m_selection.empty(); }
    const std::set<ecs::Entity>& Raw() const { return m_selection; }

private:
    std::set<ecs::Entity> m_selection;
};

} // namespace banal::editor
