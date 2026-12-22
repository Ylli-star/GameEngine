# Architecture Foundation — implementation and verification report

## Baseline and decision

The source was inspected before changing code. Inventory and A–T capability matrix: [ENGINE_ARCHITECTURE_ASSESSMENT.md](ENGINE_ARCHITECTURE_ASSESSMENT.md). Baseline core tests: **7/7 Passed** (Linux, Release, editor OFF). The first implemented slice is a bounded **60 Hz fixed simulation clock inside the existing RuntimeSession**, not a new engine or a replacement for an existing service. It is a P1 dependency for future physics, animation, replay and game-time input. No new external dependencies, scene schema changes or user-content modifications.

## Code changes

- `include/RuntimeSession.h`, `src/RuntimeSession.cpp`: retained `start/stop/tick/setPaused/moveSelected` and old `simulatedFrames()` observable behavior. Added fixed 1/60s scheduler, `stepsThisFrame()`, `simulationSteps()`, `interpolationAlpha()`, `requestSingleStep()`. Invalid/negative/nonfinite deltas are ignored. A single rendering frame contributes at most 100ms of simulation time (six fixed updates); pause discards fractional debt; a queued single-step advances exactly once on the next tick; Stop restores the original scene and resets all clock state.
- `src/EditorApp.cpp`, `include/EditorApp.h`: Pause now exposes **Step** in the Viewport toolbar. Debug overlay shows fixed-step count separately from render-frame count. Existing Play movement uses the scheduled fixed-step duration rather than variable `lastFrameDelta_`; camera navigation remains render-delta-based (correct for editing camera).
- `tests/FixedStepTests.cpp`, `CMakeLists.txt`: a new standalone core-only CTest target covers boundaries, floating-point time input, pause/resume, stepping, large stalls, scene restoration and movement independence at 30 vs 144 FPS. Tests also verify the same 60 updates/second at 30/60/120/144 FPS.

## What is NOT implied by this change

This is a simulation **time scheduler**, not a physics engine or an executable game runtime. The scheduler counts fixed updates and drives the editor's simple Play movement. It does not yet invoke independent physics/AI/animation update callbacks, apply interpolation to rendering, or provide deterministic networking/replay. A future system should iterate all scheduled updates and preserve previous/current transforms for interpolation.

## Executed verification

| Target | Actual execution result |
|---|---|
| Before change, GCC Release core build | 7/7 CTest passed |
| After change, GCC Release core build | 8/8 CTest passed |
| After change, GCC Debug `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror` with ASan + UBSan | 8/8 CTest passed; no sanitizer reports in these test runs |
| After change, Clang Release with same warning flags and `-Werror` | 8/8 CTest passed |
| Full editor configuration (no dependency downloads, `FETCHCONTENT_FULLY_DISCONNECTED=ON`) | **Unable to configure**: GLFW/GLM/ImGui/GLAD source trees absent; no OpenGL/GUI build or GPU test was run |
| Windows MSVC, macOS, mobile | **Not tested** in this environment |

No before/after FPS or GPU performance figures are claimed. The tiny fixed-step unit test does not establish visual behavior of the GUI's Step button on Windows.

## Review and remaining risks

- Only the intended runtime, editor, build/tests and documentation are changed. `scenes/`, `commands/`, `VersionControl`, renderer shaders, serialization, Undo and input bindings are retained.
- Fixed updates are capped at six for a render frame; this deliberately slows simulated time after a sufficiently long stall rather than performing unbounded catch-up. Long-term physics should expose this policy in project settings.
- Play input samples keys once per rendered frame, then applies the aggregate duration of this frame's fixed ticks. For simple translation this is sufficient; for interactions, collisions and input edges it must be replaced by an action event queue and per-fixed-tick dispatch.
- `requestSingleStep()` coalesces multiple requests before one tick into one fixed update. It does not queue arbitrary numbers of steps.
- Existing `simulatedFrames()` remains the number of accepted (positive finite) render ticks, not the new count of fixed simulation updates. Use `simulationSteps()` for the latter.
- Need Windows MSVC build, Play/Pause/Step visual test, keyboard focus test, HiDPI viewport check, and a GPU rendering smoke test before calling the full editor verified.

## Next logical slice

P0 CI build/test matrix + scene durability fault-injection is a priority before expanding surface area. After the release gates are in place: an incremental stable-ID component/transform-hierarchy migration with backward-compatible serializer, then asset registry and standalone runtime. Avoid adding full physics or PBR before those interfaces exist.

## Windows verification commands

```powershell
cd "$env:USERPROFILE\Downloads\GameEngine_ArchitectureFoundation"
cmake -S . -B build -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build --build-config Release --output-on-failure
# Only after a successful editor build:
.\build\Release\GameEngine.exe
```

In the editor: create/select a cube -> **Debug Test** -> **Pause** -> **Step**; check that fixed steps increment one at a time; **Resume** to run; **Stop** must restore the pre-Play scene. These instructions describe a manual test to perform, **not** a test already passed.
