# GameEngine Milestone 10 — Comprehensive Audit and Engineering Report

**Date:** 2026-11-14  
**Baseline:** GameEngine Milestone 9 Strict Hotfix  
**Implementation:** Direct modifications to the existing C++17 codebase; no new third-party library dependencies.

## 1. Fixed / implemented (A–K)

| ID | Root cause | Fix implemented | Verification |
|---|---|---|---|
| **A — Scene load / data loss** | Startup ignored a failed `main.scene` load, treating the initial empty scene as clean; subsequent Save could replace the damaged original. Git branch operations changed branches before validating the target scene. | `EditorApp::initialize` inspects the file, reports a blocking recovery state and opens a visible error dialog. `CommandSystem` prohibits `save main` while the working scene cannot be safely loaded; separate `save recovery` is allowed but does not clear the protection. `load` parses into a detached scene first. `vc switch`/`vc branch-from` preflight the target commit's scene before checking out and parse the on-disk scene after switching. A post-checkout failure preserves in-memory data and blocks Save. Saving/loading a separate filename does not mark `main.scene` clean. | Automated core tests for corrupt merge markers, preserving memory and on-disk content, blocked Save, recovery and Git preflight; actual ImGui dialog not run. |
| **B — O(n³) add** | Repeated linear name lookup and earliest-suffix rescans, compounded by copying the full Scene for every add/duplicate/paste Undo operation. | `Scene` has a case-insensitive indexed name lookup and incremental suffix hint; the transparent comparator accepts `string_view` without allocating the lookup key. Indices rebuild after legacy mutable access; add/delete/rename/load maintain their consistency. A dedicated `SceneAddCommand` stores only the added object and its prior selection for Undo/Redo. Preview-only `uniqueName()` does not consume a suffix. | 2,000 direct adds, 1,200 command adds, rename/delete, duplicate/paste Undo/Redo; Release benchmark below. |
| **C — Float precision** | Inspector command strings used 8 significant digits even though exact binary32 round-trips may need 9. | Shared `CommandFormatting` uses `numeric_limits<float>::max_digits10` and classic locale; vector and light inspector commands use it. Serializer already uses this precision. | 400 randomized position/color command+serialization cycles, 1,000 accumulated nudges, one-ULP light intensity test. Actual ImGui DragFloat edits not GPU-tested. |
| **D — UTF-8 truncation** | Cutting at a raw byte offset could split multi-byte code points. | Strict UTF-8 validation and boundary-respecting truncation before appending unique-name suffixes. Retains 128-byte name limit; ASCII case-folding retained for compatibility. | Multi-byte boundary, malformed UTF-8 and suffix tests. |
| **E — Literal `none`** | Deselect keyword and object-name lookup were conflated. | Tokenizer records whether a token was quoted: `select none` deselects; `select "none"` selects the literal object. | Automated parser tests. |
| **F — Numeric values / scale** | Syntax and range errors were conflated; near-zero scale could produce ill-conditioned inverse and normal matrices. | `from_chars` numeric parsing distinguishes `Syntax` versus `OutOfRange`; finite coordinate bounds are ±100000. A scale component must have `abs(value) >= 0.0001`, and validation is applied in commands, scripts, Scene construction and deserialization. | Large values, syntax errors, `1e-30`, negative near-zero, valid negative scale and invalid scene-load tests. |
| **G — Unsaved Explorer edits** | Reopening the same file bypassed dirty-buffer protection; content was loaded before the 8 MiB check. | A single `requestOpenTextFile` path requires Save/Discard/Cancel whenever buffer is dirty, including same-file selection. `openTextFile` performs `file_size` preflight; chunked bounded reads protect from growth during read and only replace the editor buffer after a complete successful read. | UI review + pure policy/limit unit tests; modal behavior needs Windows UI testing. |
| **H — Play selection and tips** | Empty-space clicking deselected the runtime-controlled entity; unchanged selection repeatedly emitted tips. | Empty clicks during Play leave the controlled selection intact; selecting an unchanged ID avoids generating a duplicate set of tips. | Source review; requires GUI interaction test on Windows. |
| **I — Git process ownership and concurrency** | Unprotected inheritable handles/pipes; async Git reads could run concurrently with commit/index writes. | RAII handles, Windows extended startup with explicit allowed inherited handle list, POSIX CLOEXEC pipes with `posix_spawnp` and scoped file actions, EINTR handling, bounded output and exit/wait checks. Process mutex serializes concurrent Git operations, including multi-call commit/checkout transactions; read-only queries use `--no-optional-locks`. | Real Git init/snapshot/branch/preflight and 4 concurrent readers plus snapshot; Linux FD count check. Windows `CreateProcessW` code not built here. |
| **J — Large Hierarchy** | UI built all object rows and allocated a label string for each every frame. | `ImGuiListClipper` iterates visible rows only; stack label buffer and stable `PushID`; preserves click and double-click Rename. | Source review; rendering performance at 10k entities requires a GPU/Windows test. |
| **K — Initialization/shutdown** | `argv[0]` dereference assumed non-null; failed backend initialization leaked the ImGui context. | Guard `argc`, `argv` and `argv[0]`; separate ImGui context/GLFW/OpenGL backend ownership flags ensure partial-initialization cleanup; Git error message is conditional on `_WIN32`. | Core build, source review; backend failure injection and Windows error path not executed. |

