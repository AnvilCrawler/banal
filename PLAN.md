# banal — Implementation Plan

**Spec:** DESIGN.md (Banal Design Specification v0.2, index)  
**Branch:** `main` (integrated from `feat/m10-macos-rebased`) · **License:** MIT · **Repo:** AnvilCrawler/banal  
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
- All work is committed to an integration branch after green build + tests, then
  merged to `main` after review/CI.

## Integrated validation (2026-12-31)

- Null backend: full `ctest` **14/14**; doctest **140 cases / 1679 assertions**.
  Renderer suite: **7 cases / 97 assertions** (null backend).
- Vulkan/Lavapipe: full `ctest` **14/14**; doctest **142 cases / 1679 assertions**.
  Renderer suite: **9 cases / 97 assertions** (Vulkan backend).
- Coverage: production line **6802/7988 = 85.15%**, function **1310/1551 = 84.46%**,
  branch **7161/15539 = 46.08%**; gates **80% / 80% / 40%** pass.
- Coverage runner note: it skips source paths containing `.worktrees`, so run the
  report from a checkout whose path has no `.worktrees` segment (and set `GCOV`
  when the toolchain's `gcov` is not already on `PATH`).
- Runtime/editor separation: `banalRuntime` contains no `banal::editor` symbols.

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
- **Status:** ✅ headless acceptance complete + tested: device, command buffer, resources/views, shader compilation,
  graphics pipeline, material descriptors, draw execution, and CPU-vs-GPU golden comparisons. Advanced
  forward+, IBL, shadow, GTAO and HDR algorithms are deferred follow-ons beyond the headless milestones.
- **Deliverable:** `src/banal/renderer/` with NVRHI-style device, command buffer, resources/views, fixed pass list, null backend, and real Vulkan device path
- **Acceptance:** ✅ headless Lavapipe render test and golden frame comparison
- **Note:** The renderer validation uses the rootless `open_terminal` host: source `~/dev-env.sh` for GCC 14.2.0,
  CMake 3.31.6, Ninja 1.12.1, Vulkan SDK 1.4.370.0, and Mesa Lavapipe. The real Vulkan backend implements the same
  `IDevice`/`ICommandBuffer`/`IResource`/`IResourceView` interfaces and is selected behind `BS_RENDERER_VULKAN`.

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
- **Status:** ✅ headless command/play-mode surface complete + tested; interactive ImGui UI remains
- **Deliverable:** `src/banal/editor/` with `EditorCommand`, bounded transaction history, selection,
  hierarchy/inspector/console view models, `SceneEditor` facade, and `PlayModeController` play mode on a scene copy
- **Acceptance:** ✅ 27 editor cases / 216 assertions; undo/redo, redo invalidation on a new command,
  bounded history, play-mode isolation, typed errors and meaningful console logging

### M9 — Agent control
- **Spec:** Ch 11 (JSON-RPC 2.0, localhost HTTP, banalctl, MCP, 110 commands)
- **Status:** ✅ done + tested (110/110 default commands)
- **Deliverable:** `src/banal/rpc/` with JSON-RPC server, CLI, MCP stdio and the 110 default command families
- **Acceptance:** ✅ 33 RPC cases / 482 assertions; command registry, authentication, batching, MCP tool listing,
  `commands.list`, CLI listing and headless execution

### M10 — Export & packaging
- **Spec:** Ch 12 (validate → collect → cook → pak → platform layout → smoke test)
- **Status:** ✅ Linux export complete and validated; headless macOS `.app` layout validated; Apple runtime/MoltenVK CI remains
- **Deliverable:** `banalExport`, deterministic zstd/plain `.bpak`, manifest/run scripts, copied `banalRuntime`, and macOS bundle layout export
- **Acceptance:** ✅ one-command export, deterministic archive/manifest, `.bpak` round-trip, Linux runtime smoke test, and macOS bundle structure checks

### M11 — Testing strategy, CI, goldens, coverage gates
- **Spec:** Ch 13 (doctest, 5 test layers, FeatureTest, coverage gates, CI)
- **Status:** ✅ done + tested
- **Deliverable:** doctest test layers, FeatureTest project, CI workflow, coverage gates and golden images
- **Acceptance:** ✅ `ctest` 14/14 in null and Vulkan configurations, feature suite, runtime symbol isolation,
  and production coverage gates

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
- **Status:** ✅ maintained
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

The integrated branch has completed the headless acceptance criteria for M0–M11.
The follow-on deferred work is now planned as M12–M15:

### M12 — Full lighting stack
- **Spec:** Ch 06 (forward+, IBL, shadows, GTAO, HDR)
- **Status:** 📋 planned
- **Deliverable:** additional passes on the fixed pass list — directional shadow
  depth pass with PCF, forward+ cluster-less multi-light PBR (Cook-Torrance) main
  pass, HDR RGBA16F target, analytic-sky IBL (split-sum approximation), GTAO
  ambient occlusion, and ACES tonemap + bloom composite pass. All shaders stay on
  the runtime GLSL→SPIR-V compile path.
- **Acceptance:** deterministic scene-level goldens (Lavapipe) at test resolution
  plus null-backend feature checks; full existing suite stays green on both builds.

### M13 — Windowing & swapchain
- **Spec:** Ch 06 (NVRHI-adjacent window/swapchain), Ch 21 (platform)
- **Status:** 📋 planned
- **Deliverable:** `IWindow` abstraction with a GLFW/X11 backend and a null stub,
  Vulkan swapchain creation/resize/present in the Vulkan device under
  `BS_RENDERER_WINDOWING`, and `banalRuntime` opening a window when one is
  available.
- **Acceptance:** headless-under-Xvfb test creates window + swapchain on Lavapipe,
  renders and presents a frame, golden readback matches; windowless CI unchanged.

### M14 — Interactive editor UI
- **Spec:** Ch 10 (ImGui docking/hierarchy/inspector/console), Ch 20 (UI/UX tokens)
- **Status:** 📋 planned
- **Deliverable:** Dear ImGui vendored, `banal::ui` inside the editor drawing
  hierarchy/inspector/console/asset-browser windows from the existing view models;
  ImGui draw lists rendered through banal's own renderer; `banalEditor` gains a
  windowed mode (M13) while the headless command surface remains the test path.
- **Acceptance:** headless ImGui frame build (NewFrame→Render→ImDrawData) matches
  view-model state in tests; windowed editor smoke test under Xvfb; runtime keeps
  zero editor/UI symbols.

### M15 — Apple runtime CI
- **Spec:** Ch 21 (platform support / CI)
- **Status:** 📋 planned
- **Deliverable:** GitHub Actions `macos-14` workflow: build, ctest,
  `banalExport --platform macos`, then execute the generated `.app` binary
  headless (3-frame smoke) as real Apple-runtime verification.
- **Acceptance:** green workflow run on `main` with the bundle launched on
  arm64 macOS.

Integration order: M15 first (independent), M12 before M13 in the renderer,
M14 lands on top of M13's window for its windowed mode.

## Progress log

| Date | Milestone | Action |
|------|-----------|--------|
| 2026-12-29 | M0, M1, M12, M13 | Core done, builds green |
| 2026-12-29 | M2 | ✅ done — banalasset (UUID, .meta, AssetManager, DerivedDataCache, PakPacker). 9/9 tests, ctest 3/3. Commit b850186. |
| 2026-12-29 | M3 | ✅ done — banalecs (EnTT vendored behind Scene, 25 reflected components, hierarchy, .banalscene/.banalprefab JSON, prefabs with deferred propagation). 19/19 ECS cases (390 checks) + 12/12 core, ctest 4/4 in Debug and Dist. Commit d8fcd9c. |
| 2026-12-29 | M5 | ✅ done — banaphysics (deterministic 60Hz step, Transform<->RigidBody/Collider sync, contact handling, raycast, char-controller stub). 5/5 tests. Commit 0a09752. |
| 2026-12-29 | M6 | ✅ done — banaudio (null-backend engine, VFS hook, groups, one-shot pool, ECS sync). 5/5 tests. Commit d4fb778. |
| 2026-12-29 | M7 | ✅ done — banascript (Lua 5.4 + sol2, sandbox, watchdog, coroutines, hot-reload, ECS sync). 5/5 tests. Commit 1499b6a. |
| 2026-12-29 | M5+M6+M7 | ✅ merged into main. Full ctest on merged main: 7/7 passing. |
| 2026-12-30 | M4 | 📦 scaffold — banalrenderer (NVRHI-style interfaces, fixed 3-pass list, null CPU backend). 6/6 renderer cases + full ctest 8/8. |
| 2026-12-30 | M4 environment | ✅ rootless build/test host established in `open_terminal`: GCC 14.2.0, CMake 3.31.6, Ninja 1.12.1, Vulkan SDK 1.4.370.0, Mesa Lavapipe CPU driver. |
| 2026-12-30 | M4 Vulkan increment | ✅ real `VulkanDevice` + command-buffer clear/readback validated headless on Lavapipe. Renderer suite 7/7 cases (152 checks). |
| 2026-12-30 | M9 | 📦 scaffold complete — JSON-RPC/HTTP server, token auth, RPC/HTTP/MCP/CLI front-ends, shared registry and 34 default commands. Full ctest 9/9. |
| 2026-12-31 | M4 | ✅ shader/pipeline/draw increment — SPIR-V shader compilation, graphics pipeline creation, material descriptors and draw execution on Lavapipe. Commits acd0a1e, b0bd5d4 and the integrated CPU-vs-GPU golden test. |
| 2026-12-31 | M8 | ✅ headless editor command surface — commands, bounded transaction history, selection, hierarchy/inspector/console view models, SceneEditor and PlayModeController. 27 cases / 216 checks. |
| 2026-12-31 | M9 | ✅ complete default command set — all 110 specified default commands are registered and exercised by RPC/MCP/CLI tests. |
| 2026-12-31 | M10 | ✅ Linux and headless macOS export — deterministic `.bpak`, manifest/run scripts, copied runtime, runtime smoke, and macOS `.app` layout checks. |
| 2026-12-31 | M11 | ✅ full testing strategy — doctest v2.4.11, 14 ctest targets, FeatureTest, null/Vulkan goldens, coverage gates and GitHub Actions. Full validation: 140 cases / 1679 assertions null; 142 cases / 1679 assertions Vulkan. |
| 2026-12-31 | M15–M17 | ✅ documentation deliverables recorded: `docs/OpenQuestions.md`, `docs/Glossary.md`, and `docs/DecisionsAndRationale.md`; `docs/INDEX.md` and roadmap statuses synchronized. |
| 2026-12-31 | Docs | ✅ `README.md` synchronized with the integrated M0–M11 status: null backend **14/14** ctest, **140 cases / 1679 assertions**; partial renderer/editor/export and platform-CI boundaries made explicit. |

## Development environment

- Primary editable checkout: `/home/hermes/banal`.
- Rootless build/test host: `open_terminal` worktree `~/banal-m11-testing`.
- Activate the toolchain in `open_terminal`: `. "$HOME/dev-env.sh"`.
- It exposes GCC 14.2.0, CMake 3.31.6, Ninja 1.12.1, Vulkan SDK 1.4.370.0, and Mesa Lavapipe CPU.
- Validation commands:
  - Null: configure/build `build-null` with `-DBS_RENDERER_VULKAN=OFF`, then run `ctest`.
  - Vulkan: configure/build `build-vulkan` with `-DBS_RENDERER_VULKAN=ON`, then run `ctest`.
  - Coverage: `./scripts/coverage.sh build-coverage`.

## Push status

`integrate/banal-validation` contained the validated M4, M8, M10 and M11 stack.
It was pushed to `origin/feat/m10-macos-rebased` at `bde949f`, then merged into
`main` with merge commit `a4739e1`. The merge commit was revalidated with null
`ctest` 14/14, Vulkan/Lavapipe `ctest` 14/14, coverage gates passing, and an
editor-free `banalRuntime`.
