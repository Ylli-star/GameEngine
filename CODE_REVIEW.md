# Milestone 6 — strict code review and verification

**Verdict:** the core remains healthy under current tests; the reported reproducible bugs have fixes plus regression coverage. This is NOT a claim that GUI/runtime GPU behavior was verified.

## Review findings — fixed and tested (pure C++)

| Finding | Resolution | Verification |
|---|---|---|
| CRLF scene header/records | remove trailing `\r` after `getline` | Windows-formatted fixture loads |
| Negative and max unsigned IDs, allocator wrap | strict `from_chars`, reserve 0/MAX, safe next-ID generation | reject -1, 0, UINT64_MAX, malformed; high valid ID then add |
| Clipboard polluted by Play | `copy` blocked in read-only Play; paste already blocked | Play-mode command regression |
| `commands/` trailing separator broke `scenes/` | normalize path before computing sibling directory | trailing path + save check |
| Apostrophe within a word | quote opens only at start of token | `rename Cube Ylli's` |
| Inconsistent capitalization | ASCII case folding in find/unique names/remove; serializer duplicate checks | select mixed case, rename collision |
| Play selection lost | preserve selected stable ID when restoring scene | runtime selection regression |
| Load O(n^2) | hash sets for duplicate detection, bulk scene replacement | 10,000-object load fixture, 0.03s plain GCC in this environment |
| Undo stored 200 complete scene snapshots per 100 edits | per-entity reversible delta + order IDs for structural changes; nudge coalescing | 200 nudges, undo moves, undo add, redo both |
| Selection clears console | remove `clearLog()` in selection path | log persistence regression |
| Dirty flag and save robustness | compare scene against last-saved content; reject duplicate Save IDs/names | dirty/Save and duplicate regressions |
| Runtime project path | runtime search from working dir/exe parents with optional override | simulated relocated build path regression |
| Atomic text writes | temporary file + replace in core SafeFileIO | write and read back regression |

## Changes reviewed statically, not compiled/tested as GUI

- Ctrl+Z / Ctrl+V / Ctrl+S routed in focused viewport even with no selection.
- Explorer directory iteration uses error codes, throttled to one scan per second.
- `.scene` disabled for editing in text panel. `.txt` save is atomic, detects external changes, and refuses to discard unsaved edits by switching files.
- Loading `main.scene` at app startup, unsaved-changes confirmation at exit (also terminal `exit`), and unsaved marker in status bar.
- ColorEdit uses a command for every change, coalescing changes when possible so popup changes participate in Undo.
- Grid after opaque objects, with disabled depth writes; cached program uniform locations, CPU normal matrices, picking normalization under FBO cap.

**GPU verification blocker:** `cmake -DGAMEENGINE_BUILD_EDITOR=ON` failed while fetching GLFW from GitHub (`Could not resolve host: github.com`). Thus no GLFW/ImGui/OpenGL binary was compiled and no visual rendering, ImGui API compatibility or Windows dialogs were directly verified in this environment.

## Reproducible checks

Configuration:

```bash
cmake -S . -B build-san -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS='-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -fsanitize=address,undefined -fno-omit-frame-pointer' \
  -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build build-san -j4
ASAN_OPTIONS=detect_leaks=1 ctest --test-dir build-san --output-on-failure
```

Result: **4/4 passed** (`CommandTests`, `SelectionTests`, `RuntimeTests`, `RegressionTests`), 0 compile warnings in strict GCC build, no sanitizer reports. Performance measurement from this Linux container is **not** a Windows benchmark.

## Remaining risks / deliberate limitations

1. **GUI unverified:** Windows compile and end-to-end UI tests remain mandatory before release. Rendering depth/grid blending and focus behavior are plausible but not yet visual QA-verified.
2. **ASCII-only case folding:** UTF-8 locale-aware comparisons aren't implemented for names with non-ASCII casing.
3. **Undo speed:** temporary full-scene copy during Execute is O(n); history memory is reduced but 10,000-object editing might still benefit from fully specialized commands. Structural edits store object order arrays.
4. **Save concurrency:** atomic rename prevents partial output but does not resolve edits from two running editor instances simultaneously or a crash during a hardware cache flush.
5. **Performance:** 10,000 separate OpenGL draw calls, per-object matrix inverse on CPU, linear find in ordinary scene edits; later consider ECS, component caching and instancing.
6. **Runtime profiles:** Debug Test / Release Test are in-editor test modes, not independently built game executables.
7. **Content pipeline:** no physics, audio, asset import, scripts or binary game export yet.

Recommendation: run Windows GUI QA before adding new engine systems. Then prioritize scene/object lookup indices, asset loading and component architecture.
