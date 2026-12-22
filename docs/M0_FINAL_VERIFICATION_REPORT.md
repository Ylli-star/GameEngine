# M0 Final Save Architecture — Execution and Acceptance Report

## Baseline and scope

- Reviewed source: `GameEngine_M0_IndependentReview_Full.zip`, continuing the existing SceneSerializer, SafeFileIO, CommandSystem and EditorApp. No new ECS, v4 scene schema, Transform Hierarchy or M1 module.
- Extracted source contains no `.git` directory. `git status` is unavailable for the user's live repository; the original ZIP and user data were never modified.
- Test fixture paths are fresh temporary directories; supplied `scenes/main.scene` and `commands/*.txt` were not modified.

## Modified/added files

| File | Why |
|---|---|
| `include/SafeFileIO.h`, `src/SafeFileIO.cpp` | FileRevision with SHA-256 + identity/mtime, existing-scene exchange/ReplaceFileW commit path, explicit outcomes, retained conflict versions, staged permission/durability handling, deterministic test hooks |
| `include/SceneWriteLock.h`, `src/SceneWriteLock.cpp` (new) | RAII per-file OS locks; no persistent stale directory locks |
| `include/ContentHash.h`, `src/ContentHash.cpp` (new) | Dependency-free SHA-256 used by snapshots and backup manifests |
| `include/SceneSerializer.h`, `src/SceneSerializer.cpp` | GUID sidecars; verified immutable backups; strict and explicit legacy recovery; snapshot-aware Save/Load; no v4 change |
| `include/CommandSystem.h`, `src/CommandSystem.cpp` | Baseline snapshot, conflict/uncertainty protection, post-save visibility check, `recover-unverified` |
| `include/EditorApp.h`, `src/EditorApp.cpp` | One-time recovery modal; Save Copy/Reload/Dismiss workflow (requires Windows GUI validation) |
| `tests/SceneSafetyTests.cpp`, `tests/M0LinuxFaultInjectionTests.cpp` | Adapt previous lock-directory assumptions to kernel-lock protocol and prime GUID before fault injection |
| `tests/M0FinalSaveTests.cpp` (new) | SHA known-answer vectors; pre/post publish conflict injection; independent files; snapshots; backup checksum/GUID/legacy; failure modes; permission preservation |
| `tests/M0LinuxCrashTests.cpp` (new) | Two processes competing for same file, independent scene write, child SIGKILL during staging, lock release and continued writes |
| `CMakeLists.txt`, `.gitignore` | Register tests and new core sources; ignore inert lock/conflict files |
| `docs/M0_FINAL_SAVE_ARCHITECTURE.md` (new), this report, `docs/M0_COMPLETION_REPORT.md`, `README.md` | Protocol, migration, limits and acceptance status |

## Test coverage mapping

| Mandatory case | Test | Result |
|---|---|---|
| 1. External edit immediately before commit | `M0FinalSaveTests` beforePublish injection | PASS (ConflictRestored, external version visible, editor draft retained; rollback-directory-sync failure separately injected and reported as PublishedDurabilityUncertain) |
| 2. External edit in commit window | `M0FinalSaveTests` afterPublish injection | PASS (ConflictPublished, not success, conflict copies retained) |
| 3. Two engine processes, same file | `M0LinuxCrashTests` fork + SceneWriteLock | PASS on Linux |
| 4. Two independent scene files | `M0LinuxCrashTests`, `M0FinalSaveTests` | PASS on Linux |
| 5. Rename succeeds, directory fsync fails | `M0LinuxFaultInjectionTests`, `M0FinalSaveTests` | PASS; PublishedDurabilityUncertain |
| 6. Destination directory open failure | `M0FinalSaveTests` deterministic injected fault | PASS; PublishedDurabilityUncertain (simulated, not OS-level reproduction) |
| 7. Symlinked backup directory | `M0IndependentReviewTests` | PASS on Linux |
| 8. Modified but parseable backup | `M0FinalSaveTests` | PASS (rejected) |
| 9. Truncated backup | `M0FinalSaveTests` | PASS (rejected) |
| 10. Incorrect/truncated manifest | `M0FinalSaveTests` | PASS (rejected, even with legacy opt-in) |
| 11. Recovery leaves original untouched | `M0FinalSaveTests`, `SceneSafetyTests` | PASS |
| 12. Failed Save -> backup recovery | `M0FinalSaveTests` | PASS |
| 13. Process terminates during staged save | `M0LinuxCrashTests` SIGKILL before publish | PASS on Linux; not power-loss test |
| 14. v2/v3 scene compatibility | `SceneSafetyTests`, `M0FinalSaveTests` | PASS |
| 15. Git conflict markers | `SceneSafetyTests`, `M0FinalSaveTests` | PASS (load/save protection) |
| Additional: Fixed timestep | `FixedStepTests`, `RuntimeTests` | PASS |
| Additional: SHA-256 known vectors, POSIX permissions, old recovery | `M0FinalSaveTests` | PASS |

## Build/test runs

The following core-only build/test commands were actually run in the Linux container against this updated source:

```sh
cmake -S . -B build -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build --parallel 6
ctest --test-dir build --output-on-failure
```
**Linux GCC 14.2 (default configuration): 13/13 passed.**

```sh
cmake -S . -B build-strict -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON \
 -DCMAKE_BUILD_TYPE=Debug \
 -DCMAKE_CXX_FLAGS='-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -fsanitize=address,undefined -fno-omit-frame-pointer' \
 -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build build-strict --parallel 6
ASAN_OPTIONS=detect_leaks=1 ctest --test-dir build-strict --output-on-failure
```
**Linux GCC 14.2, strict warnings, ASan+UBSan: 13/13 passed**, no sanitizer reports in the executed tests.

```sh
cmake -S . -B build-clang -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON \
 -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ \
 -DCMAKE_CXX_FLAGS='-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror'
cmake --build build-clang --parallel 6
ctest --test-dir build-clang --output-on-failure
```
**Linux Clang 17, Release, `-Werror`: 13/13 passed.**

The project was NOT compiled or executed with a macOS filesystem, Windows MSVC, real GPU or GUI here. The existing GitHub Actions workflow is present, but no CI jobs were run on GitHub in this session. Deterministic injection tests do not establish universal correctness against all external-writer schedules, nor power-loss durability.

## Acceptance

**HOLD.** No M1 work was performed. Linux behavior is better defended but Windows/macOS/GPU/GUI remain unexecuted here, and universally race-free writes against uncooperative external processes are not a property a portable filesystem writer can assert. See full architecture document for residual risks.
