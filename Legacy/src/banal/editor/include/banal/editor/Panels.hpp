#pragma once
// banal/editor/Panels.hpp — the headless panel models (spec 10 + spec 20).
//
// The real editor renders these panels with ImGui; here they are plain data
// models so the same hierarchy/inspector/console behaviour is deterministic and
// unit-testable without a display. Each panel reads from the scene it is bound
// to, so it always reflects the current edit state.
#include <banal/core/Base.hpp>
#include <banal/core/Logging.hpp>
#include <banal/core/Json.hpp>
#include <banal/ecs/ECS.hpp>

#include <deque>
#include <string>
#include <vector>

namespace banal::editor {

namespace ecs = banal::ecs;

// --- console ----------------------------------------------------------------

// One line in the console panel.
struct ConsoleEntry {
    banal::LogLevel level;
    std::string message;
    u64 sequence; // monotonically increasing, so entries are strictly ordered
};

// A bounded ring buffer of log lines. Newer entries overwrite the oldest once
// kMaxEntries is reached, so a long session cannot grow unbounded.
class ConsolePanel {
public:
    static constexpr std::size_t kMaxEntries = 512;

    void Log(banal::LogLevel level, const std::string& message) {
        m_entries.push_back(ConsoleEntry{level, std::move(message), m_sequence++});
        if (m_entries.size() > kMaxEntries) {
            m_entries.pop_front();
        }
    }

    void Error(const std::string& message) { Log(banal::LogLevel::Error, message); }
    void Warn(const std::string& message) { Log(banal::LogLevel::Warn, message); }
    void Info(const std::string& message) { Log(banal::LogLevel::Info, message); }

    std::vector<ConsoleEntry> Entries() const {
        return std::vector<ConsoleEntry>(m_entries.begin(), m_entries.end());
    }
    std::size_t Size() const { return m_entries.size(); }
    void Clear() {
        m_entries.clear();
        m_sequence = 0;
    }
    u64 LastSequence() const { return m_sequence; }

    std::size_t CountByLevel(banal::LogLevel level) const {
        std::size_t count = 0;
        for (const ConsoleEntry& entry : m_entries) {
            if (entry.level == level) {
                ++count;
            }
        }
        return count;
    }

private:
    std::deque<ConsoleEntry> m_entries;
    u64 m_sequence = 0;
};

// --- hierarchy ------------------------------------------------------------

// One row of the flattened hierarchy tree.
struct HierarchyNode {
    ecs::Entity entity;
    i32 depth;      // 0 = root, increasing with nesting
    std::string name;
};

// The hierarchy panel: the scene's entities as a tree, in canonical order.
class HierarchyPanel {
public:
    // Bind to the scene the panel should reflect. The pointer must stay valid
    // for the panel's lifetime (the command surface owns the scene).
    void SetScene(const ecs::Scene* scene) { m_scene = scene; }
    const ecs::Scene* Scene() const { return m_scene; }

    bool Empty() const { return !m_scene || m_scene->GetEntityCount() == 0; }

    // All entities in canonical (ascending id) order.
    std::vector<ecs::Entity> Entities() const;
    // Root entities (no parent), canonical order.
    std::vector<ecs::Entity> Roots() const;
    // Direct children of `parent`, in insertion order.
    std::vector<ecs::Entity> Children(ecs::Entity parent) const;

    // The hierarchy as a flat, indented list — what the panel actually draws.
    std::vector<HierarchyNode> FlatTree() const;

private:
    const ecs::Scene* m_scene = nullptr;
};

// --- inspector ------------------------------------------------------------

// The inspector shows the focused entity's components and lets the user read
// (and, in the real editor, edit) their fields.
class InspectorPanel {
public:
    void SetScene(const ecs::Scene* scene) { m_scene = scene; }
    const ecs::Scene* Scene() const { return m_scene; }

    void Focus(ecs::Entity entity) { m_focused = entity; }
    void Clear() { m_focused = ecs::Entity(); }
    bool HasFocus() const { return m_focused.IsValid(); }
    ecs::Entity Focused() const { return m_focused; }

    // Names of the focused entity's components, in registry (sorted) order.
    std::vector<std::string> ComponentNames() const;
    // The current value of one field of one component of the focused entity;
    // null Json when the entity, component or field is missing.
    banal::Json FieldValue(const std::string& component, const std::string& field) const;

private:
    const ecs::Scene* m_scene = nullptr;
    ecs::Entity m_focused;
};

} // namespace banal::editor
