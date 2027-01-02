# Banal

A 3D game engine in C++20 for Windows, macOS and Ubuntu 24+, with a standalone
editor that AI agents can drive completely.

> **Status: early.** The engine is being rebuilt to its specification. Today this builds an empty
> project skeleton; [PLAN.md](PLAN.md) has the current state. The engine it replaces is in `Legacy/`.

## Build and test

Needs CMake 3.30+, Ninja, Git, Python 3.10+, the LunarG Vulkan SDK 1.4.363.1 (with `VULKAN_SDK`
set) and a C++20 compiler: Visual Studio 2022 17.10+, Xcode 15+, GCC 13.2+ or Clang 18.1+. The
Ubuntu packages are listed in [chapter 2](Docs/design/02-RepoAndBuild.md), section 2.4.4.

```bash
cmake --preset debug
cmake --build --preset debug
Tools/run_all_tests.sh      # Windows: Tools/run_all_tests.ps1
```

The first configure downloads the pinned dependencies into `build/_deps`. On Windows, run these in
an "x64 Native Tools Command Prompt".

## Documents

| Document | What it is |
|---|---|
| [Docs/REQUIREMENTS.md](Docs/REQUIREMENTS.md) | What the engine must be |
| [DESIGN.md](DESIGN.md), [Docs/design/](Docs/design/) | The specification |
| [PLAN.md](PLAN.md) | Where this repository stands |
| [AGENTS.md](AGENTS.md) | How to work on the engine |

MIT licence.
