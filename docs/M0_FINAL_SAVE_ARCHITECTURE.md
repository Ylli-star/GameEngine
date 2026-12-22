# M0 — Final Save Architecture, Collaboration & Data Integrity

**Scope:** approved M0 only. Source baseline: `GameEngine_M0_IndependentReview_Full.zip` (no `.git/` supplied). Scene format **remains GameEngineScene 2/3**; v4, ECS, transform hierarchy and M1 are untouched.

## 1. Supported collaboration model

| Case | Behavior |
|---|---|
| A. Two GameEngine processes, one shared local scene | Both use the SAME per-file kernel lock; only one writer enters the transaction. The lock releases on process exit/crash; the persistent inert lock filename must NEVER be unlinked while active. |
| B. Separate project copies | No project-global locking or shared database; both teams work normally. Git/Perforce synchronization is outside this file writer. |
| C. Two scene files in the same project | Independent per-file OS locks and backups; no global project lock. |
| D. Two developers edit the same scene through Git/Perforce | After checkout/pull/merge the disk revision may differ from the loaded baseline. Normal Save refuses it; Git conflict markers fail v2/v3 parsing. Merge remains explicit and manual. |
| E. Notepad, Git or another uncooperative writer | OS advisory locks CANNOT exclude this actor. Optimistic checks, preservation of displaced versions, no automatic rollback on detected conflicts, and protected Save are combined; no claim of universal lock-free compare-and-swap guarantees. |

### Why the lock file is intentionally retained

The old lock was a DIRECTORY created and removed during saves. A crashed process could leave it forever, and deleting a live directory could split lock ownership. M0 uses `flock(LOCK_EX|LOCK_NB)` on POSIX or `LockFileEx` on Windows on an inert regular file named `<scene>.save-lock`. The process kernel releases its exclusive lock on termination. **Never remove/replace this file while an engine instance is active.**

**Migration from legacy lock directory:** If `<scene>.save-lock` is a directory left by the *old engine*, the new engine refuses Save. Close EVERY old engine process first, verify there is no active writer, and manually rename that directory to a backup name; only then can the new engine create its regular lock file. Auto-deleting it is not safe.

## 2. Scene save protocol (existing SceneSerializer + SafeFileIO)

1. Serialize into a detached string using the existing v3 writer, validate every object and re-parse the proposed bytes.
2. Acquire the **per-scene OS writer lock**.
3. Open the original scene on one file handle, record stable bytes, SHA-256, file identity (where available), size and modification time before/after reading. Compare with the baseline taken at load; refuse mismatches.
4. Parse the old disk contents. Never replace damaged/unsupported scenes, or populated scenes with an accidentally empty scene.
5. When replacing an existing scene, maintain a stable `.scene-guid` sidecar. Publish the original complete bytes in a fresh exclusive `.backups/<file>.bak.N` slot, then its separate immutable `.manifest` (`GameEngineBackup 1`, scene GUID, byte count, SHA-256). Do not overwrite earlier numbered backups.
6. Re-read the current scene snapshot and compare against the pre-backup snapshot. Abort on drift.
7. Write the new bytes in a unique staging directory on the same filesystem. Flush the staged file (`fsync` or `FlushFileBuffers`). POSIX staging directories are private; retain original POSIX mode/owner/group when possible, otherwise fail rather than silently widen access.
8. **If the destination did not exist:** publish only-if-absent. **If it exists:** atomically exchange staged and destination paths on supported POSIX platforms; Windows uses `ReplaceFileW` with its displaced-file backup. No unsafe unconditional rename fallback for an existing scene.
9. Re-read the displaced old file. If its identity, bytes or metadata differ from the expected original, **NEVER perform an automatic rollback**. A second non-cooperating edit might occur between destination inspection and rollback, and an exchange could overwrite it. Preserve the displaced version under `.external-conflict.N` and preserve the editor draft independently under `.working-conflict.N`; report **ConflictPublished**. Sync the parent directory after recording conflict copies. If a necessary displaced copy cannot be made, retain the staging directory rather than deleting the only remaining copy. A directory-sync failure returns `PublishedDurabilityUncertain` and preserves the conflict diagnostic message.
10. Check the currently published new destination against the expected new bytes to detect external edits during the commit window. Sync the parent directory where supported.
11. Return an explicit outcome: `NotPublished`, `Published`, `PublishedDurabilityUncertain` or `ConflictPublished`; `ConflictRestored` remains in the enum for API compatibility but is **not** produced by this new conflict policy. Never imply that a post-rename failure rolled back. The command layer additionally re-reads the committed file before marking the in-memory scene clean.

