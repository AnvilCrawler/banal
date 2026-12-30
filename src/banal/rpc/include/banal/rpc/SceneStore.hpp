#pragma once
// banal/rpc/SceneStore.hpp — a small named-scene store for the agent-control
// layer (spec 11 scene commands). The engine ships one active scene; this lets
// the control plane create, switch and list scenes without touching the
// renderer or the editor. Scene is move-only, so scenes live in unique_ptrs.
#include <banal/ecs/Scene.hpp>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace banal::rpc {

class SceneStore {
public:
    // Create (or reset) a named scene and make it active. Returns the scene.
    ecs::Scene& Create(const std::string& name);
    bool Has(const std::string& name) const;
    ecs::Scene& Get(const std::string& name);
    const ecs::Scene* TryGet(const std::string& name) const;
    void Remove(const std::string& name);
    // Rename the active scene: re-key the map entry, update its internal name,
    // and update the active key if it pointed at the old name.
    void Rename(const std::string& old_name, const std::string& new_name);

    const std::string& Active() const { return m_active; }
    void SetActive(const std::string& name);
    ecs::Scene& ActiveScene();
    const ecs::Scene& ActiveScene() const;
    const ecs::Scene* TryActiveScene() const;

    std::vector<std::string> Names() const;

private:
    std::map<std::string, std::unique_ptr<ecs::Scene>> m_scenes;
    std::string m_active;
};

} // namespace banal::rpc
