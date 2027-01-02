#pragma once
// banal/ecs/Prefab.hpp — a prefab: a subtree saved as an asset (spec 05).
//
// Scope for this milestone (spec 05 "prefabs: deferred propagation, basic
// prefab asset now"):
//   * a prefab is a JSON asset holding one node tree (name, components,
//     children) in exactly the format the scene file uses for entities, so what
//     the editor shows and what the file stores are the same shape;
//   * scenes instantiate a prefab and tag the whole subtree, which makes
//     per-field override tracking and "revert to prefab" possible;
//   * propagation is deferred: a changed source never rewrites instances on the
//     spot, it is queued and applied by Scene::PropagatePrefabs (run at the end
//     of Scene::Update). Nested prefabs are not supported in 1.0.
//
// Prefabs are data-only: they do not own entities or know which scenes use
// them. Scene owns instances and overrides.
#include <banal/core/Base.hpp>
#include <banal/core/Json.hpp>
#include <banal/core/Memory.hpp>
#include <banal/ecs/Entity.hpp>

#include <string>

namespace banal::ecs {

class Scene;

class Prefab {
public:
    static constexpr const char* kFormat = "banal.prefab";
    static constexpr i32 kCurrentVersion = 1;
    static constexpr const char* kExtension = ".banalprefab";

    Prefab() = default;
    Prefab(Json document, std::string assetPath)
        : m_document(std::move(document)), m_assetPath(std::move(assetPath)) {}

    // Capture a scene subtree as a prefab. PrefabInstance components are
    // stripped: the captured nodes become the source, not an instance of
    // something else (no prefab nesting in 1.0).
    static Ref<Prefab> Capture(const Scene& scene, Entity root, const std::string& assetPath);

    static Ref<Prefab> LoadFromFile(const std::string& path, std::string* outError = nullptr);
    static Ref<Prefab> Parse(const std::string& text, const std::string& assetPath,
                             std::string* outError = nullptr);

    bool SaveToFile(const std::string& path, std::string* outError = nullptr) const;
    // Compact, key-sorted, so two saves of the same prefab compare equal.
    std::string Dump() const;

    bool IsValid() const { return m_document.isObject(); }
    const std::string& GetAssetPath() const { return m_assetPath; }
    void SetAssetPath(const std::string& path) { m_assetPath = path; }
    const std::string& GetName() const;
    void SetName(const std::string& name);
    i32 GetVersion() const;

    const Json& GetDocument() const { return m_document; }
    const Json& GetRootNode() const;
    // Nodes in the subtree, including the root (used by tests and the editor).
    std::size_t CountNodes() const;

private:
    // {"format":"banal.prefab","version":1,"name":"...","assetPath":"...",
    //  "root":{ node }} — the node format is shared with the scene file.
    Json m_document;
    std::string m_assetPath;
};

} // namespace banal::ecs
