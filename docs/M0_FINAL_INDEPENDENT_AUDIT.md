# M0 — Independent Final Architecture Audit

**Date:** 2026-11-17
**Decision:** **HOLD** for production / all-platform M0 acceptance.
**Scope:** M0 save, scene loading, backup/recovery, locking, conflict resolution, GUI source integration. No M1 work.

## 1. Authoritative source and review method

- Reviewed and copied `GameEngine_M0_FinalSave_Full.zip` into an isolated directory. Its 81 files are the supplied M0 baseline. The supplied `GameEngine_M0_FinalSave_Patch.zip` (23 files) and `GameEngine_M0_FinalSave_Changes.diff` were inspected for provenance/context; the patch content matches the overlapping files in the supplied final archive. No patch was blindly re-applied.
- The supplied archive **does not contain `.git`**. Original repository commits/working-tree status cannot be verified; any Git repository created merely to generate a diff is **synthetic**, not the user's history.
- Original `scenes/main.scene` has SHA-256 `e68d247caa2e78b377fb33bcdec0068ddf8a7ad073972be05eae753d93173e1f`. Every original file in `scenes/` and `commands/` is byte-identical to the source archive after the audit.
- Reviewed `SafeFileIO.cpp`, `SceneWriteLock.cpp`, `SceneSerializer.cpp`, `CommandSystem.cpp`, `EditorApp.cpp`, their public headers, `CMakeLists.txt`, current tests, CI workflow, previous independent review, and the final-save architecture document.
- Reconstructed the save sequence in the separate `M0_CONCURRENCY_CONTRACT.md`. Tested the original baseline **before** correcting identified defects.

## 2. Implementation inventory — actual source

| Capability | Implementation | Evidence/status |
|---|---|---|
| C++17 `GameEngineCore` independent of OpenGL/ImGui | STATIC CMake target, isolated test builds | **IMPLEMENTED; VERIFIED on Linux** |
| v2/v3 scene loading / validation | `SceneSerializer::LoadText`, temp `Scene` then move | **IMPLEMENTED; VERIFIED on Linux** |
| Stage + flush + publication | `SafeFileIO::writeInternal`, `replaceConditionally` | **IMPLEMENTED; partially verified on Linux** |
| Displaced external version / editor conflict draft | `.external-conflict.N` and `.working-conflict.N` | **IMPLEMENTED; new rollback-race test verified on Linux** |
| File revision (identity/size/mtime/SHA-256) | `readFileRevision` | **IMPLEMENTED; VERIFIED for tested schedules on Linux** |
| Per-scene cooperative OS lock | `SceneWriteLock` (`flock` / `LockFileEx`) | **IMPLEMENTED; Linux integration tested, Windows NOT VERIFIED** |
| Numbered backups + sidecar GUID + SHA-256 manifest | `SceneSerializer` | **IMPLEMENTED; Linux integrity tests, not authenticity** |
| Recovery without replacing main.scene | `LoadBackup` into detached `Scene` | **IMPLEMENTED; verified in Linux core tests** |
| Scene-conflict blocking in commands | `reportSceneLoadFailure`, `sceneLoadBlocked()` | **IMPLEMENTED; nonvisual logic tested** |
| GUI Save As + Reload external modal | `EditorApp::run()` | **PARTIALLY VERIFIED: source review only; GUI runtime NOT VERIFIED** |
| Atomic CAS against arbitrary noncooperating writers | Not available through portable rename/exchange APIs | **UNRESOLVED platform limitation; not claimed** |
| Windows/macOS file durability, ACL/xattr semantics | platform code present | **NOT VERIFIED by actual execution** |
| Real repository Git status/history | missing `.git` in archive | **NOT VERIFIED** |

## 3. Findings, reproductions, and smallest corrections

### F01 — Automatic rollback overwrites a newer external edit — CRITICAL — **FIXED within documented contract**