## 2. Modified files

| File | Purpose |
|---|---|
| `CMakeLists.txt` | Adds `AuditTests` and links platform-native Threads to the core. |
| `include/Scene.h`, `src/Scene.cpp` | Indexed unique naming, UTF-8-safe bounded name generation, suffix hints and cache invalidation. |
| `include/UndoHistory.h`, `src/UndoHistory.cpp` | Lightweight, reversible Add command to avoid per-add full-scene cloning. |
| `include/CommandSystem.h`, `src/CommandSystem.cpp` | Recovery state, transactional scene loads, guarded saves, Git branch preflight, parsed numeric errors and quoted `none`. |
| `src/SceneSerializer.cpp` | Validates scene name/scale, bounded input read, strong no-mutation-on-invalid-load behavior. |
| `include/VersionControl.h`, `src/VersionControl.cpp` | Historical scene preflight, per-process Git synchronization, restricted handle inheritance, RAII cleanup and platform-specific errors. |
| `include/EditorApp.h`, `src/EditorApp.cpp` | Recovery modal, dirty-file confirmation, 8 MiB preflight, hierarchy clipping, float command formatting, Play selection and ImGui initialization rollback. |
| `src/main.cpp` | Null-safe handling of executable name. |
| `include/NameValidation.h` | New UTF-8/ASCII-fold name helpers and allocation-free case-insensitive lookups. |
| `include/TransformValidation.h` | New centralized scale/coordinate validation rules. |
| `include/CommandFormatting.h` | New exact binary32 command formatting helpers. |
| `include/TextEditorSafety.h` | New testable 8 MiB/dirty-selection policy. |
| `tests/AuditTests.cpp` | New regressions for A–F and I plus policy-level G. |
| `README.md`, `AUDIT_REPORT.md` | Build, test, recovery instructions and verification record. |

Other existing source files and project assets are preserved.

## 3. Tests actually executed

**Environment:** Linux, GCC (strict warnings as errors), Clang 17, AddressSanitizer and UndefinedBehaviorSanitizer. No GUI/GPU test was possible. Actual commands:

```bash
cmake -S . -B build-strict -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON \
  '-DCMAKE_CXX_FLAGS=-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -fsanitize=address,undefined -fno-omit-frame-pointer' \
  '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined'
cmake --build build-strict -j4
ASAN_OPTIONS='detect_leaks=1:halt_on_error=1' UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1' \
  ctest --test-dir build-strict --output-on-failure -j1

cmake -S . -B build-clang -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  '-DCMAKE_CXX_FLAGS=-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror'
cmake --build build-clang -j4
ctest --test-dir build-clang --output-on-failure -j1
```

Results from final runs: **7/7 tests passed with GCC+ASan+UBSan**; **7/7 passed with Clang 17 and `-Werror`**. `git diff --check` clean. The tests were: `CommandTests`, `SelectionTests`, `RuntimeTests`, `RegressionTests`, `LightingGitTests`, `PrimitiveCommandTests`, `AuditTests`.

## 4. Performance (same machine, Release mode, no GUI)