### Exact limits of non-cooperating writers

This is a **best-effort conflict-preserving protocol**, **not a portable atomic compare-and-swap filesystem transaction**. Linux/macOS atomic exchange and Windows replacement do not make external applications respect the GameEngine lock. A writer can always edit the destination after our **last** verification (or keep writing through an old open handle); metadata can change during a read in ways not universally detectable. The test hooks reproduce and catch specific adversarial interleavings, but do **not** prove correctness for every schedule or every filesystem. Team copies + VCS are the recommended collaboration model. Projects demanding a guaranteed cross-application single writer must use an agreed protocol or source-control checkout/lock by **all** writers.

## 3. Platform-specific notes and compatibility

- **Linux:** `flock` per scene, `open(O_NOFOLLOW|O_CLOEXEC)`, `renameat2(RENAME_EXCHANGE)` via syscall, `fsync` staged file and destination directory. If exchange is unavailable on the filesystem/kernel, save FAILS CLOSED. Symlinked regular files are refused. Some network filesystems may not honor expected atomicity/durability.
- **macOS:** `flock`, `renamex_np(RENAME_SWAP)` and POSIX flush path are coded; **not compiled or run on a macOS machine** here. APFS/HFS behavior, directory sync and extended attributes remain to be verified. Unsupported swap fails closed.
- **Windows:** `LockFileEx`, `CreateFileW` with explicit sharing/reparse handling, staged `FlushFileBuffers`; existing files use `ReplaceFileW` with a displacement backup and **zero ignore-merge flags** to avoid intentionally dropping ACL metadata. A failed `ReplaceFileW` is classified as *uncertain*, not definitely `NotPublished`, because the Microsoft API documents partial movement cases. Fresh file publication uses `MoveFileExW` without `MOVEFILE_REPLACE_EXISTING`. Windows directory durability is not guaranteed by the same POSIX fsync protocol. **Not compiled or run on Windows here.**
- Metadata: POSIX basic owner/group/mode are handled. ACLs, extended attributes and some filesystem-specific streams require further platform verification; there is no claim of complete preservation on POSIX.

Windows API reference: https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-replacefilew
Linux atomic exchange: https://man7.org/linux/man-pages/man2/renameat2.2.html

## 4. Backup integrity, recovery and retention

- New backups have stable scene GUID + SHA-256 and size in `.manifest`; recovery validates data, schema v2/v3, GUID and manifest BEFORE modifying the in-memory scene. The disk original is never modified by recovery.
- Backups and manifests are created in exclusive slots; their parent must be a real non-symlink directory. POSIX backup folder permission is restricted to `0700`. The current design does not claim race-proof resistance to an adversary who can rename directories or modify both the backup and its manifest.
- SHA-256 detects **accidental corruption or modifications when the manifest remains trusted**, not **authenticity**. A malicious actor who can replace both backup and manifest can forge a matching checksum; no HMAC/signature is introduced without a separate threat model.
- Legacy backup files without manifests are **not silently trusted**. The previous recovery ability is retained as explicit `recover-unverified N`: it loads into memory only, warns that the SHA/GUID provenance is unknown, and keeps normal Save blocked. `recover N` accepts only verified backups.
- **Retention policy:** automatic retention of all numbered backups, capped at 100,000 slots per filename; on exhaustion **Save fails safely**. No silent pruning/deleting backups. Local recovery is Git-ignored. Teams should archive/clean old backups explicitly under their chosen retention policy after confirming they are no longer needed.
- Crash in staging: on process crash, the original remains unchanged if commit did not begin. Orphan `.gameengine-stage-*` directories may remain; do not blindly delete their contents without inspection. The OS lock releases automatically.
- Conflict copies (`*.external-conflict.N`, `*.working-conflict.N`) are local, never treated as a valid `main.scene` automatically. Use **Save As** and explicitly reload/resolve the external file.

