# GameEngine — Technical Architecture Assessment

**Baseline audited:** `GameEngine_Milestone10_Audit`, 59 archive entries (source, tests, config and docs), C++17 / OpenGL 3.3 / Dear ImGui. This is an inspection of the source archive, **not** a claim that the editor was executed. **Scope:** architecture inventory and roadmap; no claims that broad feature families are production-ready. Status definitions: `IMPLEMENTED` means an identifiable implementation exists and its limited scope is testable; `PARTIALLY IMPLEMENTED` means a real subset exists; `NEEDS IMPROVEMENT` means useful functionality exists with material limitations; `BROKEN` means an observed reproducible defect; `MISSING` means no implementation was found. Statuses are **for the stated capability**, not a quality certification.

## 1. Repository inventory and boundaries

| Module | Source / interface | Actual responsibility | Status |
|---|---|---|---|
| Scene model | `Scene.h/.cpp` | IDs, names, selection, primitive/light data, name caches, transform fields | IMPLEMENTED (flat model); NEEDS IMPROVEMENT (component ownership) |
| Commands | `CommandSystem.h/.cpp` | Command registry, argument parsing, scene mutation, clipboard, console, save/load, Git commands | IMPLEMENTED; NEEDS IMPROVEMENT (coupled to multiple services) |
| Undo | `UndoHistory.h/.cpp` | Command actions, entity-level diffs/coalescing, add-specific command | IMPLEMENTED |
| Persistence | `SceneSerializer.h/.cpp`, `SafeFileIO.*`, `ProjectPaths.*` | Versioned `.scene` text, transactional load, temp-file replacement, project resolution | IMPLEMENTED; NEEDS IMPROVEMENT (migration/version-policy and concurrent writes) |
| Play runtime | `RuntimeSession.h/.cpp` | Edit/Debug/Release play state, pause, temporary scene snapshot/rollback, elapsed-time counter | PARTIALLY IMPLEMENTED (not standalone runtime; no fixed simulation step in baseline) |
| Renderer | `Renderer.h/.cpp`, `PrimitiveMesh.*` | OpenGL 3.3 forward Blinn-Phong, framebuffer, procedural grid, primitives, light uniforms, camera, picking | PARTIALLY IMPLEMENTED for rendering engine |
| Editor | `EditorApp.h/.cpp`, `main.cpp` | ImGui docking, Hierarchy, Inspector, Explorer, terminal, scene text editor, toolbar, viewport, Git panel | IMPLEMENTED for basic editor; NEEDS IMPROVEMENT for scale / workflow |
| VCS integration | `VersionControl.h/.cpp` | Safe argument passing to real Git; local repo, snapshots, branches, status, history, scene revision retrieval | PARTIALLY IMPLEMENTED for team workflow |
| Automated tests | `tests/*.cpp` | 7 CTest executables in baseline: parser, selection, runtime, regressions, Git, primitive commands, audit | IMPLEMENTED for core paths; MISSING graphics/editor integration and CI |
| Build/dependencies | `CMakeLists.txt` | Separate core library and editor executable; pinned GLFW/GLM/ImGui/GLAD via FetchContent; optional core-only build | IMPLEMENTED; NEEDS IMPROVEMENT reproducibility/offline builds/CI |
| Sample content | `commands/*.txt`, `scenes/main.scene` | Object templates and example scene | IMPLEMENTED |

**Dependency direction today:** `GameEngine` editor (GLFW + ImGui + Renderer) -> `GameEngineCore` (Scene, CommandSystem, RuntimeSession, Git, serialization, procedural meshes). `GameEngineCore` has no OpenGL/ImGui dependency. However gameplay runtime is not a separate executable and `RuntimeSession` currently operates on the same editor-owned Scene. Any game-export pipeline needs an independent runtime target, not an editor plugin pretending to be a runtime.

## 2. Capability matrix (requested A–T)

Each comma-separated item in a status cell shares that classification. Features not named individually in a cell are not presumed present.

