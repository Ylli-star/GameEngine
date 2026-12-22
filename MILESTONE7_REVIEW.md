# Milestone 7 — strict review (Lighting + Git)

## Implemented

- New `light` scene object with **point** / **directional** types, color, intensity (0..20), range (0.1..1000). Editor Inspector and terminal controls. Up to **8 visible lights** uploaded to GLSL per frame, ambient plus Blinn-Phong shading. Selected light gizmo is a small emissive sphere, pickable and undoable.
- `.scene` format **3**, preserving light attributes. `GameEngineScene 2` is still accepted on Load, and new Save writes version 3. Parsing remains transactional and validates finite numbers, duplicate IDs/names and light bounds.
- Real Git CLI integration using **argument-based process execution**, not shell interpolation. Local init, status, commit, log, branch, switch, restore scene from commit, whole-project historical branch. A new Version Control dock panel supports safe local operations; remote push/pull use Git CLI / VS Code.
- Snapshot behavior: commit is explicitly triggered, and requires the editor scene to be saved. `vc restore` parses directly in memory; it does not overwrite `.scene` on disk until Save. Git history remains intact. `vc branch-from` creates a new branch, not a destructive reset.
- `.gitignore` excludes build outputs, temporary files and common secret files.

## Validation performed

- Core configured and compiled with GCC C++17 and `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`.
- GCC AddressSanitizer + UndefinedBehaviorSanitizer with **5/5 tests passing** (CommandTests, SelectionTests, RuntimeTests, RegressionTests, LightingGitTests).
- Git test **actually called the installed Git executable**: initialized repository, committed snapshots, created/switched feature branch, read historical scene, created historical branch, rejected unsafe hashes/branch names.
- Old scene version 2 and new scene version 3 coexist in the tests.

## Unverified / limits (do not mistake for GPU QA)

1. **OpenGL and Dear ImGui build/rendering not executed here.** Dependency sources unavailable in this container; Windows GUI compile and visual lighting QA are required. Verify OpenGL 3.3 shader compilation, light uniform indexing, directional orientation, depth, mouse picking, sliders and panel docking on Windows.
2. Windows `CreateProcessW` Git wrapper **not executed** here; Linux child-process branch was exercised. Windows-specific integration has to pass LightingGitTests on your PC. Check Git for Windows on PATH.
3. No cast shadows, shadow maps, spotlights, HDR, clustered lighting or PBR. Only the first eight visible lights affect meshes; others still appear as icons.
4. `vc snapshot` uses `git add -A .` to snapshot the project. `.gitignore` protects common build/secret artifacts, but a user should inspect project files before pushing to a remote.
5. Git commits are manual; event-by-event autosave and multi-user simultaneous scene collaboration are not implemented. Git commits + branches provide robust checkpoints and teamwork via normal push/pull in Git/VS Code.
6. Git commands currently run synchronously; `push`/`pull` are intentionally kept outside the editor to avoid stalling rendering while waiting on network or auth.
7. Full-project historical branch switching changes source/assets on disk; restart/rebuild the editor when needed. Existing branch is not destroyed, and commands refuse a dirty Git working tree.
