# Banal — Implementation Plan

**Requirements:** [Docs/REQUIREMENTS.md](Docs/REQUIREMENTS.md) (takes precedence) · **Spec:** [DESIGN.md](DESIGN.md) and [Docs/design/](Docs/design/) · **Development guide:** [AGENTS.md](AGENTS.md)  
**Branch:** `main` · **License:** MIT · **Repo:** AnvilCrawler/banal  
**Last updated:** 2027-01-02

[Chapter 16](Docs/design/16-ImplementationPlan.md) is the plan: it defines every task,
its acceptance criteria and its tests. This file only tracks where **this
repository** stands against it. Milestone numbers here are chapter 16's.

A milestone is done only when its chapter 16 acceptance criteria are met and its
named tests pass on all three platforms.

## Where the project stands

The engine is being rebuilt to the spec from M0. The new tree (`Banal/`, `Editor/`,
`Runtime/`, `Tools/`, `Tests/`) holds the build, the dependencies and the test
harness, and no engine features yet.

`Legacy/` holds the engine it replaces. Its foundations work, but **it cannot make
a playable game**: its runtime runs three frames and exits with no window, renderer,
physics, audio or scripts attached. It keeps building, with its own CI workflow,
until its parts are replaced. The two status tables below describe what can be
ported from it.

### Validation of `Legacy/` at `bf68926`

| Build | Result |
|---|---|
| Linux, null renderer | CI passes |
| Linux, coverage gates (80% line / 80% function / 40% branch) | CI passes |
| Linux, Vulkan (Lavapipe) + windowing + ImGui | CI passes; 19/19 `ctest`; validation layers clean in the graphics tests |
| Windows (MSVC), null renderer | 16/17 locally; the shader test needs `glslang`; no CI |
| macOS | **Never run**: recent jobs were not given a GitHub Mac runner |

## Requirements status

| Requirement | Status |
|---|---|
| Static core library; separate editor and runtime | ✅ Done |
| ECS with authored entities and components | ✅ Done |
| Lua controls, creates and destroys entities in the update loop | 🟡 Tests and agent play mode only, not exported games |
| Scripts spawn prefabs | ❌ Missing |
| miniaudio | 🟡 Engine code exists; no program opens an audio device |
| GLFW | 🟡 Opens a window for the editor; unused by games |
| NVRHI | ❌ Missing: custom "NVRHI-style" Vulkan layer |
| glm | ❌ Missing |
| glTF import with materials and textures | ❌ Missing |
| PBR materials | 🟡 Scalar values only, no textures |
| IBL with HDRIs | ❌ Missing: fixed sky/ground colours |
| Soft shadow maps | 🟡 One directional map with PCF |
| SSAO, HDR, tonemapping | 🟡 Basic GTAO, bloom and ACES, seen only through a fixed camera |
| 3D physics, scriptable | ❌ Missing: stand-in with a floor at y=0, no body-to-body collision |
| Editor gizmos; components authored in the editor | ❌ Missing: the window lists entities and fields read-only |
| AI agents can build a game such as Tetris unaided | ❌ Not possible yet |
| Export a distributable game | 🟡 Packages correctly; the game does not run |
| Test scene covering every component and the whole script API | ❌ Missing |
| Hazel code style | ❌ Code does not follow `.clang-format`; CI does not check |
| `AGENTS.md` and skills | 🟡 Guide added; it describes the target repository. The skills are specified in chapter 15 but not written |
| Windows, macOS and Linux | 🟡 Linux only in CI |

## Milestone status

No milestone is complete. Chapter 13 requires 707 named tests and none exists under
its required name yet, although many behaviours are tested under other names.

| Milestone | Status | Already here | Main gaps |
|---|---|---|---|
| M0 Foundations | 🟡 | Everything except proof from CI; see below | Green CI on all three platforms |
| M1 Core | 🟡 | Logging, JSON, reflection, app loop, pak | `Result`, windows and input, VFS, thread pool, file watcher, crash handler, glm |
| M2 Vulkan/NVRHI | ❌ | Custom Vulkan device, GLSL shaders, golden tests, Lavapipe CI | NVRHI, HLSL with ShaderMake, real swapchain with resize, macOS go/no-go |
| M3 ECS and scene | 🟡 | EnTT scenes, hierarchy, serialization | Spec component set and file format, fuzz corpus, runtime stage order |
| M4 Assets | 🟡 | Handles, `.meta`, cache | Importers for textures, glTF, materials, fonts and audio; hot reload |
| M5 Forward+ PBR | 🟡 | PBR pass, 8 lights, fixed camera | `RenderScene` from the ECS, clustered lights, textures, transparency |
| M6 IBL | ❌ | — | All of it |
| M7 Shadows | 🟡 | One directional map with PCF | Cascades, PCSS, spot and point shadows |
| M8 Post-processing | 🟡 | Basic GTAO, bloom, ACES | Auto exposure, other tonemappers, FXAA, debug views |
| M9 Editor | 🟡 | Commands, undo, play mode, a read-only window | Docking, viewport, gizmos, editable panels, projects, autosave |
| M10 Agent control | 🟡 | 110 commands over MCP stdio | Spec command set, hosted server, `BanalCTL` subcommands, real screenshots |
| M11 Scripting | 🟡 | Lua sandbox, watchdog, hot reload | Spec API and class model, input, test runner, FeatureTest project |
| M12 Physics | ❌ | Stand-in: a floor at y=0 | Jolt and everything built on it |
| M13 Audio | 🟡 | miniaudio engine, null-device tests | Real device in a program, Lua API |
| M14 Prefabs and UI | 🟡 | Prefab files and propagation | Lua instantiation, spec overrides, text and UI |
| M15 Export | 🟡 | Validate, pak, layouts, smoke test | A runtime that plays the game, cooking, icons, Dist strip check |
| M16 Hardening | ❌ | — | All of it |
| M17 Tetris by an agent | ❌ | — | All of it |