| Area | Status | Capabilities (evidence/scope) |
|---|---|---|
| **A Core** | IMPLEMENTED | Basic scene object IDs, error/log levels, filesystem paths and atomic text writes, `.scene` serialization, basic vector type, undo-command interface |
| | PARTIALLY IMPLEMENTED | Time management (`RuntimeSession::tick`), event dispatch (commands/input callbacks), resource ownership (RAII in some file/process paths), platform abstractions (Windows/POSIX branches only), logging (in-editor console) |
| | MISSING | Custom allocators, job/thread pool, general synchronization framework, general event bus, reflection/type registry, quaternion math in scene API, typed resource handles/asset manager, pooling, crash reporter |
| **B Rendering** | IMPLEMENTED | OpenGL 3.3 forward lit mesh drawing, directional/point lights (max 8), framebuffer viewport, picking, infinite procedural grid, primitive meshes, Blinn-Phong, basic shader diagnostics |
| | PARTIALLY IMPLEMENTED | Materials (object tint), shader management (embedded GLSL), mesh optimization (indexed geometry), camera culling (basic visibility only) |
| | MISSING | Deferred/PBR pipeline, GPU-driven/instancing, render graph, shadow maps/CSM, GI, AO, SSR, ray tracing, HDR/post FX/bloom/motion blur/DOF/TAA, texture streaming, LOD/HLOD, occlusion culling, shader graph |
| **C Scene/world** | IMPLEMENTED | One flat scene, object transforms, lights, save/load with backward-compatible scene format |
| | PARTIALLY IMPLEMENTED | Scene management (single active scene, project scenes directory) |
| | MISSING | ECS/actor components, parent/child hierarchy, transform propagation, prefab instances, multi-scene streaming, world partition, terrain/water/foliage, procedural world, navmesh |
| **D Physics** | MISSING | Rigid bodies, collisions/responses/layers, ray/shape casts as gameplay API (editor object picking is not physics), joints, soft body, cloth, ragdoll, vehicle, destruction, fixed-step physics/interpolation, physics debugging |
| **E Animation** | MISSING | Skeleton/clips/blend trees/state machines, IK/FK, retargeting, motion matching, morphs/faces, root motion and animation events/editors |
| **F Audio** | MISSING | 2D/3D/spatial playback, attenuation, occlusion, reverb, mixer/effects, streaming/music/graph |
| **G Input** | IMPLEMENTED | Mouse/keyboard editor controls, viewport capture, shortcuts |
| | MISSING | Game-facing input actions/contexts, rebinding, gamepad/touch/VR controllers, vibration |
| **H Scripting** | PARTIALLY IMPLEMENTED | Text-file *data templates* and command interpreter; these are **not** gameplay scripts |
| | MISSING | Gameplay script runtime, C++ gameplay API/SDK, visual scripting graph, hot reload, script breakpoints, extension API |
| **I AI** | MISSING | Behavior trees/state machines, navmesh/pathfinding/A*, perception, EQS, crowd, utility AI/GOAP |
| **J Networking** | MISSING | TCP/UDP abstraction, serialization protocol, authoritative server, replication/prediction/reconciliation, interpolation/rollback, dedicated server, profiling |
| **K UI (game runtime)** | PARTIALLY IMPLEMENTED | Dear ImGui-based *editor UI* (not a game UI framework) |
| | MISSING | Runtime canvas/widgets/anchors/responsiveness/animations/events, localization/text system, visual game UI editor |
| **L Particles/VFX** | MISSING | Emitters, CPU/GPU particles, collisions/trails, procedural/volumetric effects, VFX graph/editor |
| **M Assets** | PARTIALLY IMPLEMENTED | Explorer and primitive template files; procedural mesh generation |
| | MISSING | Asset registry/metadata/importers, dependency graph, reimport, compression, asset cooking/packaging, async/streaming, versioned import settings, texture/mesh import |
| **N Professional editor** | IMPLEMENTED | Basic scene viewport, hierarchy, inspector, content file explorer, terminal, docking, Play/Pause/Stop, Undo/Redo, Git panel |
| | PARTIALLY IMPLEMENTED | Basic text editor, transform editing, simple mouse picking, basic scene selection, debug stats |
| | MISSING | Multi-selection, scene gizmos for translate/rotate/scale, drag/drop asset placement, multi-viewport, dedicated material/shader/animation/terrain/particle/audio/UI editors, integrated debugger, editor extension API, single-frame stepping (baseline) |
| **O Profiling/debug** | IMPLEMENTED | Runtime console, basic FPS/time/frame stats, OpenGL compile/link errors |
| | MISSING | CPU/GPU/memory/thread/network profilers, frame timeline, granular draw-call inspector, physics debug, crash reporting, GPU capture integration |
| **P Builds/deployment** | IMPLEMENTED | CMake Debug/Release build configurations; core-only tests; Windows and Linux build logic |
| | PARTIALLY IMPLEMENTED | macOS (OpenGL 3.3 forward-compatible GLFW hint, unverified); platform-specific Git launching |
| | MISSING | Development runtime profile distinct from compiler config, runtime target, builds for mobile/consoles, asset cooking/runtime packaging, build automation/CI, patches/DLC, installer |
| **Q Collaboration** | IMPLEMENTED | Local Git init/status/commits/branches and scene revision import, Git processes with separate Win32/POSIX code |
| | PARTIALLY IMPLEMENTED | Remote collaboration possible via external Git/VS Code, not fully surfaced in editor |
| | MISSING | Perforce, locking/merge conflict resolution UI, real-time multiuser session, push/pull UI |
| **R Plugins** | MISSING | Stable plugin SDK/API, dynamic/static plugin registration, custom components/importers, dependency/permission manager |
| **S Advanced** | PARTIALLY IMPLEMENTED | Scene save/load and procedural primitive generation |
| | MISSING | Weather, destruction, cinematics/video, abilities, replay, VR/AR, accessibility framework, anti-cheat |
| **T Developer ecosystem** | PARTIALLY IMPLEMENTED | README, command examples, architecture notes, regression tests |
| | MISSING | Versioned C++ API docs, public SDK, sample game, templates/toolchain CLI, tutorials, plugin and asset marketplaces |