**Where:** `src/SafeFileIO.cpp`, `replaceConditionally`.
**Root cause:** After the staged exchange detects that the displaced file differs from the recorded baseline, the old code reads the current destination and, if it still equals the staged bytes, performs **another** exchange. There is no atomic binding of that comparison to the rollback operation.
**Reproduction:** `M0RollbackRaceTests` sets the first external edit in `beforePublish`, and a second write in `beforeConflictResolution` after the old pre-rollback check but before the second exchange. Before the fix, the new test **failed**: outcome was `ConflictRestored`, and the second edit was replaced.
**Potential loss:** A newer user edit may disappear from the scene pathname during recovery.
**Correction:** Remove **all automatic rollback** for a detected displaced-version conflict. Preserve the displaced version under a collision-resistant numbered conflict filename and the in-memory editor draft under a separate numbered filename, synchronize the parent directory, return `ConflictPublished` (or `PublishedDurabilityUncertain` if synchronization fails), and keep the CommandSystem save-protection state. `ConflictRestored` is retained as an enum member for API compatibility, but is no longer produced by this branch.
**After fix:** The test verifies the second external write remains at the destination; the first external write and editor working copy remain separately recoverable. **Passed** on Linux in the 17-test suite.
**Limits:** An uncooperative program may edit after the last observation. The ordinary destination may temporarily contain the engine version after a conflict; the displaced external version is retained separately, not auto-restored. This is **not** universal compare-and-swap.

### F02 — Recovery Save As silently replaces an existing named scene — HIGH — **FIXED**

**Where:** `src/CommandSystem.cpp`, `registry_["save"]`.
**Root cause:** The GUI checked that the chosen name was free before calling `save <name>`, but the underlying command used unconditional `SaveDetailed(..., nullptr, nullptr)` on named files; a preexisting or newly created recovery destination could still be overwritten.
**Reproduction:** `M0RecoverySaveAsTests` constructs a blocked/in-memory recovery state and a valid `recovery.scene`; before the fix, `save recovery` succeeded and replaced the valid file.
**Correction:** When recovery is blocked, named Save As passes an *expected-missing* baseline, causing atomic create-if-absent behavior in `writeTextConditionally`; an existing or newly racing filename is refused. Other user-invoked named saves retain their established behavior.
**After fix:** Existing disk bytes remain unchanged; choosing a fresh name succeeds, and the in-memory recovery remains available. **Passed** on Linux.

### F03 — Reacquiring the same SceneWriteLock leaks/retains the first lock — MEDIUM — **FIXED**

**Where:** `src/SceneWriteLock.cpp`, `acquire`.
**Root cause:** A second acquisition overwrote `fd_`/`handle_` without releasing the first ownership.
**Reproduction:** `M0LockReuseTests` acquires scene A and requests B on the same RAII object. Before the fix, the second operation erroneously succeeded.
**Correction:** Fail immediately if the lock instance already owns a handle, preserving the first ownership; no new lock mechanism added.
**Verification:** New regression test **passed** on Linux. The Windows guard was source-reviewed, not run.

### F04 — Hard-link aliases bypass a path-based lock namespace — MEDIUM–HIGH — **MITIGATED**

**Where:** `src/SceneSerializer.cpp`, `saveScene`.
**Root cause:** `alias.scene` and `main.scene` can share an inode but have distinct `<path>.save-lock` files. Atomic exchange of one name breaks the alias relationship unexpectedly.
**Reproduction:** `M0HardLinkAliasTests` creates a hard link to `main.scene` then saves through the other name; before the fix the save succeeded, splitting the aliases.
**Correction:** After acquiring the per-file lock and reading the destination, refuse a save when `std::filesystem::hard_link_count` is not exactly one (or cannot be determined). When the alias is removed, ordinary saving resumes.
**Verification:** New regression test **passed** on Linux. **Residual race:** a noncooperating actor can add a link after the count is checked; this check is not a universal lock protocol.

### F05 — Post-final-observation external writer / ABA — HIGH — **ACCEPTED LIMITATION, NOT SOLVED**

