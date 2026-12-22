# GameEngine — historiku Git dhe puna në skuadër

GameEngine përdor **Git-in real**. Nuk është një VCS i ri dhe nuk dërgon skedarë automatikisht në internet.

## Konfigurimi i parë (Windows)

Instalo Git for Windows (shumica e instalimeve të CMake/VS e kanë tashmë), pastaj në PowerShell:

```powershell
git --version
git config --global user.name "Emri yt"
git config --global user.email "email@example.com"
```

Në editor hap panelin **Version Control** ose Terminal dhe shkruaj:

```text
vc init
save
vc snapshot "Versioni i pare i skenes"
vc status
vc log
```

**Snapshot** = një commit i vërtetë që regjistron projektin: `src`, `include`, `commands`, `scenes`, `shaders`, etj. `.gitignore` përjashton `build`, `.env` dhe skedarët e përkohshëm. Kontrollo gjithmonë çfarë po shton në Git përpara se ta ndash me ekipin.

## Rikthimi i një versioni

Për të sjellë **vetëm `main.scene`** nga një commit i vjetër pa ndryshuar historikun dhe pa prekur diskun derisa të bësh Save:

```text
vc log
vc restore abc1234
save
vc snapshot "Riktheva skenen qe punonte"
```

Rikthimi i skenës kalon përmes Undo/Redo. Nuk ndryshon `src/`, komandat e objekteve ose shader-at.

Për të hapur **të gjithë projektin** (skenë + kod + assets) në një degë të re të sigurt nga një commit historik:

```text
vc branch-from abc1234 restore/old-version
```

Kjo komandon `git switch -c restore/old-version abc1234`. Kërkon një working tree të pastër, ruan versionet ekzistuese në degët e tjera, dhe mund të ndryshojë skedarët e kodit. **Mbyll editorin, bëj rebuild dhe hape përsëri** nëse `src/` ose `CMakeLists.txt` kanë ndryshuar. Asnjë branch nuk mbishkruhet.

## Degët e ekipit

```text
vc branches
vc branch feature/dritat
vc switch feature/dritat
```

`vc branch` krijon një degë pa kaluar te ajo; `vc switch` e hap. Ruaj dhe commit ndryshimet përpara `vc switch`.

Për server Git (GitHub/GitLab/Bitbucket ose server privat), përdor PowerShell, VS Code Source Control ose Git GUI. Këto komanda **nuk kryhen nga GameEngine**, për të mos bllokuar thread-in grafik dhe për të mos ruajtur kredenciale brenda aplikacionit:

```powershell
git remote add origin https://github.com/ORGANIZATION/REPOSITORY.git
git push -u origin HEAD
```

Për marrjen e versioneve të ekipit:

```powershell
git fetch origin
git pull --ff-only
```

Nëse ekipi krijon ndryshime konfliktuale, zgjidhi konfliktet në VS Code ose Git përpara se të përdorësh `vc snapshot`. Git nuk kombinon automatikisht modifikime konfliktuale të një file-i binar ose të njëjtës rresht në `main.scene`.

**Këshilla të sigurisë së të dhënave:** mos bëj `git reset --hard`, `git push --force` ose fshirje dege pa kuptuar ndikimin. Bëj commit në degën tënde para sinkronizimit. Mos ruaj fjalëkalime/API keys brenda projektit.

## Modeli i historikut

- **Undo / Redo:** ndryshime në memorie, me kufi historiku (për ndërveprim të shpejtë).
- **Git commits (`vc snapshot`):** pika të qëndrueshme kontrolli, që mbijetojnë pas mbylljes së programit.
- **Git branches:** eksperimente paralele për projektin ose anëtarë të ndryshëm të ekipit.
- **Git remote:** ndan commit-et me të tjerët; push/pull bëhen nga Git CLI ose VS Code.

Tani nuk ka autosnapshot për çdo tast ose event dhe nuk ka merge/rebase UI brenda editorit.
