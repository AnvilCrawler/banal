# Decisions & Rationale – Milestone M17

The following document records every significant decision made during the implementation of **banal** as described in *DESIGN.md* and *PLAN.md*.  Each entry includes the alternatives considered, the reasons for the chosen path, the consequences, the location in the codebase where the decision is manifested, and the current status.

## Key Decisions at a Glance

| Area | Decision | Where specified/implemented | Status |
|------|----------|------------------------------|--------|
| Engine name | `banal` | Spec §1.8, PLAN M0 | ✅ Done |
| Editor model | Standalone `banalEditor` executable; runtime never links editor code | Spec §1.11, PLAN M0 | ✅ Done |
| Configs | Debug / Release (editor + runtime), Dist (runtime only) | Spec §1.12, PLAN M0 | ✅ Done |
| Dependencies | FetchContent pinned SHAs, single‑file libs vendored; Vulkan SDK only system dependency | Spec §1.13, PLAN M1 | ✅ Done |
| Serialization | JSON everywhere (scenes, prefabs, materials, .meta, RPC), binary for cooked assets | Spec §1.14, PLAN M1 | ✅ Done |
| Reflection | Single registry drives serialization, inspector, Lua field access, RPC schemas, test coverage | Spec §1.15, PLAN M1 | ✅ Done |
| Assets | UUID handles, sidecar `.meta`, derived‑data cache, zstd `.pak` for export | Spec §1.16, PLAN M2 | ✅ Done |
| ECS | EnTT behind Scene/Entity wrappers; 25 components; deferred destroy; deterministic order | Spec §1.17, PLAN M3 | ✅ Done |
| Prefabs | Subtree assets with per‑field override tracking, no nesting in 1.0 | Spec §1.18, PLAN M3 | ✅ Done |
| Renderer | Clustered forward+ with depth/normal prepass; fixed pass list; NVRHI abstraction; HLSL→SPIR‑V via DXC/ShaderMake | Spec §1.19, PLAN M4 | 🚧 In progress |
| Materials | glTF metallic‑roughness PBR, GGX, Smith, multiscatter compensation | Spec §1.20, PLAN M4 | 🚧 In progress |
| IBL | HDRI→cube→SH9 diffuse + GGX prefiltered specular + DFG LUT | Spec §1.21, PLAN M4 | 🚧 In progress |
| Shadows | Stable CSM (4 cascades) + PCSS; spot atlas with PCSS; point cube maps with PCF | Spec §1.22, PLAN M4 | 🚧 In progress |
| Ambient Occlusion | GTAO (half‑res, spatial denoise, bent‑normal specular occlusion, multi‑bounce) | Spec §1.23, PLAN M4 | 🚧 In progress |
| HDR | RGBA16F, threshold‑free bloom, histogram exposure, ACES default, explicit sRGB encode, FXAA | Spec §1.24, PLAN M4 | 🚧 In progress |
| Physics | Jolt 5.x; fixed 60 Hz; explicit push/step/pull sync; contacts queued on main thread | Spec §1.25, PLAN M5 | ✅ Done |
| Audio | miniaudio ma_engine with VFS hook; sources, listener, groups, one‑shot pool; null backend for tests | Spec §1.26, PLAN M6 | ✅ Done |
| Scripting | Lua 5.4 + sol2; one class‑table script per entity; sandbox + watchdog; hot reload preserving state; coroutines | Spec §1.27, PLAN M7 | ✅ Done |
| Editor UI | ImGui docking + ImGuizmo; undoable `EditorCommand`; play mode on scene copy | Spec §1.28, PLAN M8 | 📦 Scaffold |
| Agent Control | JSON‑RPC 2.0 over localhost HTTP, token auth, served by editor; `banalctl` CLI, `banalctl mcp`, batch files | Spec §1.29, PLAN M9 | 🟡 Scaffold + 34/110 commands validated |
| Export Pipeline | Validate → collect → cook → pak → platform layout (.app with MoltenVK on macOS) → headless smoke test | Spec §1.30, PLAN M10 | 🟡 Linux pipeline and runtime smoke test complete; macOS packaging pending |
| Testing Strategy | doctest; 5 test layers; FeatureTest; coverage gates; lavapipe GPU tests in CI | Spec §1.31, PLAN M11 | 📝 Partial |
| Style | Hazel conventions (PascalCase, camelCase, etc.) | Spec §1.32, PLAN M12 | ✅ Done |