**Where:** `SafeFileIO::replaceConditionally` and `SceneSerializer::saveScene`.
**Root cause:** Atomic path exchange is not an atomic conditional update tied to an earlier SHA/identity check. An arbitrary external process can modify the destination before, during or after these steps, and can potentially restore identical bytes/mtime (ABA). A writer with an open handle to the displaced inode may continue changing that inode after exchange.
**Evidence:** Source-level reasoning, plus the deterministic F01 test. No universal-CAS proof or exhaustive adversarial process-interleaving test exists.
**Policy:** Fail closed for known mismatches, preserve both recoverable copies where possible, never automatically roll back over the destination, and protect future Save until explicit resolution. Users must manually reconcile version-control conflicts.
**Status:** **UNRESOLVED as an absolute guarantee**; unavoidable for noncooperating writers without an enforced common protocol or OS-specific stronger contract.

### F06 — Backup and manifest path/identity races — MEDIUM–HIGH — **NOT FULLY CLOSED**

**Where:** `SceneSerializer::saveScene`, `LoadBackup`, `verifyManifest`, and `SafeFileIO::readTextIfPresent`.
**Root cause:** Symlink checks and later path-based opens are separate operations; an adversary with permission to rename directories/files can race a check. The conflict hard-link is a live inode reference, not an immutable manifest-backed archive.
**Evidence:** Existing tests reject fixed symlinked `.backups` directories, malformed/truncated/mismatched backup manifests and scene GUIDs. No deterministic parent-directory-swap test was implemented here, and no claim is made that this is eliminated.
**Mitigation:** Existing fail-closed checks and non-overwriting backup creation preserved; restrict file system permissions and treat local backups as integrity-checked against accidental corruption, **not authenticated against hostile local mutation**. A more extensive fd-relative directory implementation requires separate scope/platform verification.
**Status:** **UNRESOLVED adversarial path-mutation risk**.

### F07 — Windows durability, `ReplaceFileW` and metadata semantics — HIGH (verification risk) — **NOT VERIFIED**

**Where:** `SafeFileIO.cpp` Windows branch.
**Findings:** Existing-file replacement uses `ReplaceFileW` and a displaced backup. A failed call is conservatively classified as `PublishedDurabilityUncertain`. New-file creation uses `MoveFileExW`. The Windows directory-sync helper currently returns `Published` without an equivalent POSIX directory `fsync`; **full crash durability must not be inferred from that outcome**. File sharing, ACL/metadata preservation and partial failure need Windows execution and inspection.
**Status:** Source-reviewed only. No Windows runtime or Windows ACL test occurred.

### F08 — GUI recovery state and Save As user experience — MEDIUM (verification risk) — **NOT VERIFIED graphically**

**Where:** `EditorApp::run` recovery dialog, `CommandSystem::reportSceneLoadFailure`.
**Evidence:** Code shows the modal retains the working scene, blocks normal main.scene Save, and requires a copy before enabling Reload. F02 now closes the CLI-level race regardless of the GUI's earlier `exists` check. No GLFW/ImGui GUI runtime was executed, so the dialog event sequence, focus handling and actual rendering remain **NOT VERIFIED**.

## 4. Test coverage and actual execution

**Environment:** Linux x86_64, GCC 14.2.0, Clang 17.0.0, CMake, Ninja. No supported GPU editor runtime executed. Tests were run from the isolated supplied M0 archive.

**Baseline before changes:**

```bash
cmake -S . -B <baseline-build> -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON
cmake --build <baseline-build> -j 4
ctest --test-dir <baseline-build> --output-on-failure
# 13/13 passed
```

**Red/green evidence:** `M0RollbackRaceTests` was first run against rollback-enabled behavior with a deterministic injected second writer and failed, specifically at its `result != ConflictRestored` assertion. `M0RecoverySaveAsTests`, `M0LockReuseTests` and `M0HardLinkAliasTests` were also run before their fixes and all three failed as intended. All four passed after corrections.

**Final core-only tests:**

```bash
# GCC 14.2 Debug + strict warnings + ASan/UBSan
cmake -G Ninja -S . -B build-gcc-san -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS='-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -fsanitize=address,undefined -fno-omit-frame-pointer' \
  -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build build-gcc-san -j 4
ctest --test-dir build-gcc-san --output-on-failure
# 17/17 PASS; no ASan/UBSan findings emitted

# Clang 17 Release + strict warnings
CC=clang CXX=clang++ cmake -G Ninja -S . -B build-clang -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS='-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror'
cmake --build build-clang -j 4
ctest --test-dir build-clang --output-on-failure
# 17/17 PASS
```

