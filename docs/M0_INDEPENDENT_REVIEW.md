# Independent M0 code review — 2026-11-14

## Scope and evidence

Source audited: `GameEngine_CPP_OpenGL_M0_FoundationSafety_Full.zip`, unpacked into an isolated workspace. The archive **does not include `.git`**; no claim is made about the user's local Git status. No existing `scenes/` or `commands/` file was modified. Scope is limited to M0 scene storage, backups, recovery and their tests. **No M1 work**.

Reviewed implementation: `src/SafeFileIO.cpp`, `src/SceneSerializer.cpp`, `src/CommandSystem.cpp`, `src/EditorApp.cpp`, their headers, `tests/SceneSafetyTests.cpp`, `tests/FixedStepTests.cpp`, and `CMakeLists.txt`. The original core-only Release build passed **9/9** before the review edits.

### Findings (root cause, reproduction, severity, smallest safe response)

| ID | Finding and cause | Severity | Reproduction | Status / smallest safe correction |
|---|---|---|---|---|
| M0-R01 | **External edit lost between last comparison and rename.** `saveScene()` checks bytes (`latest != original`) before invoking the staged write. A non-cooperating application can edit the file during the staging flush; the next rename replaces it. The directory `.save-lock` is only advisory to writers using this code. | **CRITICAL / P0** | Build and run `tests/manual/M0LinuxExternalWriterRaceProbe.cpp` on Linux. The local `fsync()` interposer modifies `main.scene` during the final staged-file flush. **Observed:** `SaveIfUnchanged()` returned true; `ExternalEdit` was lost; `LocalSave` replaced it. | **UNRESOLVED.** A second read would merely narrow the gap. The smallest fully honest behavior is to prevent unattended in-place replacement when external editors can write concurrently: require a shared edit lock/protocol or an explicit side-by-side conflict file and user confirmation. Strong conditional replacement against an *uncooperative* writer needs platform- and filesystem-specific guarantees. Do not claim an atomic compare-and-swap from `std::filesystem::rename`. |
| M0-R02 | **Post-rename directory flush failure reported as ordinary failure.** POSIX `rename()` succeeded, then `fsync(dir)` returned failure; old bytes were already replaced despite `false` return. | **HIGH** | `M0LinuxFaultInjectionTests` intercepts directory `fsync` with `EIO`. It asserts that the on-disk scene is the new one even though Save reports failure. | **CORRECTED:** Introduced `AtomicWriteOutcome::{NotPublished,Published,PublishedDurabilityUncertain}` via `writeTextAtomicallyWithOutcome()`; preserved existing bool API. SceneSerializer now reports that replacement occurred but durability is unconfirmed; CommandSystem enters recovery protection until successful reload. Automated Linux fault test passes. |
| M0-R03 | **Backup folder redirect through a symlink.** `LoadBackup()` validated only a lexical path under `.backups`, so a symlinked backup folder pointed outside the project. | **MEDIUM / HIGH for untrusted projects** | Original M0 source: `symlink_repro.cpp` was compiled against unchanged original library; output `ACCEPTED REDIRECTED BACKUP`, exit 1. | **CORRECTED:** `LoadBackup()` now rejects a symlinked/non-directory `.backups` folder before reading. Portable test `M0IndependentReviewTests` passes on Linux; Windows can skip if creation of test symlinks is unavailable. Directory replacement during the check is still a potential TOCTOU race (see R05). |
| M0-R04 | **Backups are not externally tamper-evident.** Backups are app-level create-once files, but contain no independent checksum/manifest. A different application can replace one with *valid but different* scene text; parser success is not authenticity or historical integrity. | **MEDIUM / HIGH for recovery reliability** | `tests/manual/M0BackupIntegrityProbe.cpp`: overwrite a temporary backup with syntactically valid empty `GameEngineScene 3`. **Observed:** `LoadBackup()` accepted it and returned zero objects. | **UNRESOLVED.** Introduce a versioned checksum manifest (ideally SHA-256), saved with each backup; verify digest before recovery. Define explicit handling for legacy backups without digests (show `unverified` and require confirmation), and transactional manifest publication. This is not a substitute for trusted/offline backups. |
| M0-R05 | **TOCTOU in bounded scene reads and directory checks.** `readTextIfPresent()` calls `symlink_status`, `file_size`, then separately opens `ifstream`, so path and identity can change in between. `LoadBackup()` likewise checks folder then separately opens a pathname. Concurrent in-place writes can yield mixed snapshot bytes. | **MEDIUM / potentially HIGH** | Code review, not deterministically reproduced. Reproduction plan: use a barrier/fault-injection probe to swap a regular file to a symlink or rewrite bytes between metadata check and file open/read. | **UNRESOLVED.** Read from one no-follow OS handle (`open(O_NOFOLLOW|O_CLOEXEC)` + `fstat` on POSIX; `CreateFileW`/reparse-point checks on Windows), enforce bound while reading and verify identity/size after read; use directory-relative handles for recovery. Must be tested on each platform. |
| M0-R06 | **POSIX failure to open destination directory was silently ignored after publish.** `replaceFile()` previously skipped dir sync when `open(parent,O_DIRECTORY)` failed and returned true. | **MEDIUM** | Static code inspection of original `SafeFileIO.cpp` lines 71–83. Fault test covers failing `fsync`, not a failed directory `open` (not separately injected). | **CORRECTED IN CODE:** reports `PublishedDurabilityUncertain` when directory open fails after publish. OS fault test for this *specific branch* remains to be added. |
| M0-R07 | **Windows replacement metadata/ACL risk.** Code uses `MoveFileExW(...,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)` for existing files. This may not preserve metadata/ACLs as `ReplaceFileW` is designed to do; sharing violations, long paths, reparse points and durability vary across filesystems. | **MEDIUM, platform-specific** | **Not executed** on Windows. Proposed manual reproduction: set distinctive ACL/attributes on `main.scene`, Save twice, compare DACL, creation time, attributes and result under another process holding a read handle. Try NTFS and supported network paths. | **UNVERIFIED.** Evaluate `ReplaceFileW` for existing destinations plus deliberate backup behavior; retain no-replace publication for new backups. Validate Win32 errors and security semantics before changing the implementation. Microsoft's `MoveFileExW` and `ReplaceFileW` documentation must not be interpreted as proof of power-loss atomicity. |
| M0-R08 | **Recovery modal is startup-triggered rather than driven by later transitions.** `showSceneLoadError_` is set in `EditorApp::initialize()`; subsequent command-time load/save failures update `CommandSystem::sceneLoadFailure_` but do not necessarily reopen the modal. The status bar/log remains visible and Save remains blocked. | **LOW / MEDIUM UX** | Static inspection. Manual Windows GUI steps: load valid scene, corrupt it externally, attempt Ctrl+S, verify status/log and whether a new modal appears; retry after Acknowledge. | **UNVERIFIED in GUI.** Smallest fix if confirmed: show the modal once for each newly entered recovery state (not on every frame), preserve explicit user acknowledgement, and retain the terminal recovery instructions and blocked Save. |
| M0-R09 | **Stale save-lock directory blocks subsequent saves.** Crash or process termination can leave `<scene>.save-lock`. Deliberate safety tradeoff: lock ownership cannot be safely inferred from age alone. | **LOW / MEDIUM availability** | Existing `SceneSafetyTests` creates a lock directory and verifies Save fails without touching original. | **ACCEPTED DESIGN LIMITATION.** Keep documented manual recovery, and in future add a safely verified lock-owner diagnostic rather than auto-removing unknown locks. |