## 5. GUI and command behavior

- A new or changed recovery state triggers **one** modal (no every-frame reopening). The modal requires saving a copy to a *new* scene filename before enabling **Reload external scene**. Dismiss keeps `main.scene` protected. Terminal Save is also blocked until explicit resolution.
- The GUI cannot silently treat a `PublishedDurabilityUncertain` or conflict state as clean. `CommandSystem` reports and protects the scene and re-verifies visible published bytes on normal success.
- Existing Undo, Play/Stop, Git integration and scene parsing are retained. The save code has no Git, Perforce or platform version-control API dependency.

## 6. Migration instructions

1. **Back up your actual project, `.git`, `scenes` and local `.backups` first.** This code was reviewed in an extracted ZIP, not your live working tree.
2. Copy only M0 code/test/docs patches into the Architecture Foundation / M0 Independent Review baseline. Do not replace local scenes or commands.
3. Leave v2/v3 files unchanged; no v4 rewriting is done on Load. When first saving an existing scene after this update, `.scene-guid` and new manifest-backed backups are created alongside it.
4. Add `.scene-guid` files to version control alongside their associated scenes if the team wants stable identities across project copies. Never commit the inert `.save-lock` file or local backup/conflict copies.
5. Treat legacy `*.bak.N` as unverified; inspect manually and use explicit `recover-unverified N` if a historical rescue is necessary.
6. Close older engine instances before migrating a legacy `.save-lock` DIRECTORY as described in section 1.

## 7. Remaining safety risks / acceptance gate

1. **Uncooperative external writer after the final observation**: no unconditional cross-platform guarantee; controlled race tests demonstrate detection for injected pre/post publish schedules only.
2. **Windows/macOS runtime execution, filesystem/ACL durability, symlinks, locking and the GUI modal**: not tested here; CI configuration exists but GitHub CI has not been executed in this session.
3. **Power interruption or unmounted/network filesystem during commit**: simulated fsync and SIGKILL tests are useful but NOT a proof of power-loss durability.
4. **Malicious backup+manifest edits and symlink/dir swaps by an active adversary**: no authentication or fully fd-relative backup API in this phase.
5. **POSIX extended ACLs/xattrs**: ownership/mode preservation is tested on Linux, but ACL/xattr preservation remains unverified. Some shared-folder permission setups may intentionally fail closed.
6. **Legacy return-type callers**: old bool `Save` APIs remain. New callers should use `SaveDetailed` to distinguish prepublication failures, durability uncertainty and conflicts.

**M0 acceptance recommendation: HOLD for cross-platform/production sign-off.** This release significantly improves Linux local safety and makes injected conflicts explicit, but the above are genuine residual limitations. Do not interpret the Linux tests as validation of Windows, macOS, GUI or all possible external-writer schedules. M1 remains unauthorized.

## 8. Independent audit addendum (2026-11-17)

The isolated audit in `M0_FINAL_INDEPENDENT_AUDIT.md` reproducibly demonstrated that the former check-then-rollback exchange could replace a second external edit. Automatic rollback is therefore disabled; conflict-sidecar preservation and explicit reconciliation are used instead. During recovery, a named Save As now uses create-only publication so a racing external writer cannot be overwritten. Re-acquiring an already held `SceneWriteLock` is rejected, and saves of files with hard-link aliases fail closed.

These changes do **not** provide universal CAS against non-cooperating external writers and are not a substitute for Windows/macOS execution verification. The engine can publish its version to `main.scene` before discovering a concurrent edit; the displaced external content is then retained under a conflict filename, and the editor remains in protected conflict state. End-user reconciliation is explicit.
