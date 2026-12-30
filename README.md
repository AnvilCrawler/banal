# banal Game Engine

A production-grade, simple 3D game engine in C++20/CMake. See the design
specification (`docs/`) for goals, architecture, and the full milestone plan.

> **Status:** foundation milestone (core systems) implemented and unit-tested in
> code; the renderer, physics, audio, scripting, editor and agent-control layers
> are scaffolded and pending their milestones. See `docs/INDEX.md` for the map.

## What "banal" is

| Spec requirement | Where it lives | Status |
|---|---|---|
| Rendering on NVRHI over Vulkan | `src/banal/renderer/` | pending (M6) |
| Standalone editor, AI-controlled | `src/banal/editor/`, `src/banal/rpc/` | pending (M8–M9) |
| Lua scripting (sol2) | `src/banal/scripting/` | pending (M5) |
| Jolt physics | `src/banal/physics/` | pending (M3) |
| miniaudio audio | `src/banal/audio/` | pending (M4) |
| One-command export | export step in `docs/` | pending (M12) |
| **Core systems (types, memory, logging, reflection, JSON serialization, app loop)** | `src/banal/core/` | **done + tested** |

## The core (done)

`src/banal/core/` is dependency-free — it builds with only a C++20 compiler:

- `Base.hpp` — scalar/vector types (`Vec2/3/4`, `Color`, ints).
- `Memory.hpp` — `Ref` (shared), `Scope` (exclusive), `InplaceDeleter`.
- `Logging.hpp` / `Asserts.hpp` — leveled logger + assertions (`BS_DIST` strips asserts).
- `Json.hpp` — self-contained JSON value (parse + deterministic dump).
- `Reflection.hpp` — **the one reflection registry**; `BS_REFLECT` registers a
  type and drives serialization, the inspector, Lua field access and RPC schemas.
- `Serialization.hpp` — reflect-based JSON (de)serialization, recursing into
  nested reflected types.
- `Time.hpp` / `Event.hpp` / `App.hpp` — clock, event queue, app/layer loop.

## Build & test

Requires a C++20 compiler and CMake ≥ 3.20. The core and tests need nothing
else; the full engine adds the Vulkan SDK (only system dependency) and
FetchContent deps pinned to SHAs (see `cmake/ThirdParty.cmake`).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
ctest --test-dir build --output-on-failure   # core unit tests
./build/bin/banalRuntime                       # headless smoke test
```

## Layout

```
src/banal/core/     core library (dependency-free)
src/banal/{ecs,physics,audio,scripting,renderer,editor,rpc}/   subsystems (scaffold)
src/runtime/        banalRuntime executable
src/editor-app/     banalEditor executable
tests/              unit tests (harness; CI swaps in doctest)
third_party/        vendored single-file headers + pinned FetchContent
docs/               the design specification (chapters 01–20)
```

## Style

Hazel conventions (see `docs/14-CodeStyle.md`): PascalCase types/functions,
`m_`/`s_` prefixes, camelCase locals, tabs, Allman braces, `Ref`/`Scope`.
`.clang-format`, `.clang-tidy`, `.editorconfig` enforce it.
