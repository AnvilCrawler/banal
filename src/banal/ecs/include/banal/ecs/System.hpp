#pragma once
// banal/ecs/System.hpp — the per-frame behaviour unit (spec 05 update order).
//
// A System is engine code (transform propagation, physics sync, script tick),
// not per-entity data. Scenes own their systems and run them in a fixed order:
// ascending priority, ties broken by the order they were added. Entity order
// inside a system is fixed too (Scene::ForEach), so a frame is reproducible.
#include <banal/core/Base.hpp>

namespace banal::ecs {

class Scene;

class System {
public:
    virtual ~System() = default;

    // Shown in the profiler, the editor's system panel and test failures.
    virtual const char* GetName() const = 0;

    // Lower priority runs earlier. The built-in phases use the -1000s so user
    // systems (default 0) always run after them.
    virtual i32 GetPriority() const { return 0; }

    virtual void OnAttach(Scene& /*scene*/) {}
    virtual void OnDetach(Scene& /*scene*/) {}

    virtual void Update(Scene& scene, f32 deltaTime) = 0;

    // Set by Scene::AddSystem as the deterministic tie-breaker for equal
    // priorities; callers should not touch it.
    void SetSequence(u64 sequence) { m_sequence = sequence; }
    u64 GetSequence() const { return m_sequence; }

private:
    u64 m_sequence = 0;
};

// Conventional phases (spec 05). Kept as constants so subsystems pick the same
// slot instead of inventing their own numbers.
namespace SystemPriority {
inline constexpr i32 Transform = -1000; // world transform propagation
inline constexpr i32 Input = -800;
inline constexpr i32 Script = -500;   // Lua update
inline constexpr i32 Physics = -200;  // Jolt step + push
inline constexpr i32 Gameplay = 0;
inline constexpr i32 Animation = 200;
inline constexpr i32 Audio = 400;
inline constexpr i32 Sync = 800;   // physics pull, camera follow
inline constexpr i32 Rendering = 1000; // build draw list
} // namespace SystemPriority

} // namespace banal::ecs