**Known broken features from inspection:** no *new* issue was established through reproduction in this baseline audit; previously reported faults have tests in `AuditTests.cpp` and others. Unverified GUI/GPU behavior must not be labeled `IMPLEMENTED AND VERIFIED` merely because code exists. **Known limitations:** renderer light count 8; serializer 10,000 objects/16 MiB file; editor text buffer 8 MiB; scene objects have mutable public fields and no hierarchy; Git calls without timeout may block; dependency fetch needs network. These constraints are implementation facts rather than immediate confirmed bugs.

## 3. Architecture, risks, technical debt

- **P0 — data integrity:** keep load transactional and Save blocked when recovery is needed; include crash/recovery tests and filesystem fault injection. Scene save uses a predictable `.tmp` path, so concurrent saves from multiple processes are not safe; require file ownership/locking or unique temp writes before team editing expands.
- **P0 — reproducibility and release gate:** baseline core CTest exists but no repository CI configuration. Preserve platform build matrix; editor and rendering changes must be tested on Windows/GLFW/OpenGL and at least one Linux GPU before being called verified.
- **P1 — simulation foundation:** `RuntimeSession::tick` increments render-frame count with variable delta; no fixed update clock, frame step or interpolation. Physics, animation and replay would otherwise depend on FPS.
- **P1 — component boundaries:** `SceneObject` is a closed struct with `type` and light fields; prefabs, physics and animation should not each add more unrelated fields. An incremental component store with stable IDs is preferable to a rewrite; keep legacy serializer readable.
- **P1 — gameplay runtime isolation:** EditorApp owns the only run loop, input, and Renderer; create a separate runtime executable after scene/component/time interfaces stabilize. Do **not** make shipping games link Dear ImGui.
- **P1 — asset pipeline:** no import/registry/IDs, making prefab references, animation clips, textures and reproducible cooking impossible. Start with paths + GUIDs and deterministic import metadata, then dependency/reimport features.
- **P1 — input action mapping:** hard-coded keyboard navigation in EditorApp cannot be reused by gameplay and does not support rebinding.
- **P2 — graphics:** renderer is a monolith with shader strings and limited lights; extract resource ownership/shader/renderer interfaces before PBR or deferred rendering. Graphics work must have GPU integration tests.
- **P2 — concurrency:** Git has a mutex and background read query, but no general job cancellation or timeout; do not mix network operations into the render thread. Introduce narrowly scoped async tasks before a global job system.
- **P2 — scale:** flat `std::vector<SceneObject>` with mutable objects invalidates lookup caches. `ImGuiListClipper` helps hierarchy rendering, not every operation; need mutation APIs and perf regression gates before million-object worlds.
- **P3/P4 — advanced features:** avoid implementing ray tracing, open worlds, multiuser realtime, and marketplaces before runtime, assets, streaming and profiling exist.

