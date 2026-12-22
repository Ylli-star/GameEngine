# GameEngine Milestone 9 — Strict Hotfix Review

Kjo paketë bazohet në `GameEngine_Milestone8_MouseFocusFix` dhe korrigjon raportin e fundit të bug-eve. Bërthama dhe testet u kompiluan lokalisht në Linux; **ndërfaqja grafike nuk u kompilua dhe nuk u ekzekutua**, sepse varësitë grafike nuk mund të shkarkohen nga GitHub në këtë mjedis. Ndaj shënimet e GUI-së më poshtë janë implementime të kontrolluara me lexim kodi, jo rezultate testimi vizual.

## Korrigjimet

| Problemi i raportuar | Ndryshimi | Verifikimi |
|---|---|---|
| `CommandSystem("commands")` bën `absolute("")` | Normalizohet në rrugë absolute përpara `parent_path` | Test regresioni + ekzekutim `RuntimeTests commands` |
| `normalizedDirectory("/")` ngec | Ndalohet traversal kur `parent == current` | Test regresioni |
| `move` i përsëritur konsumon Undo | `SceneEditCommand::hasEffect`; no-op nuk futet në historik e nuk fshin redo | Test regresioni |
| `nudge +0.25` pastaj `-0.25` konsumon Undo | Pas coalescing, hiqet hyrja nëse `before == after` | Test regresioni |
| Rename double-click popup nuk hapet | `OpenPopup` dhe `BeginPopupModal` tani janë në të njëjtin ImGui ID scope | Review kodi; kërkon Windows GUI |
| Terminal Down fshin draft-in | Pa histori aktive, Down nuk prek buffer-in | Review kodi; kërkon Windows GUI |
| Skedar mbi 16 KB gjeneron gabime çdo frame | Buffer dinamik deri 8 MiB; timestamp përditësohet edhe kur skedari është tepër i madh; ndalohet save në atë rast | Review kodi; kërkon Windows GUI |
| Inspector Tab nga X në Y humb Undo | Kontrollet X/Y/Z janë individuale, me commit në deactivation/focus switch | Review kodi; kërkon Windows GUI |
| Light slider krijon veprime/log çdo frame | Preview gjatë drag; një commit me Undo pas mbarimit | Review kodi; kërkon Windows GUI |
| ColorEdit krijon veprime/log çdo frame | Preview i ndryshimit; commit pas ndërprerjes së redaktimit | Review kodi; kërkon Windows GUI |
| `vc status/log/branches` bllokohen në Play | Të lejuara si komanda leximi; mutacionet mbeten të bllokuara | Test regresioni + review GUI |
| Git mund të bllokojë renderer-in | Query-t read-only të panelit Git kryhen përmes `std::async`, polling në frame | Review kodi; kërkon Windows GUI |
| POSIX `fork()` + allocations | `posix_spawnp` me argumente të formuara përpara spawn; Git -C | 6 testet e bërthamës me ASan/UBSan |
| Range dhe Scale në Inspector kufizohen në 100 | Range deri 1000, Scale deri 100000 | Review kodi; kërkon Windows GUI |
| Status bar mbulon panelet | `BeginViewportSideBar` rezervon hapësirë përpara `DockSpaceOverViewport` | Review kodi; kërkon Windows GUI |

## Testet lokale

CMake vetëm për bërthamën:

```
cmake -S . -B build-core -DGAMEENGINE_BUILD_EDITOR=OFF -DGAMEENGINE_BUILD_TESTS=ON
cmake --build build-core
ctest --test-dir build-core --output-on-failure
```

U përdorën edhe `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror` dhe `-fsanitize=address,undefined -fno-omit-frame-pointer`. Rezultati i fundit: **6/6 teste passed**.

Testi i posaçëm `./build-core/RuntimeTests commands` u ekzekutua me sukses nga rrënja e projektit.

## Kufizime që nuk duhen fshehur

1. Nuk disponojmë build/testim të GUI-së OpenGL në këtë mjedis: në Windows duhen provuar Rename popup, terminal history, Inspector Tab, slider-at, paneli Git, status bar dhe hapja e skedarëve të mëdhenj.
2. Komandat Git nga **terminali i integruar** dhe operacionet Git që ndryshojnë repository mbeten sinkrone; vetëm query-t read-only të panelit Git u zhvendosën në një punë asinkrone. Mund të ketë një vonesë në UI kur ekzekutohen operacione të rënda nga terminali.
3. InputTextMultiline përdor një buffer që zgjerohet gjatë hapjes së skedarit, por nuk mbështet rritje të pakufizuar gjatë shtypjes së tekstit; hapja mbi 8 MiB refuzohet si read-only, pa fshirë përmbajtjen origjinale.
4. Testet C++ nuk zëvendësojnë testet e ndërveprimit me tastierë e maus, DPI dhe GPU në Windows.
5. Ky hotfix nuk ndryshon formatin e ruajtjes `.scene`, ndërfaqen e komandave ose mekanizmin e Git commits.

## Test manual në Windows

- `ctest --test-dir build --build-config Release --output-on-failure` — priten **6/6 passed**.
- Shkruaj `select Cube`, redakto pozicionin X dhe kalo me Tab në Y, pastaj `undo`.
- Double-click një objekt te Hierarchy → Rename duhet të hapet, me fokus në popup.
- Shkruaj tekst në terminal, shtyp Down pa hyrë në history → teksti duhet të mbetet.
- Hap një `main.scene` mbi 16 KB → pa log spam, pa stale buffer.
- Zvarrit `Intensity`, lësho dhe shtyp Undo → duhet një edit në histori, jo dhjetëra.
- Ndërsa Play është aktiv, `vc status`, `vc log`, `vc branches` janë të disponueshme; `vc snapshot` mbetet i bllokuar.
- Paneli Version Control duhet të shfaqë `Reading...` pa ngrirë frame-t gjatë `Status`, `History`, `Branches`.
- Rezizo dritaren: Status bar nuk duhet të mbulojë terminalin ose panelet.