### Verified existing safeguards (preserved)

- Scene parser performs detached candidate loading; malformed/conflicting/unsupported scenes do not replace the existing in-memory Scene (`SceneSerializer::LoadText`, tests).
- Saving a corrupted existing scene or replacing populated data with an empty scene is rejected; UTF-8/numeric validation remains unchanged.
- `SaveIfUnchanged` blocks **known, stable** external edits detected before the last check; no claim is made about adversarial concurrent edits after this check.
- Immutable-name numbered backup slots are not overwritten **by the engine**; backup bytes are read back and compared after publication.
- Recovery is into memory; default Save to `main.scene` remains blocked after a failed load; existing v2/v3 scene parsing remains compatible.
- Original v2 bytes are retained in the backup when a legacy scene is subsequently saved to v3 (new test).
- Existing fixed-timestep and runtime tests are still run unchanged.

### Changes made by this review

No unrelated systems or scene formats were touched. Files changed/added:

- `include/SafeFileIO.h`: new explicit atomic-write outcome alongside existing bool APIs.
- `src/SafeFileIO.cpp`: distinguish pre-publish failures from post-publish sync failures, including failure opening the destination directory.
- `src/SceneSerializer.cpp`: propagate published-but-uncertain error with explicit reload instruction, reject redirected backup folder.
- `CMakeLists.txt`: register two scoped tests; Linux-only interposer test is not built on Windows/macOS.
- `tests/M0IndependentReviewTests.cpp` (new): backups, v2-to-v3 backup fidelity, corrupted backup, redirected folder.
- `tests/M0LinuxFaultInjectionTests.cpp` (new): post-rename `fsync` failure, saved scene persistence and command-layer recovery state.
- `tests/manual/M0LinuxExternalWriterRaceProbe.cpp` (new): explicit reproduction of **unresolved data-loss race**, NOT a passing safety CI test.
- `tests/manual/M0BackupIntegrityProbe.cpp` (new): explicit reproduction of **unresolved valid-backup tampering**, NOT a passing safety CI test.
- `docs/M0_INDEPENDENT_REVIEW.md` (new): this report.

### Executed tests — exact scope

- **Original M0 core-only Linux GCC Release baseline:** 9/9 CTest passed.
- **Reviewed M0 core-only Linux GCC Release:** 11/11 CTest passed.
- **Reviewed M0 Linux GCC Debug, `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`, ASan+UBSan:** 11/11 CTest passed; no reports in this run.
- **Reviewed M0 Linux Clang Release, same warning flags and `-Werror`:** 11/11 CTest passed.
- **Manual Linux race probe:** injected 1 external edit; save returned success; external edit lost — **confirmed unresolved**.
- **Manual Linux backup-integrity probe:** modified valid backup accepted as recovery, yielding 0 objects — **confirmed unresolved**.
- **Symlink redirection repro on original binary:** redirect was accepted before fix; updated regression rejects it.
- **Windows/macOS CI runs:** not executed. **GUI, actual GPU, Windows ACL/file-sharing behavior, power-loss crash recovery:** not executed.

All tests run only in fresh temporary directories. The SHA-256 checksum of supplied `scenes/main.scene` is unchanged: `e68d247caa2e78b377fb33bcdec0068ddf8a7ad073972be05eae753d93173e1f`.

### Acceptance recommendation

**DO NOT SIGN OFF M0 FOR PRODUCTION OR AUTHORIZE M1 YET.** Even though the core tests pass, M0-R01 is a demonstrated external-editor data-loss race, and M0-R04 weakens backup trust. The smallest safe next step is to agree on the supported concurrency model (single-writer/cooperative locking vs collaborative external editors), then implement and test a defensible save-conflict protocol. Next verify Windows and macOS core CI and the GUI recovery path on a real supported machine. Do not mistake 11/11 green tests for proof of those missing checks.

No M1 work was started.
