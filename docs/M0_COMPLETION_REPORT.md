# M0 — Foundation, Testing & Data Safety: implementation report

**Scope:** M0 only. Source baseline: `GameEngine_ArchitectureFoundation` plus the approved `GameEngine_NextPhase_ArchitectureDesign`. No M1–M8 systems, v4 schema, ECS, transform graph, or runtime separation were introduced.

## Initial verification / repository status

- Read `CMakeLists.txt`, `.gitignore`, `SceneSerializer`, `SafeFileIO`, `CommandSystem`, `EditorApp`, `RuntimeSession`, the existing test sources, and the approved architecture design.
- The supplied baseline archive contains **no `.git/` directory**. `git status` therefore reports `fatal: not a git repository`. The status of the user's actual Windows Git working tree cannot be inferred from this copy. **Do not overwrite that tree without reviewing local changes.**
- The baseline contains **8 CTest targets**, core-only CMake build and no `.github/workflows` CI configuration.
- Before changes: **8/8 passed** on Linux, GCC Release, editor OFF.
- The baseline was copied into a separate M0 work directory; original source archive and `scenes/main.scene` were not touched.

## What changed and why

| Change | Root issue | Behavior |
|---|---|---|
| Transactional scene serialization | A constant `.tmp` name and no backup made saves fragile | Validate the entire generated v3 text with the existing parser before writing. Stage in a unique directory, flush, then atomically publish it on supported filesystems. |
| Existing-scene checks | A corrupted `main.scene` could be overwritten through direct `SceneSerializer::Save` | A scene save checks the existing file can be parsed; rejects malformed data, conflict markers, unreadable file/symlink, and replacing a populated scene with an empty one. |
| External-edit guard | Ctrl+S could overwrite changes made by Git or a separate editor after a successful load | `CommandSystem` records the exact byte baseline on successful load/save. `SaveIfUnchanged` compares the current bytes before writing. Drift blocks Save and sets recovery protection. |
| Durable backup | No recovery history for valid saves | Before replacement, an immutable numbered copy is published atomically at `scenes/.backups/<name>.scene.bak.N`. Existing backups are not overwritten. Any failure leaves the original scene unchanged. |
| Recovery API + command | Backups existed only outside the game editor | `SceneSerializer::LoadBackup` validates a backup and loads it into memory; `recover N` does the same for main.scene and blocks normal Save until explicit repair/reload. `save recovery` exports to a different file. |
| Shared file I/O | The text editor also used a predictable `.editor.tmp` name | The existing `writeTextAtomically` implementation now uses the shared unique staging path and flush/rename workflow. |
| Automated CI | No cross-platform CI in the supplied archive | Added GitHub Actions matrix for Windows, Linux, macOS in Debug and Release (core-only), plus Linux sanitizer job. CI is added but **has not run on GitHub in this session**. |
| Regression tests | Few explicit crash/interrupted-save and backup cases | `SceneSafetyTests` covers empty/v2/v3/corrupt/unsupported scenes, Git markers, serialization rejection, backup recovery, failed save lock, external modifications, and >16 MiB input. `AuditTests` now deliberately repairs its corrupt fixture outside the unsafe serializer path. |

## Exact files modified

- `.gitignore` — exclude local recovery copies and transaction staging/lock folders from Git.
- `.github/workflows/core-ci.yml` (new) — cross-platform automated core builds and CTest.
- `CMakeLists.txt` — register the new `SceneSafetyTests` CTest target.
- `include/SceneSerializer.h`, `src/SceneSerializer.cpp` — checked writes, original validation, immutable backups, explicit recovery API, bounded scene file loading.
- `include/SafeFileIO.h`, `src/SafeFileIO.cpp` — bounded reads, unique staging, POSIX fsync/Windows FlushFileBuffers, safe publication.
- `include/CommandSystem.h`, `src/CommandSystem.cpp` — baseline snapshot, external edit guard, recovery command and contextual error state.
- `src/EditorApp.cpp` — recovery guidance in existing error dialog.
- `tests/AuditTests.cpp` — updates the old test that performed an unsafe forced overwrite of deliberately corrupted data.
- `tests/SceneSafetyTests.cpp` (new) — M0 data safety regressions.
- `docs/M0_COMPLETION_REPORT.md`, `docs/M0_RECOVERY_GUIDE.md` (new) — this report and recovery instructions.
- `README.md` — new M0 usage summary.

