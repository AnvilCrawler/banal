# banal — Implementation Plan

**Spec:** DESIGN.md (Banal Design Specification v0.2, index)
**Branch:** `main` · **License:** MIT · **Repo:** AnvilCrawler/banal
**Last updated:** 2026-12-31

This plan maps the phased implementation plan (M0–M17) from the spec to the
repository. Each milestone has a deliverable, acceptance criteria, and the tests
that must pass. Status is updated as work completes.

## Execution model

- Independent milestones run as **parallel subagents** on the fastest coding
  model available (polystrata/tiel-coder for large units; gpt-oss:20b fallback).
- Each subagent works in its own branch, builds, tests, and reports results.
- Milestones with dependencies (renderer↔physics↔audio↔scripting↔editor) are
  sequenced; independent scaffolds (asset, ecs, physics, audio) are parallelized.
- All work is committed to `main` after green build + tests.

## Milestones

### M0 — Project setup, engine name, repo layout
- **Spec:** Ch 01, 02
- **Status:** ✅ done
- **Deliverable:** `banal` name, CMake layout, `.clang-format`, `.gitignore`
- **Acceptance:** builds, core tests pass

### M1 — Core systems
- **Spec:** Ch 03 (types, logging, asserts, memory, app/event, time, reflection, serialization)
- **Status:** ✅ done + tested
- **Deliverable:** `src/banal/core/` with reflection registry, JSON, time, logging
- **Acceptance:** `test_core.cpp` green, ctest passes

### M2 — Asset system
- **Spec:** Ch 04 (UUID handles, .meta, managers, importers, cache, pak)
- **Status:** ✅ done + tested
- **Deliverable:** `src/banal/asset/` with `AssetHandle`, `AssetMeta`, `AssetManager`, derived-data cache
- **Acceptance:** asset load/save roundtrip test, `.meta` JSON versioned

### M3 — ECS + scene
- **Spec:** Ch 05 (EnTT, 25 components, hierarchy, scene format, prefabs)
- **Status:** ✅ done + tested
- **Deliverable:** `src/banal/ecs/` with `Scene`, `Entity`, component registry, scene JSON
- **Acceptance:** entity create/destroy, scene save/load roundtrip, deterministic update order

### M4 — Renderer
- **Spec:** Ch 06 (NVRHI/Vulkan, forward+, IBL, shadows, GTAO, HDR)
- **Status:** 🚧 in progress (NVRHI abstraction + null backend complete; real Vulkan backend increment validated on rootless Lavapipe; shader/draw pipeline still pending)
- **Deliverable:** `src/banal/renderer/` with NVRHI-style device, command buffer, resources/views, fixed pass list, null backend, and real Vulkan device path
- **Acceptance:** headless lavapipe render test, golden frame comparison
- **Note:** The renderer's acceptance criteria require the Vulkan SDK + lavapipe (the only system dependency). The original `/home/hermes` container is unprivileged, so the scaffold initially shipped a **null backend** that runs the whole pipeline on CPU. The `open_terminal` workspace now provides a rootless development host: source `~/dev-env.sh` for GCC 14.2.0, CMake 3.31.6, Ninja 1.12.1, Vulkan SDK 1.4.370.0, and Mesa Lavapipe. The real Vulkan backend implements the same `IDevice`/`ICommandBuffer`/`IResource`/`IResourceView` interfaces and is selected behind `BS_RENDERER_VULKAN`.

### M5 — Physics
- **Spec:** Ch 07 (Jolt, components, ECS sync, character controller, queries)
- **Status:** ✅ done + tested
- **Deliverable:** `src/banal/physics/` with Jolt world, `Transform`+`RigidBody`+`Collider` sync
- **Acceptance:** fixed 60 Hz step, deterministic simulation, contact callbacks

### M6 — Audio
- **Spec:** Ch 08 (miniaudio, engine, VFS, sources, listener, groups, one-shot pool)
- **Status:** ✅ done + tested
- **Deliverable:** `src/banal/audio/` with `ma_engine` hook, null backend for tests
- **Acceptance:** source play/stop, listener position, group mix

### M7 — Scripting
- **Spec:** Ch 09 (Lua 5.4 + sol2, class-table per entity, sandbox, hot reload)
- **Status:** ✅ done + tested
- **Deliverable:** `src/banal/scripting/` with Lua state, API bindings, coverage gate
- **Acceptance:** script runs, hot reload preserves state, API coverage ≥ 90%

### M8 — Editor
- **Spec:** Ch 10 (ImGui, undo, play mode) + Ch 20 (UI/UX design tokens)
- **Status:** 📦 scaffold
- **Deliverable:** `src/banal/editor/` with panels, `EditorCommand` undo, play mode on scene copy
- **Acceptance:** undo/redo, play mode isolation, no silent failures

