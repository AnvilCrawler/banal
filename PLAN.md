# banal — Implementation Plan

**Requirements:** [docs/REQUIREMENTS.md](docs/REQUIREMENTS.md) (takes precedence) · **Design:** [docs/DESIGN.md](docs/DESIGN.md) v0.2, index only · **Development guide:** [AGENTS.md](AGENTS.md)  
**Branch:** `main` · **License:** MIT · **Repo:** AnvilCrawler/banal  
**Last updated:** 2027-01-01

This plan says what works, what is missing, and the order in which to finish.
Milestones M0–M17 are the original plan; phases P1–P8 are the remaining work.

A box is ticked only when the feature works in the shipped programs
(`banalRuntime`, `banalEditor`), not merely in a headless test.

## Where the project stands

The foundations work: core, assets, ECS, scenes and prefabs, undo/redo, Lua
sandboxing and hot reload, 110 agent commands, packaging, and Linux CI.

**It cannot yet make a playable game.** `banalRuntime` runs three frames, loads
the packaged scene and exits. It has no window, renderer, physics, audio or
scripts attached.

### Validation at `bf68926`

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
| `AGENTS.md` and skills | 🟡 Guide added; it describes the target repository. The 11 skills are missing |
| Windows, macOS and Linux | 🟡 Linux only in CI |

## Original milestones, corrected

| Milestone | Status | Correction |
|---|---|---|
| M0 Setup, M1 Core, M2 Assets, M3 ECS | ✅ | Only text, JSON, prefab and raw binary importers exist (P6) |
| M4 Renderer | 🟡 | Headless backends work; not NVRHI; does not draw ECS scenes (P2, P3) |
| M5 Physics | ❌ | Was marked done. Jolt is not in the project (P5) |
| M6 Audio | 🟡 | Tested on the null device only (P3) |
| M7 Scripting | 🟡 | No input, physics, audio or prefab functions (P3, P5) |
| M8 Editor | 🟡 | Command surface complete; UI is M14b |
| M9 Agent control | 🟡 | 110 commands work over MCP stdio, but no program hosts the HTTP server `banalctl` needs; screenshots plot one dot per entity (P4) |
| M10 Export | 🟡 | Packaging works; the exported runtime is a smoke test (P3) |
| M11 Testing | 🟡 | No all-features scene (P3 onward) |
| M12 Code style | ❌ | Was marked done. Not applied or enforced; `.gitattributes` missing (P1) |
| M13 AGENTS.md + skills | 🟡 | Was marked done without either. The guide is now added; the skills do not exist (P1) |
| M14–M17 Documents | 🟡 | Written; README, INDEX and DecisionsAndRationale are out of date (P1) |

The old plan reused the numbers M12–M15 for follow-on work. They are M12b–M15b here:

| Follow-on | Status | Left to do |
|---|---|---|
| M12b Lighting | 🟡 | Shadow, multi-light PBR, GTAO and HDR passes exist; the rest is P6 |
| M13b Windowing | 🟡 | Swapchain is a headless one-frame test; no resize; runtime opens no window (P3) |
| M14b Editor UI | 🟡 | One read-only window; no console or asset panels, no docking (P7) |
| M15b Apple CI | ❌ | Workflow exists; no successful run yet (P8) |

## Remaining work

Do the phases in order. Each ends with all tests green on every CI platform,
validation layers clean, and its features added to the all-features scene.

### P1 — Groundwork
- [x] Add `AGENTS.md`
- [ ] Add the spec chapters under `Docs/design/`
- [ ] Move the source to the `AGENTS.md` layout (`Banal/`, `Editor/`, `Runtime/`,
      `Tools/`, `Tests/`, `Docs/`), with the matching program names
- [ ] Reformat to Hazel style; check `.clang-format`; enforce it in CI
- [ ] `CMakePresets.json`: debug, release, dist and asan, with warnings as errors
- [ ] `Tools/`: `run_all_tests`, `check_includes`, `update_goldens`, `ci/versions.env`
- [ ] Vulkan validation on in Debug, with any message failing the tests
- [ ] Write the 11 skills in `.claude/skills/`, and `.gitattributes`
- [ ] Replace the custom math types with glm
- [ ] Add Windows CI
- [ ] Bring README, INDEX, OpenQuestions, testing.md and DecisionsAndRationale up to date

**Done when:** CI fails on a style violation, and a new agent can build, test and
contribute using `AGENTS.md` alone, with its temporary note deleted.