---

Below each decision is expanded with alternatives, reasons, consequences, implementation location, and status.

---

## Engine Name

**Decision:** Adopt the name **banal**.

### Alternatives considered
- Kiln
- Lodestone
- Tessera
- Keystone
- Orrery

### Reasons
- Short, memorable, and distinctive.
- No existing major engine conflicts.
- Aligns with the “hard volcanic rock” metaphor used throughout the spec.

### Consequences
- All documentation, source identifiers, and build scripts reference `banal`.
- Avoids future renaming costs.

### Where specified/implemented
- Design doc section 1.8.
- CMakeLists and package names use `banal`.
- Git repo name and remote URL.

### Status
✅ Done (Milestone M0). 

---

## Editor Model

**Decision:** Provide a standalone **banalEditor** executable; the runtime (`banalRuntime`) never links editor code.

### Alternatives considered
- Monolithic binary combining editor and runtime.
- Library‑based editor that links against runtime.

### Reasons
- Reduces runtime size and attack surface.
- Enables headless execution for builds, tests, and CI.
- Simplifies dependency management (runtime is a clean library).

### Consequences
- Editor launches a separate process for the runtime.
- Runtime must expose a minimal public API for editor interaction.
- Build system must separate editor and runtime targets.

### Where specified/implemented
- Design doc section 1.11.
- `src/banal/editor/` contains editor code.
- `src/banal/runtime/` contains runtime library.
- CMake targets: `banalEditor` and `banalRuntime`.

### Status
✅ Done (Milestone M0). 

---

## Configurations

**Decision:** Three build configurations: **Debug**, **Release** (both editor + runtime), and **Dist** (runtime only, no asserts, no editor, no RPC).

### Alternatives considered
- Single configuration with conditional flags.
- More granular configurations (e.g., `RelWithDebInfo`).

### Reasons
- Clear separation of development, testing, and production builds.
- Dist build removes debug artifacts and RPC for distribution.

### Consequences
- Build scripts must generate three sets of binaries.
- Runtime must be statically linked against different libraries per config.
- Documentation must refer to the correct configuration for each use case.

### Where specified/implemented
- Design doc section 1.12.
- CMake toolchain sets `CMAKE_BUILD_TYPE` accordingly.
- `src/banal/config/` defines macros.

### Status
✅ Done (Milestone M0). 

---

## Dependencies

**Decision:** Use `FetchContent` with pinned commit SHAs; vendor single‑file libraries; the Vulkan SDK is the sole system dependency.

### Alternatives considered
- Git submodules.
- Package managers (vcpkg, conan).
- System‑wide dependencies.

### Reasons
- Deterministic builds; no network during CI.
- Vendoring reduces external version drift.
- Vulkan SDK is required for rendering; other deps can be bundled.

### Consequences
- Repo size increases but remains manageable.
- Build time slightly longer due to vendor copy.

### Where specified/implemented
- Design doc section 1.13.
- `CMakeLists.txt` uses `FetchContent` with SHA checks.
- Vendor libraries in `third_party`.

### Status
✅ Done (Milestone M0). 

---

## Serialization

**Decision:** Use JSON for all scene, prefab, material, `.meta`, and RPC data; binary format only for cooked asset blobs.

### Alternatives considered
- Binary for all data (e.g., protobuf, flatbuffers).
- Mixed binary/text approach.

### Reasons
- Human readability aids debugging and asset authoring.
- JSON migrations can be scripted.
- Binary assets keep runtime load time fast.

### Consequences
- Runtime must parse JSON efficiently.
- Asset pipelines must generate and consume JSON.

### Where specified/implemented
- Design doc section 1.14.
- `src/banal/serialization/` implements JSON helpers.
- Asset pipeline uses `nlohmann::json`.

### Status
✅ Done (Milestone M1). 

---

## Reflection

**Decision:** A single reflection registry drives serialization, the editor inspector, Lua field access, RPC schemas, and test coverage.

### Alternatives considered
- Separate registries per subsystem.
- Code‑generation of reflection data.

### Reasons
- Consistency across subsystems.
- Easier to maintain a single source of truth.
- Enables automated schema generation for RPC.

### Consequences
- Registry API must be expressive enough for all uses.
- Runtime overhead for reflection is acceptable.