### M9 — Agent control
- **Spec:** Ch 11 (JSON-RPC 2.0, localhost HTTP, banalctl, MCP, 110 commands)
- **Status:** 📦 scaffold complete (server + CLI + MCP + 34 default commands)
- **Deliverable:** `src/banal/rpc/` with JSON-RPC server, CLI, MCP stdio
- **Acceptance:** all 110 commands respond, token auth, headless capable — scaffold implements JSON-RPC/HTTP, token auth, MCP stdio, `banalctl`, and 34 tested commands; the remaining asset/prefab/script/physics/audio/input/screenshot/export command families are deferred to M9 completion.

### M10 — Export & packaging
- **Spec:** Ch 12 (validate → collect → cook → pak → platform layout → smoke test)
- **Status:** 🟡 Linux/headless path complete; macOS `.app` + MoltenVK packaging pending
- **Deliverable:** `banalExport`, deterministic zstd/plain `.bpak`, manifest/run scripts, copied `banalRuntime` smoke path; macOS layout remains platform-specific
- **Acceptance:** one-command export, deterministic archive/manifest, `.bpak` round-trip, and `banalRuntime --pak` load smoke test — all validated on Linux

### M11 — Testing strategy, CI, goldens, coverage gates
- **Spec:** Ch 13 (doctest, 5 test layers, FeatureTest, coverage gates, CI)
- **Status:** 📝 partial (all current ctest layers wired + GitHub Actions workflow; FeatureTest, goldens and coverage gates remain)
- **Deliverable:** test layers, FeatureTest project, CI workflow, coverage gates
- **Acceptance:** ctest all layers, coverage gates met, CI green

### M12 — Code style
- **Spec:** Ch 14 (.clang-format, .clang-tidy, .editorconfig, .gitattributes, .gitignore)
- **Status:** ✅ done
- **Deliverable:** style config, clang-tidy rules
- **Acceptance:** clang-format clean, clang-tidy clean

### M13 — AGENTS.md + skills
- **Spec:** Ch 15 (AGENTS.md, dev skills)
- **Status:** ✅ done
- **Deliverable:** AGENTS.md, SKILL.md files
- **Acceptance:** AGENTS.md followed, skills load

### M14 — Phased plan (this file)
- **Spec:** Ch 16 (M0–M17 detailed tasks)
- **Status:** 📝 in progress (PLAN.md below)
- **Deliverable:** this plan, updated per milestone

### M15 — Open questions
- **Spec:** Ch 17 (open questions with defaults)
- **Status:** ✅ documented (`docs/OpenQuestions.md`)
- **Deliverable:** `docs/OpenQuestions.md`
- **Acceptance:** all open questions and implied risks recorded with owner, recommended default, rationale, status, and spec reference

### M16 — Glossary
- **Spec:** Ch 18 (engine terms, alphabetical)
- **Status:** ✅ documented (`docs/Glossary.md`)
- **Deliverable:** `docs/Glossary.md`
- **Acceptance:** every required engine term defined alphabetically with implementation/spec reference

### M17 — Decisions & rationale
- **Spec:** Ch 19 (decisions, alternatives, reasons, consequences)
- **Status:** ✅ documented (`docs/DecisionsAndRationale.md`)
- **Deliverable:** `docs/DecisionsAndRationale.md`
- **Acceptance:** significant decisions expanded with alternatives, reasons, consequences, implementation location, and current status

## Next up

**M10 Linux export path is complete**: `banalExport` validates and collects a
project, writes a deterministic `.bpak`, manifest and run scripts, copies the
runtime, verifies the archive round-trip, and launches `banalRuntime --pak` as a
packaged smoke test. Full build and ctest are green (11/11, including `export`
and `export_runtime_smoke`).

Remaining roadmap work:

1. **M4 renderer:** shader compilation, mesh/material submission, draw execution,
   then forward+ lighting and golden frames on Lavapipe.
2. **M9 agent control:** remaining 76 specified command families.
3. **M8 editor:** real ImGui docking, inspector, hierarchy, undoable commands, and
   play mode UI.
4. **M10 macOS packaging:** `.app` layout and MoltenVK/runtime bundling.
5. **M11 testing:** doctest migration, FeatureTest, golden images, coverage gates.

## Progress log

