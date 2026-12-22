# M0 Save Transaction — Verified Concurrency Contract

This document describes **the code as audited on 2026-11-17**, not a claim of universal atomic compare-and-swap.

## Actors

- **Cooperating GameEngine processes**: must acquire the same per-file OS `.save-lock` (POSIX `flock` or Windows `LockFileEx`). Distinct scene files have distinct locks; no global project lock.
- **Independent project clones**: independent local locks; collaboration occurs later through Git/Perforce/etc. Source-control operations are separate from Save.
- **Noncooperating writers**: Git, text editors, services, or arbitrary programs may ignore engine locks and may still change the destination at any time.

## Current commit sequence

1. Generate v3 scene text in memory and reparse it; reject invalid, non-finite or duplicate objects before touching the scene file.
2. Acquire per-file OS lock with RAII (`SceneWriteLock`); reject an already-owned `SceneWriteLock` object.
3. Capture a single-handle file revision (device/inode or Windows file ID where available, size, modification metadata, SHA-256 and bounded bytes); compare against the successful-load baseline if supplied.
4. If replacing, reject malformed current content, populated-scene-to-empty accidents, and detected existing hard-link aliases. Create GUID sidecar if necessary, publish unique numbered original backup and SHA-256/GUID manifest, verify backup, re-read current scene.
5. Create unique staging directory in destination parent, serialize staged bytes, flush staged data. Preserve POSIX basic owner/group/mode when replacing.
6. **Create new destination**: no-overwrite create (`link` on POSIX, `MoveFileExW` without replace flag on Windows). Another writer creating the name causes failure, not replacement.
7. **Replace existing destination**: Linux `renameat2(RENAME_EXCHANGE)`, macOS `renamex_np(RENAME_SWAP)` (not executed on macOS), Windows `ReplaceFileW` with displaced backup (not executed on Windows). These operations are atomic pathname publications where supported; they do **not** implement file-content compare-and-swap.
8. Inspect displaced content/revision. If it differs from the prior expected revision, **do not roll back**: another write may have happened since the last destination read. Preserve displaced inode under `.external-conflict.N`, publish separate editor working copy under `.working-conflict.N`, synchronize parent dir if supported, return `ConflictPublished` or `PublishedDurabilityUncertain` if sync fails. The current destination remains whatever the last writer made visible. GUI and CommandSystem enter protected/explicit resolution mode.
9. If displaced version matched, inspect the destination bytes to detect writes during publication. If modified, return conflict, retaining prior and editor versions. If matching, synchronize parent dir and return `Published` on supported paths or `PublishedDurabilityUncertain` on detected sync error.
10. On ordinary success, CommandSystem re-reads the destination and adopts the new clean baseline **only** if committed bytes are still there. Failed, conflicted or durability-uncertain outcomes block automatic main.scene overwriting and preserve in-memory work.

## Semantics

| Outcome | Guaranteed conclusion from this implementation |
|---|---|
| `NotPublished` | The operation did not report publication. For original existing-scene conditional exchange failure, no successful exchange was observed. A noncooperating writer may still independently change the target. |
| `Published` | Stage was published, content checks and configured directory-sync steps completed, **at the time observed**. External writers can change files later. Windows directory durability is not separately proven. |
| `PublishedDurabilityUncertain` | Rename/replacement or recovery metadata may have happened, but durable state cannot be confirmed; **never blind-retry**. |
| `ConflictPublished` | A concurrent modification or unexpected content was observed, conflict preservation was attempted, original scene path may now contain engine or external bytes; explicit reconcile required. Check diagnostic for sidecar-preservation failures. |
| `ConflictRestored` | Kept as a legacy enum value for downstream source compatibility; **not returned by automatic rollback anymore**. |

## Why automatic rollback was removed

An unconditional second exchange is not justified by a preceding check. Schedule that previously failed:

```text
Engine: read expected file revision
External: write ExternalFirst
Engine: atomic swap; engine draft now at main.scene, ExternalFirst displaced
Engine: compare main.scene == engine draft
External: write ExternalSecond to main.scene
Engine (old): rollback exchange; ExternalSecond is displaced and later deleted
```

The new algorithm never performs that final overwrite. A deterministic regression test verifies `ExternalSecond` remains at `main.scene`, `ExternalFirst` is preserved separately, and the editor draft remains available. This does **not** prove safety for arbitrary future interleavings or malicious filesystem changes.

## Backup and recovery

- Numbered backups are exclusive, non-overwriting files. Manifest includes scene GUID, exact byte size and SHA-256. Incomplete or missing manifests are **not** automatically trusted; explicit `recover-unverified N` only for historical files lacking manifests.
- `LoadBackup` validates name/location, refuses fixed redirected `.backups` folders, verifies checksum/GUID and parses v2/v3 into temporary Scene before swapping in memory. It does **not** publish recovered bytes to the original pathname.
- Conflict copies are distinct from checksum-manifest backups. They are emergency local copies; `.external-conflict.N` is a hard link to the displaced inode and may continue to reflect writes from a still-open external handle. Do not treat it as an immutable authenticated snapshot.
- GUI recovery requires explicit Save As before reloading main.scene. During the recovery-blocked state, named Save As now uses create-only publication, which fails safely if another writer creates the destination name during the operation.
- Backups are retained without automatic pruning (bounded to 100,000 numbering slots); a full slot range fails closed. Incomplete backup/manifest publication can leave an orphan backup requiring manual attention.

## Platform and threat boundaries

- **Linux**: actual core tests cover OS locks, injected conflicts, `renameat2` exchange, file/directory sync failure, backup verification, kill-before-publication, compatibility v2/v3, and the fixed rollback race. Networked or unusual filesystems have not been validated.
- **Windows**: `ReplaceFileW`, `LockFileEx`, `FlushFileBuffers` and `MoveFileExW` are present in source; behavior under ACLs, antivirus sharing, partial failure and power loss is **NOT VERIFIED**. Directory-sync helper returns Published without a POSIX-equivalent guarantee; do not assert equivalent durability.
- **macOS**: swap and POSIX fsync branches are present in source, not compiled or tested on macOS. Filesystem and metadata behavior remain unverified.
- **Malicious uncooperative processes** with permission to replace parent dirs, symlink targets, backup manifests and sidecar GUIDs can defeat checks. SHA-256 proves content consistency with the manifest, not authenticity if the attacker controls both.
- **No global project lock**; Git/Perforce are logically independent of the local save path.