## 4. Dependencies and execution sequence

```text
Build/test gates + data integrity (P0)
    |-> deterministic fixed simulation clock + pause/step (P1)
    |      |-> physics fixed update -> interpolation -> animation -> replay/network prediction (P1-P3)
    |-> scene components / stable ID migration (P1)
    |      |-> transform hierarchy -> prefabs -> serialization versioning -> streaming/world partition
    |-> asset IDs/registry/import (P1)
    |      |-> materials/textures/models -> animation/sound -> cooking/packaging
    |-> standalone runtime + action input contexts (P1)
    |      |-> sample game + gameplay API -> scripting/plugin SDK -> multiplayer
    |-> renderer resource/shader isolation (P2)
           |-> shadows/PBR -> profiling -> culling/instancing -> deferred/HDR/post -> advanced graphics
```

Recommended slices, **one vertical feature at a time**, each with a build/test/review gate:

1. **P0** Add a CI core-test matrix (Linux/Windows), build reproducibility checks, crash-safe scene save tests. Implement only after confirming upstream workflow conventions.
2. **P1** Extend the existing `RuntimeSession` with a bounded fixed-step accumulator and explicit paused single-step; retain its public Play/Stop contract. This is the **first small code slice** selected for this milestone, because it unlocks physics/animation without new dependencies.
3. **P1** Add transform hierarchy as an opt-in component with migration path and ID-based references; keep v2/v3 scene reads.
4. **P1** Introduce read-only asset registry, persistent GUIDs, and importer plug points before adding model textures or audio files.
5. **P1** Extract a standalone player loop with no EditorApp/ImGui link and input action contexts.
6. **P2** Add shader/resource ownership interfaces and OpenGL smoke test infrastructure; then shadows/PBR iteratively.
7. **P2** Implement profiler instrumentation and bounded background tasks; use data to prioritize optimization.
8. **P3–P4** Advanced rendering, networking, streaming, high-end AI and creator ecosystem only after preceding gates.

## 5. Verification protocol / first code slice

Before change: configure `-DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON`; run 7 baseline tests. After change: rerun 7+ dedicated tests; use warnings-as-errors and sanitizers if available; do not claim full editor/GPU validation unless run. `RuntimeSession` must remain copy-isolated: Stop restores the original scene; paused time must not accumulate hidden debt; frame step must advance **one** fixed tick, not a render-frame duration; clamp large/invalid deltas. Existing `simulatedFrames()` is a historical render-iteration counter and should retain that meaning for backward compatibility; introduce a separate `simulationSteps()` measure.


**Post-assessment update:** The fixed-step/Pause-Step P1 slice described above has now been implemented and verified in headless core tests. See [FOUNDATION_CHANGE_REPORT.md](FOUNDATION_CHANGE_REPORT.md). The matrix documents the *pre-change baseline*; the updated Play timer is still only a partial time-management foundation, not complete physics or animation.
