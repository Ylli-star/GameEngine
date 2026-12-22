# Applying the Milestone 10 patch to an existing GameEngine Milestone 9 project

1. Close GameEngine and **back up the entire project**, especially `scenes/`, `commands/` if personalized, and `.git/`.
2. Extract the **PatchOnly** archive. It contains just modified source/include/test files, `CMakeLists.txt`, `README.md`, this document, and `AUDIT_REPORT.md`, preserving all existing game scenes and command assets.
3. Copy the relative folders from the patch archive over your Milestone 9 project root; choose **replace source files**, not delete the target folder. Do not copy any unrelated sample `scenes/` or `.git/` contents.
4. PowerShell from the actual project root:

```powershell
cmake -S . -B build -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build --build-config Release --output-on-failure
.\build\Release\GameEngine.exe
```

5. If CMake reuses old cache / versions incorrectly, prefer a clean **new build folder** without touching your scenes:

```powershell
cmake -S . -B build-m10 -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build-m10 --config Release
ctest --test-dir build-m10 --build-config Release --output-on-failure
.\build-m10\Release\GameEngine.exe
```

No test result is presumed on your Windows system until you actually run CTest. Read `AUDIT_REPORT.md` for exact verified Linux test results and outstanding GUI/Windows acceptance checks.