| Date | Milestone | Action |
|------|-----------|--------|
| 2026-12-29 | M0, M1, M12, M13 | Core done, builds green |
| 2026-12-29 | M2 | ✅ done — banalasset (UUID, .meta, AssetManager, DerivedDataCache, PakPacker). 9/9 tests, ctest 3/3. Commit b850186. |
| 2026-12-29 | M3 | ✅ done — banalecs (EnTT vendored behind Scene, 25 reflected components, hierarchy, .banalscene/.banalprefab JSON, prefabs with deferred propagation). 19/19 ECS cases (388 checks) + 12/12 core, ctest 4/4 in Debug and Dist. Commit d8fcd9c. Core fixes: Json int/float coercion + float-preserving dump, Ref/Scope nullptr interop. |
| 2026-12-29 | M5 | ✅ done — banaphysics (deterministic 60Hz step, Transform<->RigidBody/Collider sync, contact handling, raycast, char-controller stub). 5/5 tests. Commit 0a09752. |
| 2026-12-29 | M6 | ✅ done — banaudio (null-backend engine, VFS hook, groups, one-shot pool, ECS sync). 5/5 tests. Commit d4fb778. |
| 2026-12-29 | M7 | ✅ done — banascript (Lua 5.4 + sol2, sandbox, watchdog, coroutines, hot-reload, ECS sync). 5/5 tests. Commit 1499b6a. |
| 2026-12-29 | M5+M6+M7 | ✅ merged into main (0a09752, 0c1c30f, b34a073). Full ctest on merged main: 7/7 passing (core, asset, ecs, audio, scripting, runtime_smoke, physics). |
| 2026-12-30 | M4 | 📦 scaffold — banalrenderer (NVRHI-style IDevice/ICommandBuffer/IResource/IResourceView + fixed 3-pass list: DepthNormalPrepass, ForwardPlus, PostHDR; null backend runs the pipeline on CPU). Builds clean, 6/6 renderer cases (82 checks) + full ctest 8/8. Real Vulkan backend deferred to a GPU/lavapipe host (the only system dependency; container is unprivileged, no root/GPU). Commit pending. |
| 2026-12-30 | M9 | 📦 scaffold complete — banalrpc (JSON-RPC/HTTP server, token auth, RPC/HTTP/MCP/CLI front-ends, shared command registry, 34 default commands). RPC IDs are exposed 1-based so JSON callers can use 0 as "missing" while raw EnTT IDs remain internal. 23/23 RPC cases (86 checks), MCP `tools/list` smoke-tested, full ctest 9/9. Remaining M9 command families deferred. |
| 2026-12-30 | M4 environment | ✅ rootless build/test host established in `open_terminal`: `. ~/dev-env.sh` enables GCC 14.2.0, CMake 3.31.6, Ninja 1.12.1, Vulkan SDK 1.4.370.0, and Mesa Lavapipe CPU driver. A full CMake+Ninja C/C++ smoke build and `vulkaninfo` passed. This unblocks the real Vulkan renderer increment. |
| 2026-12-30 | M4 Vulkan increment | ✅ real `VulkanDevice` + command-buffer clear/readback validated headless on Lavapipe. Built with `-DBS_RENDERER_VULKAN=ON`; renderer suite 7/7 cases (152 checks), including `VulkanBackendClearsAndReadsBackColorTarget`. |
| 2026-12-31 | M10 | ✅ Linux export pipeline complete: `banal_export`, `banalExport`, deterministic `.bpak` + manifest/run scripts, copied runtime, `.bpak` round-trip, and `banalRuntime --pak` smoke path. `banal_export_tests` verifies pak entries/content and byte-identical re-export; full `ctest` 11/11. |
| 2026-12-31 | M11 | 📝 GitHub Actions workflow added for null-backend build, full `ctest`, renderer suite, and runtime/editor symbol isolation. FeatureTest, doctest migration, goldens, and coverage gates remain. |
| 2026-12-31 | M15–M17 | ✅ documentation deliverables recorded: `docs/OpenQuestions.md`, `docs/Glossary.md`, and `docs/DecisionsAndRationale.md`; `docs/INDEX.md` and roadmap statuses synchronized. |

## Development environment

- Primary editable checkout: `/home/hermes/banal`.
- Rootless build/test host: `open_terminal` workspace `~/banal-work`.
- Activate the toolchain in `open_terminal`: `. "$HOME/dev-env.sh"`.
- It exposes GCC 14.2.0, CMake 3.31.6, Ninja 1.12.1, Vulkan SDK 1.4.370.0, and Mesa Lavapipe CPU. Renderer tests requiring Vulkan are built with `-DBS_RENDERER_VULKAN=ON`.

## Push status

Local `feat/vulkan-backend` is pushed to origin through `fa5e106` (Linux export
pipeline `03a9475`, docs/CI `fa5e106`) and contains the validated Vulkan renderer
increment. It is merged to `main` after review/CI. The previous pushed M9 scaffold
commit remains `328446e`.
