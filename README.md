# banal Game Engine

A production-grade, simple 3D game engine in C++20/CMake. See `docs/DESIGN.md`
for the design, `docs/INDEX.md` for the implementation map, and `PLAN.md` for
milestone status.

> **Status:** The M0–M11 headless acceptance stack is integrated and complete:
> core, asset, ECS, physics, audio, scripting, renderer, editor command
> surface, RPC, export/packaging, and testing all pass on the current checkout.
> On the current
> Linux x86_64 checkout, the null backend passes `ctest` **14/14** with
> **140 doctest cases / 1679 assertions**; the Vulkan/Lavapipe configuration
> passes `ctest` **14/14** with **142 cases / 1679 assertions**. Coverage gates
> pass, and `banalRuntime` contains no `banal::editor` symbols.
>
> Deferred follow-on work (beyond the headless milestones) is the full
> forward+/IBL/shadow/GTAO/HDR lighting stack, the interactive ImGui editor UI,
> native windowing/swapchain support, and native macOS/Windows runtime CI.

## Where the engine stands

| Subsystem | Path | Status |
|---|---|---|
| Core types, logging, memory, reflection, JSON, app loop | `src/banal/core/` | **Done + tested** |
| Assets, `.meta` files, UUID handles, derived cache, `.pak` packing | `src/banal/asset/` | **Done + tested** |
| ECS, hierarchy, components, scene/prefab JSON | `src/banal/ecs/` | **Done + tested** |
| Physics, 60 Hz deterministic sync, contacts, queries | `src/banal/physics/` | **Done + tested** |
| Audio, miniaudio null backend, sources, groups, ECS sync | `src/banal/audio/` | **Done + tested** |
| Lua 5.4 scripting, sandbox, coroutines, hot reload | `src/banal/scripting/` | **Done + tested** |
| Vulkan renderer | `src/banal/renderer/` | **Done + tested (headless)**: null backend, Vulkan device, shader compilation, pipelines, descriptors, draws, and CPU-vs-GPU goldens validated; full lighting stack and windowing are deferred follow-ons |
| Editor | `src/banal/editor/` | **Done + tested (headless)**: command surface, transactions/undo history, selection, panels, and play-mode; interactive ImGui UI is a deferred follow-on |
| Agent control | `src/banal/rpc/` | **Done + tested**: 110 default JSON-RPC commands plus CLI and MCP front ends |
| Export | `src/banal/export/`, `src/export-app/` | **Done + tested**: Linux one-command export with runtime smoke test and deterministic macOS `.app` bundle layout validated headlessly; Apple-runtime CI is a deferred follow-on |
| Testing, CI, goldens, coverage gates | `tests/`, `.github/workflows/` | **Done + tested** |

## Platform targets

| Platform | Current status |
|---|---|
| **Ubuntu/Linux x86_64** | **Validated**: local `ctest`, CI build/test, runtime export smoke, null renderer, and Vulkan/Lavapipe validation. |
| **Windows** | Design target and portable/export layout support; no Windows CI build or runtime validation yet. |
| **macOS** | Design target and `.app` bundle export support; no Apple-runtime, Mach-O launch, or MoltenVK CI validation yet. |

The current runtime and editor are **headless**. The Vulkan backend is
offscreen only: it validates device, shader, pipeline, descriptor, draw, and
golden-frame behavior, but there is no native window or swapchain path yet.

## Build & test

Requires a C++20 compiler and CMake ≥ 3.20. The default build uses the null
renderer and does not require the Vulkan SDK.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/bin/banalRuntime
```

Build the real offscreen Vulkan backend with the Vulkan SDK available:

```bash
cmake -S . -B build-vulkan -DCMAKE_BUILD_TYPE=Debug -DBS_RENDERER_VULKAN=ON
cmake --build build-vulkan -j
ctest --test-dir build-vulkan --output-on-failure
```

Useful executables:

```text
banalRuntime   headless runtime / packaged game target
banalEditor    headless editor command surface
banalExport    validate → collect → cook → pak → export layout
banalctl       JSON-RPC control CLI
banalctl-mcp   MCP stdio front end
```

Coverage is generated from the test builds:

```bash
./scripts/coverage.sh build-coverage
```

## Layout

```text
src/banal/core/          core library
src/banal/{asset,ecs,physics,audio,scripting,renderer,editor,rpc,export}/
src/runtime/             banalRuntime executable
src/editor-app/          banalEditor executable
src/export-app/          banalExport executable
tests/                   doctest suites, feature tests, and renderer goldens
scripts/                 coverage tooling
third_party/             vendored single-file libraries and pinned dependencies
docs/                    design index, status map, glossary, decisions, and risks
.github/workflows/       CI
```

## Style

Hazel-style conventions: PascalCase types/functions, `m_`/`s_` prefixes,
camelCase locals, tabs, and Allman braces. `.clang-format`, `.clang-tidy`, and
`.editorconfig` enforce the formatting rules.
