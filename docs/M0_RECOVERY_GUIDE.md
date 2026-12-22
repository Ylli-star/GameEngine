# M0 — Safe scene recovery and Windows verification

## Normal save

- `save` / Ctrl+S validates the in-memory scene, verifies the previous `main.scene` is still the same file that was loaded/saved, creates a numbered immutable backup and then replaces `main.scene`.
- Backups are stored at `scenes/.backups/main.scene.bak.1`, `.2`, and so on. They are excluded from Git staging by `.gitignore` because they are local recovery artifacts.
- `save recovery` writes `scenes/recovery.scene` instead of modifying `main.scene` (if that file already exists, it is also validated and backed up).
- Scene format remains **v3**; v2 and v3 loads are still supported.

## When a scene fails to load or changes externally

The engine keeps the existing in-memory scene and enters recovery protection. **Do not delete or manually replace the original before copying it to a safe location.**

1. Make a separate copy of `scenes/main.scene` and `scenes/.backups/` outside the project.
2. Inspect the original (for instance, Git merge markers like `<<<<<<<`, `=======`, `>>>>>>>`).
3. List the backup numbers from the project's `.backups` folder.
4. In the terminal run `recover 2` (replace `2` with the intended backup number). This validates the backup and loads it into memory without touching `main.scene`.
5. Run `save recovery` to create a separate scene file you can inspect.
6. Repair `main.scene` in a suitable editor or source-control tool, and run `load`. The normal Save guard is removed only after successful parsing of the actual file.

If a previous crash left a `<scene>.save-lock` directory, **first verify that no GameEngine process is saving that file**. Then take a full copy of the affected scene and backups before manually removing the stale lock directory. Never auto-delete a lock belonging to an active process.

## Windows build and tests

In PowerShell, open the extracted M0 folder, not `C:\Windows\System32`:

```powershell
cd "$env:USERPROFILE\Downloads\GameEngine_M0_FoundationSafety"
cmake -S . -B build -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build --build-config Release --output-on-failure
```

After these pass, for the full editor you can try a separate GUI build:

```powershell
cmake -S . -B build-gui -DGAMEENGINE_BUILD_EDITOR=ON -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build-gui --config Release
.\build-gui\Release\GameEngine.exe
```

The GUI needs Git, Jinja2 and access to the pinned upstream dependencies (GLFW/GLM/ImGui/GLAD) on the first configure. A passing core-only test does **not** imply the GUI compiled.

## Applying the patch safely

Use the **patch ZIP** only on the exact **ArchitectureFoundation** baseline. It does not contain `scenes/`, `commands/`, `.git/`, or generated build files. Before merging the patch, commit or back up uncommitted source changes; then copy the patch's relative file paths into your project, inspect the diff, build and run CTest.

Do not apply it blindly over Milestone 9 or a different branch: request a three-way merge instead.
