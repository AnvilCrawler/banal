# banal Glossary

Every engine-specific term used by the specification and implementation, in alphabetical order. Each entry states what the term means in *banal*, not merely its generic industry meaning.

## ACES

The default high-dynamic-range to standard-dynamic-range tonemapping operator used after HDR rendering. AgX and Khronos Neutral are optional alternatives. See spec chapter 06 and `docs/DecisionsAndRationale.md`.

## AssetHandle

A stable, serialized reference to an imported asset, backed by its UUID rather than a mutable filesystem path. An unloaded or failed reference is a null handle; loading resolves the UUID through the asset system. See `src/banal/asset/include/banal/asset/AssetHandle.hpp` and `UUID.hpp`.

## `banal`

The engine's name, C++ namespace, and macro prefix (`BS_`). It was chosen for the project brief's "solid as a rock" theme; see `docs/DESIGN.md` and `docs/OpenQuestions.md` Q1.

## BanalContext

The RPC layer's shared execution context. It provides commands with access to the active project, scene store, editor state, asset systems, play-mode control, logging, tests, and export hooks without each command depending directly on all of them. See `src/banal/rpc/include/banal/rpc/BanalContext.hpp`.

## clustered forward+

The forward renderer's lighting strategy. Visible lights are assigned to screen-space clusters so each pixel and draw evaluates only relevant lights, instead of all scene lights or a forward deferred hybrid. See spec chapter 06.

## CSM (cascaded shadow maps)

Four spatially stable shadow-map cascades used for directional sunlight, with progressively lower resolution at distance. Stability means cascade selection and texel snapping avoid frame-to-frame shimmer. See spec chapter 06.

## derived-data cache

A cache of importer output and other generated engine data, keyed by asset identity and importer/source version. It avoids reimporting unchanged assets and makes cooked output reproducible where its inputs and inputs' versions are unchanged. See spec chapter 04.

## EditorCommand

An editor mutation packaged as an undoable object. Inspector edits, hierarchy changes, asset operations, and agent-initiated commands are represented as commands so the editor's history and automated control path use the same mutation contract. See spec chapter 10.

## Entity

A scene node identified by a stable generational handle. An entity is not a data container: it names a node in the scene graph whose behaviour is composed from components attached to it. See `src/banal/ecs/include/banal/ecs/Entity.hpp` and spec chapter 05.

## FeatureTest

The normative end-to-end sample project used to exercise engine features in CI and nightly testing, rather than a hand-assembled temporary scene. It provides the fixtures and expected outputs needed by the feature tests and coverage gates. See spec chapter 13.

## fixed pass list

The renderer's static sequence of render passes (notably depth/normal prepass, clustered forward+ main pass, and post-processing/HDR passes). Pass order and barrier handling are managed by the renderer/NVRHI abstraction rather than a user-editable dynamic frame graph. See `src/banal/renderer` and spec chapter 06.

## golden frame

A captured reference image or readback buffer against which rendered output is compared, typically with a tolerance. Golden tests detect visual and pass-output regressions in headless backends where a human cannot inspect a window. See spec chapter 13.

## GTAO (ground ambient occlusion)

The screen-space ambient-occlusion method used by the renderer: half-resolution sampling, spatial denoising, bent-normal specular occlusion, and multi-bounce approximation. See spec chapter 06.

## HDR (high-dynamic-range rendering)

The scene color pipeline's wide-range representation and processing, using an RGBA16F pipeline, bloom, histogram auto-exposure, tonemapping, then explicit sRGB encoding. See spec chapter 06.

## IBL (image-based lighting)

Lighting derived from an HDRI environment: spherical-harmonic ninth-order (SH9) diffuse irradiance plus a GGX-prefiltered specular cube map, with a DFG lookup table prepared at startup. See spec chapter 06.

## Lavapipe

Mesa's software Vulkan implementation. It provides a Vulkan device on a machine without a GPU, which is used to validate the real Vulkan renderer path headlessly. See `PLAN.md` M4 validation and `docs/OpenQuestions.md` Q5.

## MoltenVK

The Vulkan-to-Metal compatibility layer selected as the macOS GPU driver path. KosmicKrisp is tracked as a possible future replacement for Apple Silicon. See `docs/OpenQuestions.md` Q2.

## NVRHI-style backend

An abstraction over the small graphics-device interface needed by the renderer—device, command buffers, textures, buffers, views, resource states, and pass execution—modelled on NVRHI so backend-specific Vulkan code sits below a portable engine interface. See `src/banal/renderer/include/banal/renderer` and spec chapter 06.

## PCSS (percentage-closer soft shadows)

A shadow-filtering technique that estimates a blocker distance and varies filter width with occluder-receiver separation, producing distance-dependent penumbrae. It is specified for directional and spot shadows; point cube maps use PCF. See spec chapter 06.

## play mode

An editor preview in which the current scene is cloned, systems run, and the original scene remains unchanged. Stopping play mode discards the simulation copy and restores the authored scene. See `src/banal/editor`, `PlayCommands.cpp`, and spec chapter 10.

## Prefab

A reusable subtree saved as a JSON asset using the scene node format. Instances track their source and per-field overrides so updates can propagate without losing local edits; nested prefabs are excluded from 1.0. See `src/banal/ecs/include/banal/ecs/Prefab.hpp` and spec chapter 05.

## RPC / MCP

Remote-control interfaces for agents. RPC is JSON-RPC 2.0 over localhost HTTP with token authentication; MCP is an MCP stdio server exposing registered engine commands as tools. Both delegate to the same command registry. See `src/banal/rpc` and spec chapter 11.

## `.meta`

A sidecar file next to a source asset storing stable UUID and import metadata. It makes asset identity and references survive renames/moves and is serialized as JSON. See spec chapter 04 and `src/banal/asset/include/banal/asset/AssetMeta.hpp`.

## pak

A cooked, deterministic runtime archive (`.bpak`) containing the exported assets for one game. `banalRuntime --pak <path>` loads scene entries from it, and the archive round-trip is checked before export succeeds. See `src/banal/asset/include/banal/asset/PakPacker.hpp` and `src/banal/export` (M10).

## reflection registry

The single runtime registry of reflected types and fields. It drives serialization, inspector UI, Lua field access, RPC schemas, and test coverage so those systems do not maintain independent metadata. See `src/banal/core/include/banal/core/Reflection.hpp` and spec chapter 03.

## SceneStore

The RPC/editor-side collection of named scenes and its active-scene selector, used by agent commands to create, list, switch, clone, and save scenes without assuming only one process-global scene exists. See `src/banal/rpc/include/banal/rpc/SceneStore.hpp`.