### Where specified/implemented
- Design doc section 1.15.
- `src/banal/reflection/` contains the registry.
- Used in `src/banal/serialization/`, `src/banal/editor/`, `src/banal/scripting/`, and `src/banal/rpc/`.

### Status
✅ Done (Milestone M1). 

---

## Asset System

**Decision:** UUID handles, sidecar `.meta` files, derived‑data cache, and zstd‑compressed `.pak` for export.

### Alternatives considered
- Path‑based asset references.
- Flat file system without caching.
- Uncompressed asset bundles.

### Reasons
- UUIDs provide stable identity across renames and versioning.
- Meta files store version and import settings.
- Cache speeds up repeated asset loads.
- Compression reduces distribution size.

### Consequences
- Asset pipeline must generate UUIDs and meta files.
- Runtime must maintain an asset registry.
- Build system must pack assets into `.pak`.

### Where specified/implemented
- Design doc section 1.16.
- `src/banal/asset/` implements `AssetHandle`, `AssetMeta`, `AssetManager`.
- `src/banal/asset/packer/` creates `.pak`.

### Status
✅ Done (Milestone M2). 

---

## ECS

**Decision:** Use EnTT under a `Scene`/`Entity` wrapper; 25 components; deferred destroy; deterministic update order.

### Alternatives considered
- Custom ECS.
- Other third‑party ECS (entt, flecs, legion).

### Reasons
- EnTT is lightweight and well‑maintained.
- Wrapper abstracts ECS internals from engine users.
- Deferred destroy prevents invalid references during update.
- Deterministic order ensures reproducible simulations.

### Consequences
- ECS API is constrained by EnTT limits.
- Update order must be explicitly coded.

### Where specified/implemented
- Design doc section 1.17.
- `src/banal/ecs/` contains `Scene`, `Entity`, component definitions.
- Update loop in `src/banal/runtime/` enforces order.

### Status
✅ Done (Milestone M3). 

---

## Prefabs

**Decision:** Prefab assets are sub‑trees with per‑field override tracking and propagation; no nesting in 1.0.

### Alternatives considered
- Full scene graph nesting.
- Flat prefab list.

### Reasons
- Simplifies prefab loading and instantiation.
- Override tracking allows customizations without deep copying.

### Consequences
- Prefab system must store override metadata.
- Editor UI must expose override controls.

### Where specified/implemented
- Design doc section 1.18.
- `src/banal/ecs/prefab/` handles prefab logic.
- Asset pipeline serializes overrides to meta files.

### Status
✅ Done (Milestone M3). 

---

## Renderer

**Decision:** Implement a clustered forward+ renderer with a depth/normal pre‑pass, a fixed pass list, NVRHI‑style abstraction over Vulkan, and HLSL→SPIR‑V via DXC/ShaderMake.

### Alternatives considered
- Deferred renderer.
- Forward‑only renderer.
- OpenGL or DirectX backend.
- Hand‑rolled Vulkan without NVRHI abstraction.

### Reasons
- Forward+ balances performance and simplicity.
- Fixed pass list removes frame‑graph complexity.
- NVRHI abstraction enables easy backend swaps and testing.
- HLSL source eases shader authoring.

### Consequences
- Requires a robust NVRHI implementation.
- Vulkan backend must handle barrier tracking and command buffers.
- Shader pipeline needs a conversion step.

### Where specified/implemented
- Design doc section 1.19.
- `src/banal/renderer/` contains NVRHI, device, command buffer, pass list.
- Vulkan backend enabled with `BS_RENDERER_VULKAN`.
- ShaderMake script in `scripts/`.

### Status
🚧 In progress (Milestone M4). Real Vulkan backend validated on rootless Lavapipe; null backend completed.

---

## Materials

**Decision:** Use glTF metallic‑roughness PBR, GGX + height‑correlated Smith, multiscatter compensation.

### Alternatives considered
- Custom shading model.
- Simplified Lambertian.

### Reasons
- Industry‑standard PBR provides realistic results.
- GGX + Smith produce physically accurate specular.
- Height correlation improves micro‑facet shading.
- Multiscatter compensation addresses energy conservation.

### Consequences
- Shaders must implement GGX, Smith, and height mapping.
- Asset pipeline must export normal maps.

### Where specified/implemented
- Design doc section 1.20.
- Shaders in `src/banal/renderer/shaders/`.
- Material serialization in `src/banal/renderer/materials/`.

