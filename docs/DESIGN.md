You have access to an agentic work environment with multiple model servers that can work in parallel. Use this desgin document to build the game engine described and leverage as much parallel model capacity as you can.

Banal — Design Specification (index)

Status: draft for owner review · Spec version: 0.2 (contract-level detail; implementation code removed) · Date: 2026-12-12 Source requirements: REQUIREMENTS.md

The engine is named banal (decided in milestone M0; see 01-Architecture.md §1.8 for the token table).

This spec describes a production-grade, simple 3D game engine in C++20/CMake for Windows, macOS and Ubuntu 24+:

    rendering on NVRHI over Vulkan;
    a standalone editor that AI agents fully control;
    Lua scripting;
    Jolt physics;
    miniaudio audio;
    one-command export of a distributable game.

It is written so that an engineer or agent can build the engine from it without guessing. Where the requirements left room, it makes a decision and gives the reason. Every such decision is collected in 19-DecisionsAndRationale.md, and every engine term is defined in 18-Glossary.md.
Engine name

Chosen: banal (milestone M0, task M0.1; Open Question Q1). Hard volcanic rock: "solid as a rock" is the brief. Short, easy to say, no major engine with this name. The rename from the placeholder tokens was applied to the whole spec in M0. Candidates that were considered:
Name	Namespace / macro prefix	Rationale
banal (chosen)	banal / BS_	Hard volcanic rock: "solid as a rock" is the brief. Short, easy to say, no major engine with this name.
Kiln	Kiln / KN_	Where raw material is fired into something durable. Fits an engine that turns agent-written assets into shipped games.
Lodestone	Lode / LD_	A natural magnet: the editor is the point that agents, tools and assets are drawn to.
Tessera	Tessera / TS_	A single mosaic tile: games built from small composable entities and components.
Keystone	Keystone / KS_	The stone that locks an arch: the core library holds editor, runtime and tools together.
Orrery	Orrery / OR_	A clockwork model of the heavens: deterministic, inspectable simulation, which the test strategy depends on.
Key decisions at a glance
Area	Decision	Where
Editor model	Standalone banalEditor executable. Games run on banalRuntime, which never links editor code (stripping by link graph, verified by a CI symbol check).	01
Configs	Debug / Release (editor + runtime), Dist (runtime only: no asserts, no editor, no RPC)	01
Dependencies	FetchContent pinned to commit SHAs; single-file libs vendored; the Vulkan SDK is the only system dependency	02
Serialization	JSON everywhere (scenes, prefabs, materials, .meta, project, RPC), versioned with migrations; binary only for cooked assets	03
Reflection	One reflection registry drives serialization, inspector, Lua field access, RPC schemas and test coverage	03
Assets	UUID handles, sidecar .meta files, derived-data cache, zstd .pak for export	04
ECS	EnTT behind Scene/Entity wrappers; 25 components; deferred destroy; deterministic update order	05
Prefabs	Subtree assets with per-field override tracking and propagation; no nesting in 1.0	05
Renderer	Clustered forward+ with a depth/normal prepass; a fixed pass list (no frame graph; NVRHI tracks barriers); HLSL → SPIR-V via DXC/ShaderMake	06
Materials	glTF metallic-roughness PBR, GGX + height-correlated Smith + multiscatter compensation	06
IBL	HDRI → cube → SH9 diffuse + GGX prefiltered specular (filtered importance sampling) + DFG LUT at startup	06
Shadows	Stable CSM (4 cascades) + PCSS; spot atlas with PCSS; point cube maps with PCF	06
AO	GTAO (half-res, spatial denoise, bent-normal specular occlusion, multi-bounce)	06
HDR	RGBA16F, threshold-free dual-filter bloom, histogram auto exposure, ACES default (AgX, Khronos Neutral optional), explicit sRGB encode, FXAA	06
Physics	Jolt Physics 5.x; fixed 60 Hz; explicit push/step/pull sync; contacts queued and dispatched on the main thread	07
Audio	miniaudio ma_engine with a VFS hook; sources, listener, groups, one-shot pool; null backend for tests	08
Scripting	Lua 5.4 + sol2; one class-table script per entity; sandbox + watchdog; coroutines; hot reload preserving state; complete API with a coverage gate	09
Editor	ImGui docking + ImGuizmo; every mutation is an undoable EditorCommand; play mode on a scene copy	10
Editor UI/UX	Design tokens for colour, type, spacing, shape and motion, applied instead of literal values; Lucide icon font; one pattern per concept; every action answers and nothing fails silently; this chapter takes precedence over 10-Editor.md for appearance, layout, wording and feel	20
Agent control	JSON-RPC 2.0 over localhost HTTP (token auth) served by the editor (headless capable), with three front-ends: the banalctl CLI, banalctl mcp (MCP stdio server), and batch files. 110 commands covering project, scene, entity, component, asset, prefab, script, play, input injection, screenshots, logs, tests and export.	11
Export	Validate → collect → cook → deterministic pak → platform layout (.app with MoltenVK on macOS) → headless smoke test	12
Testing	doctest; 5 test layers; FeatureTest project; coverage gates for script API, components, RPC commands and goldens; lavapipe GPU tests in CI	13
Style	Hazel conventions (PascalCase types and functions, m_/s_ prefixes, camelCase locals, tabs, Allman braces, Ref/Scope)	14
Chapters

    Goals and overall architecture: goals and non-goals, editor model, targets, configurations, main loop and threads, headless mode, name tokens
    Repository layout, CMake, dependencies, platforms
    Core systems: base types, logging, asserts, memory and ownership, app/layer/event, window and input, time, file system and VFS, threading, reflection, serialization
    Asset system: handles, .meta, asset types, managers, importers, cache, pak packing
    ECS and scene: EnTT, component list, hierarchy, scene format, prefabs, runtime create/destroy, update order
    Renderer: device, shaders, meshes, materials, pass list, IBL, shadows, GTAO, HDR/tonemapping, editor rendering, text/UI
    Physics: Jolt, components, ECS sync, character controller, queries, scripting surface
    Audio: miniaudio engine, components, API
    Scripting: Lua, class model, lifecycle, sandbox, hot reload, binding approach, full API, script tests
    Editor: structure, project format, panels, commands/undo, play mode
    AI-agent control: interface decision, transport, conventions, full command set, banalctl, MCP, observation, Tetris walkthrough, safety
    Export and packaging
    Testing strategy and CI: fixtures, the normative test list (given/when/then), FeatureTest project, goldens, coverage gates, CI and nightly workflows
    Code style: naming, formatting, language rules, and every .clang-format, .clang-tidy, .editorconfig, .gitattributes and .gitignore setting
    AGENTS.md and dev skills: full AGENTS.md text and every SKILL.md (process only, no code templates)
    Phased implementation plan: M0–M17 broken into 0.5–3-day tasks, each with a deliverable, acceptance criteria and the tests that must pass
    Open questions and risks: every open question with a recommended default
    Glossary: every engine term used in the spec, alphabetical, with links to where it is defined
    Decisions and rationale: every significant decision, with the alternatives considered, the reasons, the consequences and where it is specified
    Editor UI and UX: how banalEditor looks, feels and behaves — design tokens, iconography, layout, interaction states, common patterns, feedback and messaging, viewport chrome, per-panel refinements, accessibility and scaling, the UI test strategy, and every change this chapter makes to 10-Editor.md

Decisions needed from the owner

The full list with defaults is in 17-OpenQuestions.md. These need the owner's call:

    Engine name: banal (decided in M0).
    macOS driver: ship MoltenVK as the requirements say (default), while tracking KosmicKrisp, which Khronos now recommends for Apple Silicon.
    Skeletal animation out of 1.0 (default: yes, out).
    Signing/notarisation for exported games (default: ad-hoc only until certificates are provided).
    Self-hosted GPU runners for Windows/macOS nightly tests (default: add before 1.0).
    Repository and licence for the implementation phase (default: a new GitHub repo owned by the user, MIT).