### M0 in detail

Verified on 2027-01-02, with no compiler warnings in first-party code:

| Check | Windows (MSVC 14.51) | Ubuntu 24.04 (GCC 13) |
|---|---|---|
| `debug` and `release` build; unit tests (5) | ✅ | ✅ |
| `dist` build and editor-symbol check | ✅ | ✅ |
| `asan` build and unit tests | not applicable | ✅ |
| Rebuild with downloads disabled | ✅ | not run |
| `run_all_tests`: build, static checks, unit | ✅ | ✅ |
| clang-tidy 18 | not run | ✅ |

The GPU, editor, project and slow layers are skipped because no such tests exist yet.

Not verified, and needed before M0 is complete:

- macOS: nothing has been configured or built there.
- The CI workflows, the CI image and the SDK install scripts have never run. The image must be
  published first: push `Tools/ci/` changes to a `ci-image/**` branch.
- Clang 18 as the compiler on Linux, which CI uses for its sanitizer job.
- Branch protection on `main` (a repository setting for the owner).

Known: under `asan`, `BanalTests --list-gpus` reports a 128-byte leak from inside the Vulkan loader
when all of Ubuntu's Mesa drivers are installed. Each driver on its own is clean, and the tests are.

## Open decisions (owner)

| Decision | Recommendation |
|---|---|
| Line-coverage gate (80% line, 80% function, 40% branch) in today's CI | Keep it until chapter 13's feature-coverage gates replace it; the spec rejects line coverage (DR-TST-3) |
| Chapter 17's open owner questions: Q2, Q4, Q7, Q14, Q15 | The defaults recorded there |

## Working rules

- Follow `AGENTS.md`, including its checks before every commit.
- Work on a branch and merge to `main` once it is green. CI runs on `main`,
  `feat/**` and pull requests into `main`.
- Update this file in the same change that alters a status.

## Progress log

Entries up to 2027-01-01 use this file's old milestone numbers, not chapter 16's, and
record what was claimed at the time. Documents they name have since been removed.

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
| 2027-01-01 | Review fixes | ✅ Watchdog escapes, export data loss, Windows build and invalid Vulkan usage fixed; the Lavapipe CI job passes. Commits 673df2d, ddc0515, bf68926. |
| 2027-01-01 | Plan | Statuses corrected against REQUIREMENTS.md and the code; M5, M12 and M13 were wrongly marked done. Entries above record what was claimed at the time. |
| 2027-01-02 | Spec | Chapters added under `docs/design/` and renamed to Banal. Removed the older Glossary, OpenQuestions, DecisionsAndRationale, testing and INDEX documents they replace. Plan re-based on chapter 16. |
| 2027-01-02 | M0 | Rebuild started. Previous engine moved to `Legacy/`; project skeleton, presets, pinned dependencies, test harness, scripts, skills and CI workflows added. |

## Development environment (`Legacy/` only)

For the new tree, see `AGENTS.md` sections 2 and 3. Run these from `Legacy/`.

- Primary editable checkout: `/home/hermes/banal`.
- Rootless build/test host: `open_terminal` worktree `~/banal-m11-testing`.
- Activate the toolchain in `open_terminal`: `. "$HOME/dev-env.sh"`.
- It exposes GCC 14.2.0, CMake 3.31.6, Ninja 1.12.1, Vulkan SDK 1.4.370.0, and Mesa Lavapipe CPU.
- Validation commands:
  - Null: configure/build `build-null` with `-DBS_RENDERER_VULKAN=OFF`, then run `ctest`.
  - Vulkan: configure/build `build-vulkan` with `-DBS_RENDERER_VULKAN=ON`, then run `ctest`.
  - Coverage: `./scripts/coverage.sh build-coverage`.