### Status
🚧 In progress (Milestone M4).

---

## IBL

**Decision:** Convert HDRI to cube map → SH9 diffuse + GGX prefiltered specular + DFG LUT at startup.

### Alternatives considered
- Environment map sampling only.
- No pre‑filtering.

### Reasons
- SH9 diffuse allows efficient diffuse IBL.
- GGX prefiltering matches specular BRDF.
- DFG LUT improves BRDF integration.

### Consequences
- Requires GPU compute for prefiltering.
- Runtime must load pre‑filtered maps.

### Where specified/implemented
- Design doc section 1.21.
- `src/banal/renderer/ibl/` contains IBL generation code.

### Status
🚧 In progress (Milestone M4).

---

## Shadows

**Decision:** Stable Cascaded Shadow Maps (4 cascades) + PCSS; spot atlas with PCSS; point cube maps with PCF.

### Alternatives considered
- Single‑pass shadows.
- No PCSS.

### Reasons
- Cascaded shadows reduce shadow aliasing.
- PCSS softens edges.
- Spot atlas improves performance.

### Consequences
- Requires depth pre‑pass for cascades.
- PCSS kernel calculations.

### Where specified/implemented
- Design doc section 1.22.
- `src/banal/renderer/shadows/` handles cascade logic.

### Status
🚧 In progress (Milestone M4).

---

## Ambient Occlusion

**Decision:** GTAO at half resolution with spatial denoise, bent‑normal specular occlusion, multi‑bounce.

### Alternatives considered
- SSAO.
- No AO.

### Reasons
- GTAO provides high‑quality AO with low cost.
- Bent‑normal gives better lighting.

### Consequences
- Adds extra render pass.
- Requires additional compute.

### Where specified/implemented
- Design doc section 1.23.
- `src/banal/renderer/ao/` implements GTAO.

### Status
🚧 In progress (Milestone M4).

---

## HDR

**Decision:** RGBA16F buffers, threshold‑free bloom, histogram exposure, ACES default, explicit sRGB encode, FXAA.

### Alternatives considered
- 8‑bit buffers.
- Different tone mapping.

### Reasons
- 16‑bit preserves HDR detail.
- Bloom without threshold gives natural glow.
- Histogram exposure adapts to scene.
- ACES aligns with filmic response.

### Consequences
- Requires HDR rendering pipeline.
- Extra compute for exposure and bloom.

### Where specified/implemented
- Design doc section 1.24.
- `src/banal/renderer/hdr/` implements bloom, exposure, tone mapping.

### Status
🚧 In progress (Milestone M4).

---

## Physics

**Decision:** Use Jolt Physics 5.x; fixed 60 Hz; explicit push/step/pull sync; contacts queued and dispatched on main thread.

### Alternatives considered
- Bullet, PhysX, Havok.

### Reasons
- Jolt offers deterministic stepping and low overhead.
- Fixed tick ensures reproducible simulation.
- Queued contacts simplify multi‑threading.

### Consequences
- Requires integration with ECS.
- API binding via EnTT components.

### Where specified/implemented
- Design doc section 1.25.
- `src/banal/physics/` wraps Jolt.

### Status
✅ Done (Milestone M5).

---

## Audio

**Decision:** Use miniaudio `ma_engine` with a VFS hook; support sources, listener, groups, one‑shot pool; null backend for tests.

### Alternatives considered
- OpenAL, FMOD, Wwise.

### Reasons
- miniaudio is lightweight, header‑only, and cross‑platform.
- VFS hook enables asset streaming.
- Null backend facilitates unit tests.

### Consequences
- Runtime must route audio to `ma_engine`.
- Audio API exposed to scripting.

### Where specified/implemented
- Design doc section 1.26.
- `src/banal/audio/` implements audio system.

### Status
✅ Done (Milestone M6).

---

## Scripting

**Decision:** Lua 5.4 + sol2; one class‑table script per entity; sandbox + watchdog; hot reload preserving state; coroutines.

### Alternatives considered
- Python, JavaScript, custom scripting language.

### Reasons
- Lua is lightweight and embeddable.
- sol2 provides type safety.
- Per‑entity script tables keep scope manageable.
- Sandbox prevents unsafe operations.
- Hot reload allows iterative development.

### Consequences
- Requires a scripting runtime per entity.
- Watchdog may drop scripts on errors.

