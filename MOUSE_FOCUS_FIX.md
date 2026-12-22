# Milestone 8 mouse and focus hotfix (based on Milestone 8)

## Reported bugs

1. While moving the selected object with arrow keys, the highlighted/focused toolbar control moved across Play, Stop, Debug and Release.
2. Holding RMB over the scene hid the cursor, but mouse motion still seemed to affect the UI pointer instead of being fully captured.

## Source fixes (`src/EditorApp.cpp`)

- Disabled `ImGuiConfigFlags_NavEnableKeyboard`. This is the source of the toolbar focus behavior. Arrow keys remain available to `handleViewportShortcuts()` for moving selected objects. The trade-off is that tab/directional keyboard navigation between ImGui widgets is disabled until a more selective navigation routing system is added; editing text remains supported.
- Kept `GLFW_CURSOR_DISABLED` instead of `GLFW_CURSOR_HIDDEN`; verify that GLFW actually entered disabled mode before starting drag.
- Paused ImGui OS cursor changes during a camera gesture with `ImGuiConfigFlags_NoMouseCursorChange`, and sent a fixed mouse position to ImGui while reading *virtual* GLFW coordinates for orbit/pan. The grab-hand overlay remains fixed at the drag origin.
- Removed redundant `glfwSetCursorPos()` on release. GLFW explicitly restores the last visible desktop cursor position when returning from disabled mode to normal mode.
- Kept existing release-on-button-up/focus-loss logic. Raw motion is enabled only when supported, and disabled on release.

## Manual acceptance checklist — Windows (important)

1. Start editor; `add cube` and select it by mouse. Use Left/Right/Up/Down repeatedly. Only the cube should move. The Play/Stop toolbar should not change keyboard highlight/selection.
2. Hover viewport and hold right mouse. A grab-hand should appear *at the initial point*; rotate the camera extensively and move the physical mouse beyond window edges. The OS cursor should remain captured to the window. The grab-hand must not move and buttons must not become hovered by invisible pointer movement.
3. Release right mouse. Pointer should appear where the drag started. Move over a button, confirm normal clicking works.
4. Repeat with middle mouse pan; repeat after resizing the window and changing DPI if applicable.
5. Alt+Tab out while holding RMB. Capture must release. Return and verify normal pointer behavior.
6. Test RMB+WASDQE fly and regular arrow-key object movement; ensure no interference with terminal InputText.

## Verification completed here

- Core-only CMake build with GCC 14 and `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`: **passed**.
- `ctest` core-only: **6/6 passed**.
- GUI/OpenGL integration and real Windows pointer behavior: **NOT tested in this container** because GLFW/ImGui/OpenGL development dependencies are unavailable. These changes are reviewed, not Windows-runtime-proven.

## Build/Run on Windows

```powershell
cd "$env:USERPROFILE\Downloads\GameEngine_Milestone8_MouseFocusFix"
cmake -S . -B build -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build --build-config Release --output-on-failure
.\build\Release\GameEngine.exe
```