Benchmarked repeated `CommandSystem::execute("add cube")` on baseline source and modified core under the same Linux toolchain. Seconds (wall time for loops):

| Objects | Baseline M9 | M10 revised | Approx speedup |
|---|---:|---:|---:|
| 250 | 0.173622 | 0.002243 | 77× |
| 500 | 1.470470 | 0.004105 | 358× |
| 1,000 | 11.795100 | 0.008401 | 1,404× |

Single local runs, not statistically repeated; results are illustrative of a removed algorithmic bottleneck, not a guarantee of the same speed or FPS on Windows.

## 5. Not verified

- **Complete editor build**: attempted CMake configure with `GAMEENGINE_BUILD_EDITOR=ON`; the GLFW Git FetchContent step failed due to `Could not resolve host: github.com`. Therefore the OpenGL+ImGui executable could not be built here.
- **GPU / UI**: no rendered ImGui dialogs, Hierarchy clipping, startup error modal, runtime selection, click interaction or Inspector float edits were executed on a supported GPU. They are implemented and source-reviewed but require Windows visual/interaction testing.
- **Windows process backend**: `CreateProcessW`, handle whitelist and MSVC builds need a Windows-run regression test. POSIX code ran on Linux.
- **macOS**: no Apple/Clang platform build was run; POSIX fallback follows existing architecture.
- **ImGui backend initialization failure**: failure injection and leak detection cannot be run without dependencies and a graphics context.
- **Git remote/team collaboration**: only local Git subprocess operations tested; remote authentication/merge conflict resolution remains Git's own responsibility.

## 6. Remaining risks / follow-up

1. `Scene::objects()`, `Scene::find()` and `Scene::findId()` retain their legacy mutable-reference APIs for compatibility. Index caches are invalidated on mutable access. Code should **not** store a mutable reference, rebuild indices and then change `name`/`id` behind `Scene`'s back; use `Scene::rename` and keep IDs immutable. Longer-term encapsulation would eliminate this external mutation risk, but that API refactor was deliberately excluded from this audit.
2. GUI-specific recovery and dialogs have policy tests but no ImGui automation. Manually test same-file Explorer clicks; Save/Discard/Cancel; 8 MiB boundary; Scene Load Failed popup; and blank Play clicks on Windows.
3. Git subprocesses are serialized within this process, not against other Git clients such as VS Code or command-line sessions. Git's own lock/index conflict handling must still be surfaced to the user.
4. A Git branch may lack `main.scene`; such target revisions are rejected by preflight rather than automatically creating a new scene. Repair the branch or create/commit a valid file before switching through the editor.
5. The project uses an atomic temporary-file replacement strategy, but power-loss durability depends on OS/filesystem flush guarantees. Prefer Git snapshots and backups for critical data.
6. The 8 MiB text editor restriction concerns editable text previews; scene deserialization has a separate 16 MiB cap. This is intentional.

## 7. Windows build and acceptance checklist

Back up `scenes/` and any existing `.git/` directory before switching to this version; **do not overwrite them when applying a patch**.

```powershell
cd "$env:USERPROFILE\Downloads\GameEngine_Milestone10_Audit"
python -m pip install jinja2
cmake -S . -B build -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build --build-config Release --output-on-failure
.\build\Release\GameEngine.exe
```

Acceptance scenarios on Windows:

1. Put merge-conflict markers in a backup copy of `scenes/main.scene`, open the editor, confirm the modal appears and **Save Scene does not overwrite the file**. Use `save recovery` before fixing the original; then `load`.
2. Edit a `.txt` in the integrated editor and click its Explorer entry again: check **Save, Discard, Cancel** and make sure Cancel preserves the buffer.
3. Select `Cube`; add/duplicate/paste >1,000 objects, test Rename/Delete/Undo/Redo, observe responsiveness.
4. Select an object named `none` via `select "none"`; `select none` should deselect.
5. Try `scale 1e-30 1 1` (must fail); verify that valid transform and light values survive Save/Load.
6. Run Git Snapshot, `vc branches`, switch between branches with valid scene files, and confirm an invalid target scene is rejected without losing editor state.
7. Test large Hierarchy navigation, viewport selection and ImGui backend exit/initialization paths where possible.
