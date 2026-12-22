# Applying the M0 Final Save patch

**Exact expected base:** `GameEngine_M0_IndependentReview_Full.zip` from the prior review. The patch is NOT guaranteed to apply cleanly to older milestones or to a working tree with additional local code changes. Compare/merge instead of blindly overwriting.

1. Before applying, make an **independent backup** of the entire project, including `.git`, `scenes/`, `commands/`, `.backups/` and any uncommitted changes. If your tree is a Git repository, check `git status --short` yourself first.
2. Extract the patch archive. Its code paths (`src/`, `include/`, `tests/`, `docs/`, `.gitignore`, `CMakeLists.txt`) are relative to the project root. Compare them against your working copy and apply/merge the changes.
3. **No `scenes/` or `commands/` files are present in the patch.** Do not replace local scene data.
4. For Windows core-only verification:

```powershell
cmake -S . -B build-m0 -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build-m0 --config Release
ctest --test-dir build-m0 --build-config Release --output-on-failure
```

5. To test the graphical editor, use a separate editor build with `-DGAMEENGINE_BUILD_EDITOR=ON` (requires GLFW/ImGui/GLAD/GLM fetching). Run the recovery dialog tests manually on Windows.
6. A `.save-lock` **FILE** remaining next to a scene is NORMAL; the OS lock is only held while saving. Never delete it while any engine instance may be active. If an older version left `.save-lock` as a **DIRECTORY**, close all old instances and manually archive that directory before upgrading.
7. New backups carry a `.manifest` plus the adjacent `<scene>.scene-guid`. The v2/v3 scene format itself is unchanged. Old backups with no manifest require deliberate, unverified `recover-unverified N` after inspection.
8. Conflict outputs (`*.working-conflict.N` / `*.external-conflict.N`) and backup directories are local recovery data, not Git-tracked project assets. Avoid deleting them before resolving the conflict.

**Acceptance:** Linux core tests passed; Windows/macOS/GUI still require actual target-platform runs. Do not authorize M1 based on this patch alone.
