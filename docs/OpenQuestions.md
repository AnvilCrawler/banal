# banal — Open Questions & Risks (M15 / Spec Ch. 17)

**Status:** implemented — milestone M15 deliverable.
**Sources:** `docs/DESIGN.md` §"Decisions needed from the owner", §"Key decisions at a glance", the engine-name decision (Open Question Q1), and risks clearly implied by the spec and by `PLAN.md` execution notes. No questions beyond these sources are listed.

Decision owner for all rows: **the project owner** (the human steering the engine), unless noted otherwise.

---

## 1. Open questions

| ID | Question | Decision owner | Recommended default | Rationale | Status | Where specified |
|----|----------|----------------|---------------------|-----------|--------|-----------------|
| Q1 | Engine name (and namespace/macro prefix). Candidates considered: banal, Kiln, Lodestone, Tessera, Keystone, Orrery. | Owner | **banal** (namespace `banal`, macros `BS_`) — hard volcanic rock, "solid as a rock" is the brief; short, easy to say, no major engine with this name. | Chosen in M0 (task M0.1); rename applied spec-wide in M0. | ✅ Decided (M0) | DESIGN.md engine-name section; 01-Architecture.md §1.8 token table |
| Q2 | macOS GPU driver for exported games and editor. | Owner | Ship **MoltenVK** as the requirements say, while tracking **KosmicKrisp**, which Khronos now recommends for Apple Silicon. | MoltenVK is the proven, widely deployed Vulkan-on-Metal layer; KosmicKrisp is newer and still maturing, so it is tracked rather than adopted yet. | ⬜ Awaiting owner call | 12-Export (platform layout, `.app` with MoltenVK on macOS) |
| Q3 | Is skeletal animation in scope for 1.0? | Owner | **Out of 1.0** (default: yes, out). | Keeps the renderer, ECS component list (25 components) and asset pipeline at contract level without an animation subsystem; can be added post-1.0 without breaking the fixed pass list or serialization. | ⬜ Awaiting owner call | 05-ECS (component list), 06-Renderer (animation deferred) |
| Q4 | Code signing / notarisation for exported games. | Owner | **Ad-hoc signing only** until the owner provides Apple Developer / Windows certificates. | Signing and notarisation need owner-held certificates and accounts; the export pipeline (validate → collect → cook → pak → layout → smoke test) works unsigned, so signing is a drop-in step once credentials exist. | ⬜ Awaiting owner call | 12-Export (platform layout step) |
| Q5 | Self-hosted GPU runners for Windows/macOS nightly tests. | Owner | **Add before 1.0** (default: yes). | CI currently relies on lavapipe for GPU tests; native Windows/macOS GPU coverage is needed for golden frames and driver regressions before the 1.0 release. | ⬜ Awaiting owner call | 13-Testing & CI (nightly workflow) |
| Q6 | Repository and licence for the implementation phase. | Owner | **New GitHub repo owned by the user, MIT licence.** | Matches the plan header (MIT, AnvilCrawler/banal) and keeps the engine open for agent-driven contribution; a fresh repo avoids carrying spec-draft history. | ⬜ Awaiting owner call | Repository layout / 02-Dependencies & platforms; PLAN.md header |

## 2. Risks (named or clearly implied by the spec)

| ID | Risk | Decision owner | Recommended default / mitigation | Rationale | Status | Where specified |
|----|------|----------------|----------------------------------|-----------|--------|-----------------|
| R1 | Vulkan SDK is the **only system dependency**; hosts without it (or without a GPU) cannot build/run the real renderer path. | Owner (infra) | Keep the null CPU backend as the always-available fallback; validate the Vulkan path on lavapipe in CI and on a provisioned host with the SDK. | The unprivileged container initially lacked GPU/root, so the renderer shipped a null backend first; the real `VulkanDevice` path is validated headless on lavapipe behind `BS_RENDERER_VULKAN`. | 🟡 Mitigated in practice | 02-Dependencies; 06-Renderer; PLAN.md M4 notes |
| R2 | macOS driver choice (Q2) could force a late swap if KosmicKrisp matures faster than expected. | Owner | Track KosmicKrisp; re-evaluate at each release candidate before 1.0. | Khronos now recommends it for Apple Silicon; adopting it early risks instability, ignoring it risks shipping a stale driver. | ⬜ Open | 12-Export |
| R3 | Golden-frame GPU tests depend on lavapipe/driver behaviour; cross-driver drift can make goldens non-deterministic. | Owner (test infra) | Gate goldens on lavapipe in CI; add native GPU runners (Q5) before 1.0 to catch driver-specific divergence. | Deterministic simulation is a stated requirement (test strategy depends on it); GPU float differences are the main threat to golden stability. | ⬜ Open | 13-Testing & CI (goldens, lavapipe GPU tests) |
| R4 | M9 agent-control surface is scaffolded with 34 of the specified 110 commands; the remaining families (asset, prefab, script, physics, audio, input, screenshots, export) are deferred. | Owner (schedule) | Complete the remaining command families in M9 before editor/export milestones depend on them. | Agent control is the primary interface; export and editor acceptance criteria assume the full command set responds. | 🟡 In progress | 11-Agent control (full command set) |
| R5 | Prefab nesting is out of scope for 1.0; games needing nested prefabs will hit a spec limit. | Owner | Keep "no nesting in 1.0"; document the limitation and revisit post-1.0. | Per-field override tracking and propagation are already defined for subtree assets without nesting; nesting would complicate the override model. | ⬜ Open (accepted scope limit) | 05-ECS / Prefabs |

## 3. Decisions already recorded (not open)

For completeness, these come from the "Key decisions at a glance" and are settled; they are listed here so the open list above is not confused with them:

- Editor model: standalone `banalEditor`; games run on `banalRuntime` (stripping verified by CI symbol check).
- Configs: Debug / Release (editor + runtime), Dist (runtime only).
- Dependencies: FetchContent pinned to SHAs; single-file libs vendored; Vulkan SDK the only system dependency.
- Serialization: JSON everywhere, versioned with migrations; binary only for cooked assets.
- ECS: EnTT behind Scene/Entity wrappers; 25 components; deferred destroy; deterministic update order.
- Renderer: clustered forward+ with depth/normal prepass; fixed pass list; HLSL → SPIR-V via DXC/ShaderMake.
- Physics: Jolt 5.x, fixed 60 Hz, explicit push/step/pull sync.
- Audio: miniaudio with VFS hook; null backend for tests.
- Scripting: Lua 5.4 + sol2; sandbox + watchdog; hot reload preserving state.
- Agent control: JSON-RPC 2.0 over localhost HTTP with token auth; banalctl CLI, MCP, batch files.
- Export: validate → collect → cook → deterministic pak → platform layout → headless smoke test.
- Testing: doctest; 5 layers; coverage gates; lavapipe GPU tests in CI.
- Style: Hazel conventions.

---

*Acceptance (PLAN.md M15): all open questions have a default recorded — satisfied by §1 (Q1–Q6) and §2 (R1–R5).*