### P2 — NVRHI
- [ ] Add NVRHI, pinned to a commit, with its Vulkan backend
- [ ] Move the device, pipelines, bindings and existing passes onto it
- [ ] Convert the GLSL shaders to HLSL, built with ShaderMake and DXC
- [ ] Keep the null backend for headless tests

**Done when:** existing goldens match within a documented tolerance and the custom
Vulkan layer is gone.

### P3 — Playable runtime
- [ ] Window with swapchain, resize and a real game loop in `banalRuntime`
- [ ] Draw ECS scenes through their own cameras, meshes, materials and lights
- [ ] Keyboard, mouse and gamepad input, with Lua functions
- [ ] Run scripts, physics and audio on a real device in the runtime
- [ ] Lua functions for audio and for spawning prefabs
- [ ] Sprites and text
- [ ] Start the all-features test scene

**Done when:** an exported game opens a window, responds to input, plays sound and
runs until closed.

### P4 — Tetris milestone
- [ ] Host the agent server in `banalEditor`, including headless
- [ ] Screenshots rendered by the real renderer
- [ ] `BanalCTL` subcommands: start, stop, screenshot, logs, test and call
- [ ] An AI agent builds, tests and exports Tetris using only the engine's tools

**Done when:** the exported Tetris is playable and no step needed a human.

### P5 — Physics
- [ ] Jolt behind the existing physics interface, at a fixed 60 Hz
- [ ] Box, sphere, capsule and mesh shapes; rotation, layers, joints and triggers
- [ ] Contact events and the character controller
- [ ] Lua functions for forces, velocity, queries and contacts

**Done when:** stacking, joint, trigger and character tests pass deterministically.

### P6 — Assets and rendering
- [ ] Import glTF meshes, materials and textures, plus fonts
- [ ] Texture maps in PBR materials, including normal maps
- [ ] IBL from Poly Haven HDRIs
- [ ] Cascaded soft shadows, spot lights and point-light shadows
- [ ] Clustered lights (the limit is 8 today), auto exposure and FXAA

**Done when:** a glTF scene lit by an HDRI matches its golden image.

### P7 — Editor
- [ ] Docked 3D viewport with move, rotate and scale gizmos
- [ ] Editable inspector, hierarchy, console and asset browser
- [ ] Play controls, and undo for every edit
- [ ] Design tokens, icons and scaling (spec chapter 20)

**Done when:** a person can build and export a small game in the editor.

### P8 — Release
- [ ] A successful macOS run with MoltenVK, and GPU test machines
- [ ] Dist build without editor or agent server code; today it only disables asserts
- [ ] Always include zstd; today it is used only if installed
- [ ] Graphics tests fail, not pass, when no Vulkan driver is found
- [ ] Code signing for exported games
- [ ] All-features scene covers every component and the whole script API

**Done when:** exported games run on clean Windows, macOS and Ubuntu 24+ machines.

## Open decisions (owner)

| Decision | Recommendation |
|---|---|
| The spec chapters that DESIGN.md and AGENTS.md cite are not in the repo | Add them under `Docs/design/`; until then REQUIREMENTS.md, DESIGN.md and AGENTS.md are the spec |
| Q2–Q6 in `docs/OpenQuestions.md` | Defaults recorded there |

## Working rules

- Follow `AGENTS.md`, including its checks before every commit.
- Work on a branch and merge to `main` once it is green. CI runs on `main`,
  `feat/**` and pull requests into `main`.
- Update this file in the same change that alters a status.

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
| 2027-01-01 | Review fixes | ✅ Watchdog escapes, export data loss, Windows build and invalid Vulkan usage fixed; the Lavapipe CI job passes. Commits 673df2d, ddc0515, bf68926. |
| 2027-01-01 | Plan | Statuses corrected against REQUIREMENTS.md and the code; M5, M12 and M13 were wrongly marked done. Entries above record what was claimed at the time. |

## Development environment

- Primary editable checkout: `/home/hermes/banal`.
- Rootless build/test host: `open_terminal` worktree `~/banal-m11-testing`.
- Activate the toolchain in `open_terminal`: `. "$HOME/dev-env.sh"`.
- It exposes GCC 14.2.0, CMake 3.31.6, Ninja 1.12.1, Vulkan SDK 1.4.370.0, and Mesa Lavapipe CPU.
- Validation commands:
  - Null: configure/build `build-null` with `-DBS_RENDERER_VULKAN=OFF`, then run `ctest`.
  - Vulkan: configure/build `build-vulkan` with `-DBS_RENDERER_VULKAN=ON`, then run `ctest`.
  - Coverage: `./scripts/coverage.sh build-coverage`.
