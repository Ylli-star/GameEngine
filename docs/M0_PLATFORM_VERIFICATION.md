# M0 Platform Verification Matrix — 2026-11-17

All results below refer to actual execution in the isolated Linux x86_64 environment, except the explicitly labeled source-review-only columns.

| Platform | Source review | Core build | Unit/integration CTest | Strict warnings / sanitizers | GUI test | Actual OS-specific save runtime |
|---|---|---|---|---|---|---|
| Linux x86_64 | Yes | **PASS** | **17/17 PASS** | **GCC 14.2 ASan+UBSan+Werror 17/17; Clang 17 Werror 17/17** | **NOT VERIFIED** | **Verified for named deterministic local-file scenarios only** |
| Windows | Yes, Windows branches | **NOT RUN** | **NOT RUN** | **NOT RUN** | **NOT RUN** | **NOT VERIFIED** |
| macOS | Yes, macOS/POSIX branches | **NOT RUN** | **NOT RUN** | **NOT RUN** | **NOT RUN** | **NOT VERIFIED** |

## Actual builds

- Linux CMake core-only baseline (before changes): 13/13 PASS.
- Linux CMake core-only after changes: 17/17 PASS.
- Linux GCC 14.2 Debug, `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`, `-fsanitize=address,undefined`, `-fno-omit-frame-pointer`: 17/17 PASS, no sanitizer reports.
- Linux Clang 17 Release, same strict warning flags: 17/17 PASS.
- Four new CTest executables reproduce rollback overwrite, recovery Save As clobber, double-acquire, and hard-link alias defects; **each was observed to fail before its correction and to pass afterward**.

## Windows/macOS validation required before M0 approval

1. Build core and run all tests under MSVC on Windows, with filesystem behavior observed on a real NTFS volume.
2. Exercise `ReplaceFileW` success and partial failures; check displaced-file recovery, unchanged/new ACLs, alternate data streams, timestamps, file IDs and sharing violations; check Windows `MoveFileExW` no-overwrite behavior.
3. Test crash/power-loss durability and appropriately classify uncertain outcomes; `FlushFileBuffers` on staged file is not itself proof of destination-directory durability.
4. Exercise `LockFileEx`, stale-OS-handle release, process termination, scene hard-link alias safeguards, and external Git/text-editor edits.
5. Build and run macOS on APFS, covering `renamex_np(RENAME_SWAP)` availability, directory fsync, link counts, file metadata, ACL/xattrs and symbolic links.
6. Run actual ImGui/GLFW editor on a supported GPU; test conflict modal, Save As/Reload, main.scene protection and focus/keyboard state after failed Save.
7. Run real CI workflow and retain logs; the workflow's existence does not demonstrate platform test completion.
8. Execute backups/recovery against actual projects (separate copies, not production originals), including manifest mismatch, orphaned backups and interrupted saves.

**Acceptance:** HOLD pending the above platform-specific verification and a documented resolution/limitation statement for noncooperating external writers.
