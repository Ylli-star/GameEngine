# Windows hotfix (Milestone 6)

## Reported from Windows 11 / MSVC 19.51 / Visual Studio 18 2026

CMake configure and `GameEngine.exe` build succeeded, and 3 of 4 CTests passed. `RegressionTests` ended with Windows status `0xC0000409`. The original test kept an `std::ifstream` open while calling `std::filesystem::remove_all()` on its parent temporary directory. Linux typically permits unlinking open files, but Windows usually does not. The resulting uncaught filesystem exception is a plausible cause of the process termination.

### Changes

- Close `confirm` before deleting the temporary fixture directory.
- Use non-throwing `std::filesystem::remove_all(path, error_code)` and print its error if cleanup fails.
- Catch `std::exception` around the test so further Windows-only failures provide actionable diagnostics.

This is a narrowly scoped test fix; no core engine logic or graphical code was changed. Windows runtime behavior has not been directly verified in this environment.

### Verify on Windows (PowerShell)

```powershell
cd "$env:USERPROFILE\Downloads\GameEngine_Milestone6_WindowsHotfix"
cmake -S . -B build -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build --build-config Release --output-on-failure
```

If RegressionTests still fails, run it directly to see the new diagnostic:

```powershell
.\build\Release\RegressionTests.exe ".\commands"
```

### `pwsh.exe` warning

The VS2026/MSBuild output also had `pwsh.exe is not recognized`. This did not prevent the user-reported executable and tests from compiling. `pwsh.exe` is PowerShell 7, not the Windows PowerShell 5.1 executable `powershell.exe`. Treat that warning separately; inspect the generated .vcxproj/.targets for the origin, or install PowerShell 7 if an actual build step needs it.