### Where specified/implemented
- Design doc section 1.27.
- `src/banal/scripting/` wraps Lua and sol2.

### Status
✅ Done (Milestone M7).

---

## Editor UI

**Decision:** ImGui docking + ImGuizmo; undoable `EditorCommand`; play mode on a scene copy.

### Alternatives considered
- Custom GUI framework.
- Immediate mode UI via another library.

### Reasons
- ImGui is fast, developer‑friendly, and well‑documented.
- Docking allows flexible layout.
- Undo system ensures non‑destructive edits.
- Play mode isolation prevents runtime side effects.

### Consequences
- Editor must track command stack.
- Runtime must expose a minimal API for play mode.

### Where specified/implemented
- Design doc section 1.28.
- `src/banal/editor/ui/` implements ImGui panels.

### Status
📦 Scaffold (Milestone M8). Implementation pending.

---

## Agent Control

**Decision:** JSON‑RPC 2.0 over localhost HTTP with token authentication, served by the editor; front‑ends: `banalctl` CLI, `banalctl mcp`, batch files.

### Alternatives considered
- gRPC, plain sockets, custom protocol.

### Reasons
- JSON‑RPC is lightweight and language‑agnostic.
- HTTP makes it accessible from any tool.
- Token auth provides basic security.
- Multiple front‑ends improve ergonomics.

### Consequences
- Editor must run an HTTP server.
- CLI and MCP need RPC client.
- Security must be enforced.

### Where specified/implemented
- Design doc section 1.29.
- `src/banal/rpc/` implements server, CLI, MCP.

### Status
🟡 Scaffold (Milestone M9): JSON-RPC, HTTP, CLI, MCP and 34 of the specified 110 commands are implemented and validated. The remaining command families remain pending.

---

## Export Pipeline

**Decision:** Validate → collect → cook → pak → platform layout (.app with MoltenVK on macOS) → headless smoke test.

### Alternatives considered
- Direct packaging without validation.
- Only binary export.

### Reasons
- Validation catches errors early.
- Pak packaging reduces distribution size.
- Platform layout ensures correct runtime dependencies.
- Smoke test guarantees build integrity.

### Consequences
- Export tool must orchestrate multiple steps.
- Platform‑specific packaging scripts needed.

### Where specified/implemented
- Design doc section 1.30.
- `src/banal/export/` implements the validate → collect → pak → layout → manifest → smoke pipeline.
- `src/export-app/main.cpp` provides the `banalExport` command-line entry point.
- `tests/test_export.cpp` validates pak contents, manifest, deterministic output, and the copied runtime's `--pak` smoke path.

### Status
🟡 Milestone M10 is complete for the Linux/exportable headless path: deterministic `.bpak`, manifest, run scripts, copied runtime, and packaged-runtime smoke test are implemented and validated. macOS `.app` and MoltenVK packaging remain platform-specific work.

---

## Testing Strategy

**Decision:** Use doctest; five test layers; FeatureTest project; coverage gates; lavapipe GPU tests in CI.

### Alternatives considered
- GoogleTest, Catch2.
- No automated tests.

### Reasons
- doctest is header‑only and lightweight.
- Layered tests isolate concerns.
- FeatureTest covers high‑level scenarios.
- Coverage gates enforce quality.
- lavapipe tests validate GPU code without hardware.

### Consequences
- Test suite expands over time.
- CI must run on headless GPU host.

### Where specified/implemented
- Design doc section 1.31.
- `test/` contains doctest cases.
- CI config in `.github/workflows`.

### Status
📝 Partial (Milestone M11). Some layers and coverage gates still pending.

---

## Style

**Decision:** Adopt Hazel conventions: PascalCase types/functions, `m_/s_` prefixes, camelCase locals, tabs, Allman braces, Ref/Scope.

### Alternatives considered
- LLVM style.
- Custom conventions.

### Reasons
- Consistency with existing code.
- Familiar to contributors.

### Consequences
- All new code must follow conventions.
- Linter configuration required.

### Where specified/implemented
- Design doc section 1.32.
- `.clang-format`, `.clang-tidy`, `.editorconfig` enforce style.

### Status
✅ Done (Milestone M12).

---

# Summary

- All decisions documented in this file.
- Most decisions are implemented; renderer and related subsystems are in progress.
- The remaining milestones (export, testing, editor UI, agent control) are pending.

End of Decisions & Rationale.
