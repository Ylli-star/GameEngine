# Applying the Architecture Foundation patch

This is an incremental update to **Milestone 10 Comprehensive Audit**, not a standalone replacement for all branches of the project. **Back up or commit local changes first.** Unzip the patch and copy files over the same relative paths under the existing Milestone 10 project. Review `CMakeLists.txt` if you have customized it: append only the `FixedStepTests` target block rather than replacing local target changes.

Modified files: `CMakeLists.txt`, `include/RuntimeSession.h`, `include/EditorApp.h`, `src/RuntimeSession.cpp`, `src/EditorApp.cpp`, and `README.md`. New files: `tests/FixedStepTests.cpp`, `docs/ENGINE_ARCHITECTURE_ASSESSMENT.md`, `docs/FOUNDATION_CHANGE_REPORT.md`, `docs/PATCH_APPLICATION.md`.

No changes are made to `scenes/`, `commands/`, Git metadata, or user assets. The full project ZIP contains default sample content from the provided source archive, **not** the user's current saved scene. To preserve any custom scene, use the patch rather than replacing the whole project directory.

Windows commands, from the project directory:

```powershell
cmake -S . -B build -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build --build-config Release --output-on-failure
Test-Path ".\build\Release\GameEngine.exe"
```

When `Test-Path` returns True after a successful GUI build, run `.\build\Release\GameEngine.exe`. If CMake fails due to dependencies, keep the old executable and use a core-only build for verification:

```powershell
cmake -S . -B build-core -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build-core --config Release
ctest --test-dir build-core --build-config Release --output-on-failure
```

Check **Debug Test -> Pause -> Step -> Resume -> Stop** visually in the Windows editor. That GUI flow has not been executed in this sandbox.