## Tests actually executed

| Platform / configuration | Result |
|---|---|
| Baseline Linux, GCC 14.2, Release, core-only | **8/8 passed** |
| M0 Linux, GCC 14.2, Release, core-only | **9/9 passed** |
| M0 Linux, GCC 14.2, Debug, `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror` with ASan + UBSan | **9/9 passed**, no sanitizer reports |
| M0 Linux, Clang 17, Release, same warnings and `-Werror` | **9/9 passed** |
| Windows MSVC, macOS | **Not executed here**. CI YAML provides runners once committed/pushed. |
| Complete GUI/OpenGL editor | **Not verified**. Local dependency source trees unavailable; offline CMake warned that GLFW, ImGui, GLM and GLAD sources were not populated. |
| Power-loss / OS-crash fault injection, real low-disk-full | **Not tested**; lock/failed-write scenarios were simulated in CTest. |

These results refer to core-only targets and the tests actually executed. They do not certify GPU behavior, Windows filesystem semantics, or successful CI runs.

## Compatibility and architectural decisions

- `GameEngineScene 2` and `3` remain readable; the existing writer continues to emit **version 3**. No v4 migration.
- `Scene` stays the only owner of object data. Transactional load still builds a complete candidate before changing the active scene.
- Existing `RuntimeSession` fixed 60 Hz behavior is unchanged; `FixedStepTests` and `RuntimeTests` were re-run.
- Saving an empty scene into a **new** file is supported. Saving an empty scene *over an existing populated file* now fails explicitly, even after `clear`: this intentional restriction prevents accidental data loss. Use a named Save As or manually resolve the original after retaining a backup.
- The save lock is a directory named `<scene>.save-lock`. If the engine is interrupted, it may remain. It is never cleared automatically because the system cannot safely distinguish a stale lock from a live writer.
- Backups are local and **Git ignored**; they must be backed up separately for disaster recovery. They are never pruned automatically (disk usage can grow).

## Remaining risks / completion gate

1. **M0 implementation and Linux core verification are complete. Full cross-platform verification is still pending.** Do not authorize M1 based on these Linux-only results.
2. CI must run on real Windows and macOS workers. Pay particular attention to Windows `MoveFileExW`, file locks, and paths with non-ASCII characters.
3. Inactive/uncooperative external writers could still race after the final file comparison: the save lock coordinates GameEngine writers, not arbitrary text editors. Strong cross-application compare-and-swap is not portable without OS-specific locking protocols.
4. Power-loss durability depends on filesystem behavior and directory flush support; full crash consistency needs fault injection and on-device validation.
5. Backups are unbounded. Introduce a **separate, explicitly approved** retention policy before shipping at scale; do not silently delete historical backups.
6. No full editor build/GPU test was run here. M0 UI recovery messaging must be manually verified on Windows.

**Verdict:** M0 code slice delivered, local core checks passing; **cross-platform acceptance gate remains open**. M1 has not started and must not start until those checks are reviewed.

---

## Update — M0 final save architecture (independent review follow-up)

The original M0 report above describes the historical implementation and its old directory-based save lock. **The current source supersedes those mechanics:** per-file OS locks, file revision/SHA-256 checks, displaced-version verification, GUI conflict recovery, GUID+checksum backup manifests and explicit commit outcomes are described in `M0_FINAL_SAVE_ARCHITECTURE.md` and `M0_FINAL_VERIFICATION_REPORT.md`. The previously documented old lock-directory behavior is **not** the current runtime behavior. M0 is **not** yet accepted for Windows/macOS production use; M1 has not started.