**CTest targets actually passed (17):** `CommandTests`, `SelectionTests`, `RuntimeTests`, `RegressionTests`, `LightingGitTests`, `PrimitiveCommandTests`, `AuditTests`, `FixedStepTests`, `SceneSafetyTests`, `M0IndependentReviewTests`, `M0LinuxFaultInjectionTests`, `M0FinalSaveTests`, `M0LinuxCrashTests`, `M0RollbackRaceTests`, `M0RecoverySaveAsTests`, `M0LockReuseTests`, `M0HardLinkAliasTests`. These are **test executables**, not a claim that every subscenario ran as an independently named CTest target.

**No Windows or macOS tests were run.** CI workflow contains a Windows/Linux/macOS matrix but no evidence that GitHub Actions has executed it for the supplied archive.

## 5. Modified files (source and tests)

| File | Reason |
|---|---|
| `src/SafeFileIO.cpp` | Remove unsafe automatic conflict rollback, preserve conflict copies and sync directory before reporting preservation |
| `include/SafeFileIO.h` | Add deterministic before-conflict test hook, clarify legacy `ConflictRestored` enum member |
| `src/SceneSerializer.cpp` | Refuse replacing existing scenes whose inode has hard-link aliases |
| `src/SceneWriteLock.cpp` | Prevent double-acquisition and RAII handle ownership loss |
| `src/CommandSystem.cpp` | Recovery Save As uses expected-missing / create-only publication |
| `tests/M0FinalSaveTests.cpp` | Update rollback-expectation assertions to explicit conflict preservation semantics |
| `tests/M0RollbackRaceTests.cpp` | New deterministic test that reproduced the critical rollback race |
| `tests/M0RecoverySaveAsTests.cpp` | New regression test for safe recovery destination |
| `tests/M0LockReuseTests.cpp` | New regression test for handle ownership |
| `tests/M0HardLinkAliasTests.cpp` | New regression test for path aliases |
| `CMakeLists.txt` | Register new tests without changing existing targets |

**Documentation:** Updated `README.md`, `docs/M0_FINAL_SAVE_ARCHITECTURE.md`, and added this report plus `docs/M0_CONCURRENCY_CONTRACT.md` and `docs/M0_PLATFORM_VERIFICATION.md`.

## 6. Platform execution matrix

See `M0_PLATFORM_VERIFICATION.md`. In brief: **Linux core build and tests VERIFIED**; Linux GPU/GUI **NOT VERIFIED**; Windows and macOS source-reviewed but **no compilation/runtime tests** in this environment; real power-failure durability **NOT VERIFIED**.

## 7. Remaining risks, acceptance decision

1. Arbitrary external writes after the last observation are possible; no cross-platform universal CAS (F05).
2. Backups/sidecars and lock paths are not safe against every malicious parent-directory or hard-link race (F06).
3. Windows/macOS lock, replacement, ACL, file identity and durability semantics require independent real-machine runs (F07).
4. POSIX ACL/xattr/owner handling may differ on filesystems; mode/UID/GID checks do not preserve all extended metadata.
5. GPU/GUI recovery dialog and interaction have not been tested (F08).
6. `SceneSerializer::Save` remains an intentionally direct/unconditional API for established callers; outside protected recovery mode, an explicit `save <existingName>` retains previous overwrite behavior. UI designs that call it for Save As should show a confirmation or adopt expected-missing. This was not changed broadly because existing tests rely on repeated named saves.
7. Backups and conflict copies are local durability/integrity aids, not a cryptographic authenticity system.

**Final acceptance: HOLD for production / all-platform M0.** The independently reproducible **critical automatic-rollback data-loss mechanism is corrected** and its red/green test is retained, but platform-specific runtime guarantees and adversarial filesystem operations remain insufficiently verified to issue unconditional GO. A tightly restricted Linux local-filesystem pilot could be evaluated separately, with explicit manual conflict resolution and monitored recovery tests; that is **not** equivalent to M0 production acceptance.

**M1 not started.**
