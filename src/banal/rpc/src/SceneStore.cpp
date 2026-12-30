#include <banal/rpc/SceneStore.hpp>

namespace banal::rpc {

ecs::Scene& SceneStore::Create(const std::string& name) {
    m_scenes[name] = std::make_unique<ecs::Scene>(name);
    m_active = name;
    return *m_scenes[name];
}

bool SceneStore::Has(const std::string& name) const {
    return m_scenes.find(name) != m_scenes.end();
}

ecs::Scene& SceneStore::Get(const std::string& name) {
    auto it = m_scenes.find(name);
    if (it == m_scenes.end()) {
        throw std::runtime_error("scene not found: " + name);
    }
    return *it->second;
}

const ecs::Scene* SceneStore::TryGet(const std::string& name) const {
    auto it = m_scenes.find(name);
    return it == m_scenes.end() ? nullptr : it->second.get();
}

void SceneStore::Remove(const std::string& name) {
    if (name == m_active) {
        throw std::runtime_error("cannot remove the active scene: " + name);
    }
    m_scenes.erase(name);
}

void SceneStore::Rename(const std::string& old_name, const std::string& new_name) {
    auto it = m_scenes.find(old_name);
    if (it == m_scenes.end()) {
        throw std::runtime_error("scene not found: " + old_name);
    }
    if (m_scenes.find(new_name) != m_scenes.end()) {
        throw std::runtime_error("scene already exists: " + new_name);
    }
    it->second->SetName(new_name);
    m_scenes[new_name] = std::move(it->second);
    m_scenes.erase(it);
    if (m_active == old_name) {
        m_active = new_name;
    }
}

void SceneStore::SetActive(const std::string& name) {
    if (!Has(name)) {
        throw std::runtime_error("scene not found: " + name);
    }
    m_active = name;
}

ecs::Scene& SceneStore::ActiveScene() {
    auto it = m_scenes.find(m_active);
    if (it == m_scenes.end()) {
        throw std::runtime_error("no active scene");
    }
    return *it->second;
}

const ecs::Scene& SceneStore::ActiveScene() const {
    const auto it = m_scenes.find(m_active);
    if (it == m_scenes.end()) {
        throw std::runtime_error("no active scene");
    }
    return *it->second;
}

const ecs::Scene* SceneStore::TryActiveScene() const {
    return TryGet(m_active);
}

std::vector<std::string> SceneStore::Names() const {
    std::vector<std::string> names;
    names.reserve(m_scenes.size());
    for (const auto& [name, /*scene*/ _] : m_scenes) {
        names.push_back(name);
    }
    return names;
}

} // namespace banal::rpc
