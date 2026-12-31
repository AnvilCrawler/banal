# banal — specification → implementation index

Maps the design spec chapters to the repository. **Done** = implemented and
covered by unit tests in `src/banal/core`. **Scaffold** = directory + CMake
wired, implementation pending its milestone. **Pending** = not started.

| Ch. | Topic | Status | Path |
|----|-------|--------|------|
| 01 | Goals, architecture, configs, main loop, headless | done (core loop) | `src/banal/core/src/App.cpp` |
| 02 | Repository layout, CMake, deps, platforms | done | `CMakeLists.txt`, `cmake/` |
| 03 | Core systems: types, logging, asserts, memory, app/event, time, reflection, serialization | **done + tested** | `src/banal/core/` |
| 04 | Asset system (UUID, .meta, cache, pak) | **done + tested** | `src/banal/asset/` |
| 05 | ECS + scene (EnTT, 25 components, prefabs) | **done + tested** | `src/banal/ecs/` |
| 06 | Renderer (NVRHI/Vulkan, forward+, IBL, shadows, GTAO, HDR) | partial (null + Vulkan shader/pipeline/draw and goldens complete; advanced lighting pending) | `src/banal/renderer/` |
| 07 | Physics (Jolt, sync, character controller) | **done + tested** | `src/banal/physics/` |
| 08 | Audio (miniaudio) | **done + tested** | `src/banal/audio/` |
| 09 | Scripting (Lua 5.4 + sol2) | **done + tested** | `src/banal/scripting/` |
| 10 | Editor (ImGui, undo, play mode) | partial (headless command/history/selection/panels/play-mode complete; ImGui UI pending) | `src/banal/editor/` |
| 11 | Agent control (JSON-RPC, banalctl, MCP) | **done + tested** (110/110 commands) | `src/banal/rpc/` |
| 12 | Export & packaging | partial (Linux + headless macOS `.app` layout complete; Apple runtime CI pending) | `src/banal/export/`, `src/export-app/` |
| 13 | Testing strategy, CI, goldens, coverage gates | **done + tested** (doctest, feature, goldens, coverage gates, CI) | `tests/`, `.github/workflows/ci.yml` |
| 14 | Code style | done | `.clang-format`, `.clang-tidy`, `.editorconfig` |
| 15 | AGENTS.md + skills | done | `AGENTS.md` |
| 16 | Phased plan M0–M17 | tracked | `PLAN.md` |
| 17 | Open questions | documented | `docs/OpenQuestions.md` |
| 18 | Glossary | documented | `docs/Glossary.md` |
| 19 | Decisions & rationale | documented | `docs/DecisionsAndRationale.md` |
| 20 | Editor UI/UX | pending | `docs/` |

## Notes

- The reflection registry (03) is the linchpin: it is designed to drive the
  inspector (10), Lua field access (09) and RPC schemas (11) without reimplementation.
  Those layers consume the same `TypeReflection`/`FieldReflection` API the core
  already exposes.
- `BS_DIST` config (01) compiles out asserts and gates editor/RPC; the core
  respects it.
- EnTT (05) is vendored as a single header in `third_party/single_file/entt/` and
  fetched only when that file is missing (`cmake/ThirdParty.cmake`), so
  configuring needs no network. It stays behind `Scene`/`Entity`: `Scene.hpp` is
  the only file in the repository that includes `<entt/entt.hpp>`, which keeps
  the backend swappable.
- Scene (`.banalscene`) and prefab (`.banalprefab`) files are versioned JSON
  (`"format"` + `"version"`), written through the same reflection registry the
  inspector and RPC will use, so a component field is serialized exactly once.
  Prefab propagation is deferred: edits to a prefab file mark its instances
  dirty and are applied on demand (`Scene::ApplyPendingPrefabChanges`).
