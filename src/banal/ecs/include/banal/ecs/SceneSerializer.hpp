#pragma once
// banal/ecs/SceneSerializer.hpp — the .banalscene file format (spec 05: JSON
// everywhere, versioned with migrations; spec 05 deterministic update order).
//
// Layout (compact on disk, keys sorted, so two saves of the same scene are
// byte-identical):
//
//   {
//     "format": "banal.scene",
//     "version": 1,
//     "settings": { "name": ..., "gravity": {...}, ... },
//     "entities": [ node, ... ],                       // roots, in file order
//     "prefabs": { "dirtySources": [ path, ... ],      // queued propagation
//                  "overrides": [ record, ... ] }      // per-field overrides
//   }
//
//   node = { "components": { "<ComponentName>": { field: value, ... }, ... },
//            "children": [ node, ... ] }
//
// Nesting *is* the hierarchy, so a scene file reads like the hierarchy panel.
// File order is the creation order, and since entities are created in that
// order and iterated in ascending identifier order, the load order, the update
// order and the save order are one and the same. That is what makes
// load → save → load reproduce both the file and the simulation.
//
// Component keys are reflection names, and the values are what the core
// reflection layer produces, so a component that serializes for a scene also
// serializes for the inspector, the RPC schema and Lua (spec 03: one registry).
//
// The node object is shared with the prefab format (spec 05), which is why
// BuildNode/ApplyNode are public.
#include <banal/core/Base.hpp>
#include <banal/core/Json.hpp>
#include <banal/core/Memory.hpp>
#include <banal/ecs/Entity.hpp>

#include <string>

namespace banal::ecs {

class Scene;

class SceneSerializer {
public:
    static constexpr const char* kFormat = "banal.scene";
    static constexpr i32 kCurrentVersion = 1;
    static constexpr const char* kExtension = ".banalscene";

    static std::string SaveToString(const Scene& scene);
    static bool SaveToFile(const Scene& scene, const std::string& path,
                           std::string* outError = nullptr);

    // Returns null on a malformed or unsupported document; `outError` says why.
    static Ref<Scene> LoadFromString(const std::string& text, std::string* outError = nullptr);
    static Ref<Scene> LoadFromFile(const std::string& path, std::string* outError = nullptr);

    // Play mode (spec 10) runs on a copy of the edited scene. Systems are engine
    // code and are deliberately not carried over: the caller adds them to the
    // copy, which is also what guarantees the copy starts from a clean slate.
    static Ref<Scene> Clone(const Scene& scene);

    // Format gate. Unknown formats and versions above kCurrentVersion are
    // rejected rather than half-read.
    static bool ValidateDocument(const Json& document, std::string* outError);
    // Migrates an older document in place (v0 → v1 today). Returns false when
    // the document cannot be upgraded.
    static bool UpgradeDocument(Json& document, std::string* outError);

    // --- node format, shared with Prefab -----------------------------------
    static Json BuildNode(const Scene& scene, Entity entity);
    // Creates `entity`'s subtree (entity included) under `parent`.
    static Entity ApplyNode(Scene& scene, const Json& node, Entity parent,
                            std::string* outError = nullptr);
};

} // namespace banal::ecs
