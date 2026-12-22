# GameEngine — Milestone 10: Comprehensive Audit (based on Milestone 9)


**Milestone 10** fixes scene-load data loss, indexed naming performance, UTF-8 boundaries, binary32 precision, select "none", invalid scale input, Explorer dirty-file confirmation, Play selection, Git process safety, hierarchy clipping, and partial ImGui initialization cleanup. Existing game editor features remain. Read **[AUDIT_REPORT.md](AUDIT_REPORT.md)** for exact modified files, tests and unresolved platform/UI verification.

**Keep your existing work:** Back up `scenes/` and `.git/` from the previous GameEngine folder before adopting this complete source ZIP. The separate *PatchOnly* ZIP intentionally omits project scenes/assets and replaces code only.

**Recovering a damaged scene:** If `main.scene` contains invalid data (including Git merge markers), the editor refuses to overwrite it. Use `save recovery` to preserve the working scene separately; repair `scenes/main.scene`, then execute `load` to clear the protection. A separate `save backup` is not equivalent to saving `main.scene`.

GameEngine është editor 3D desktop me C++17, OpenGL 3.3, Dear ImGui, komanda në terminal, primitive 3D, kamera, selektim, Inspector, Play Mode, undo/redo, ndriçim dhe Git version control.

Ky version ruan funksionalitetin e Milestone 8 Mouse & Focus Fix dhe adreson bug-et e raportuara për rrugët, Undo, Inspector, Terminal, skedarët e mëdhenj, dhe GUI-n e Git-it. Shiko [`STRICT_HOTFIX_REVIEW.md`](STRICT_HOTFIX_REVIEW.md) për ndryshimet dhe kufizimet e verifikimit.

## Windows PowerShell — build/test

Kërkohen Visual Studio 2022/2026 me *Desktop development with C++*, CMake, Git dhe Python/Jinja2. Konfigurimi fillestar shkarkon GLFW, GLM, GLAD dhe ImGui nga GitHub.

```powershell
python -m pip install jinja2
cd "$env:USERPROFILE\Downloads\GameEngine_Milestone10_Audit"
cmake -S . -B build -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build --build-config Release --output-on-failure
.\build\Release\GameEngine.exe
```

**Nëse do vetëm testet e C++ pa OpenGL/ImGui:**

```powershell
cmake -S . -B build-core -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build-core --config Release
ctest --test-dir build-core --build-config Release --output-on-failure
.\build-core\Release\RuntimeTests.exe commands
```

`'pwsh.exe' is not recognized` mund të shfaqet nga skriptet e varësive në disa konfigurime Visual Studio. Nëse objektet dhe testet u ndërtuan, kjo nuk do të thotë automatikisht që build-i dështoi; shiko rezultatin e CMake/CTest.

## Komandat kryesore

```
add cube
add sphere
add plane
add quad
add cylinder
add cone
add capsule
add torus
add pyramid
add light
select Cube
move 1 2 3
move Sphere 4 0 0
undo
redo
save
vc init
vc status
vc snapshot "Skena e pare"
vc log
vc branches
```

Kur ke selektuar një objekt, `move`, `scale`, `rotate`, `color` dhe veprimet e tjera mund të përdoren pa emër; një emër specifik e ndryshon vetëm objektin e kërkuar.

## Kamera

- RMB drag: orbit me cursor capture / grab icon.
- RMB + WASD/QE: fly camera. MMB drag: pan. Mouse wheel: zoom.
- Klikim mbi objekt: selektim. Shigjetat: lëvizje e objektit; Ctrl+C/V: copy/paste; Ctrl+Z/Y: undo/redo.

## Testet lokale

Bërthama u testua lokalisht me GCC `-Werror`, ASan dhe UBSan: **7/7 kaluan me GCC/ASan/UBSan dhe 7/7 me Clang 17**, përfshirë regresionet e reja. **GUI-ja dhe renderer-i nuk mund të kompiloheshin këtu** sepse nuk ka DNS për GitHub dhe nuk disponohen varësitë grafike të projektit; këto mbeten për verifikim në Windows.

Dokumente të tjera: `STRICT_HOTFIX_REVIEW.md`, `TEAM_GIT_GUIDE.md`, `MILESTONE8_REVIEW.md`.

---

## Architecture Foundation (new code slice)

This source bundle includes a [full A–T capability and priority assessment](docs/ENGINE_ARCHITECTURE_ASSESSMENT.md) and a [verified change report](docs/FOUNDATION_CHANGE_REPORT.md). The only new engine capability is a fixed 60 Hz Play clock with Pause/Step support in the existing RuntimeSession; the original editor, scene, rendering and VCS systems are preserved. The new `FixedStepTests` is part of CTest. See the report for test results and remaining GPU/Windows verification.

## M0 — Scene safety and automated verification

M0 extends the existing v2/v3 scene reader and v3 writer; it does **not** add
new components, transform hierarchy, new formats or a standalone player.
Successful saves create immutable local backups in `scenes/.backups/`, protect
against external modifications since the last load, and validate both the
in-memory scene and existing file before atomic replacement.

Use `recover <backup-number>` to load a verified backup **into memory only**.
Use `save recovery` to write a separate recovery file, not the protected
`main.scene`. An empty scene cannot overwrite an existing populated scene.

For test instructions, cross-platform CI status, limitations and failure
recovery, see [M0 completion report](docs/M0_COMPLETION_REPORT.md) and
[M0 recovery guide](docs/M0_RECOVERY_GUIDE.md).

## M0 final save architecture

The existing Scene/Command/Runtime systems are retained. Scene saves now use a per-file OS lock,
revision comparison and atomic displaced-version verification (on supported filesystems), with
conflict recovery, GUID/SHA-256 backup manifests, and explicit publish/durability outcomes.

Read `docs/M0_FINAL_SAVE_ARCHITECTURE.md` and `docs/M0_FINAL_VERIFICATION_REPORT.md` before
applying this update to a working project. Old v2/v3 scenes are unchanged. The editor can
preserve a recovery copy of in-memory data before reloading an external scene; legacy backups
without manifests require the explicit `recover-unverified N` command.

**M0 remains on HOLD for production acceptance** until Windows/macOS filesystem and GUI paths
are executed on the target platforms and the residual limitations are addressed or accepted.
No M1 systems were introduced.


### Independent M0 audit (2026-11-17)

See `docs/M0_FINAL_INDEPENDENT_AUDIT.md` and `docs/M0_CONCURRENCY_CONTRACT.md`.
The audit removes an unsafe conflict rollback, hardens recovery Save As against filename collisions, rejects double-acquisition of a writer lock, and refuses saves of hard-link-aliased scene files. **M0 remains on HOLD** pending Windows/macOS and GUI verification. No M1 work is included.
