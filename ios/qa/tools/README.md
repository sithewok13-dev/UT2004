# Linux memory and map-tour rig

Drives the Linux desktop client through a script, for measuring memory across map changes
and long sessions. Everything runs headless under Xvfb with Mesa llvmpipe (OpenGL ES 3.2),
where GL textures and buffers live in the process's own heap, much as the phone's unified
memory counts them against the app.

## Pieces

| File | What it does |
|---|---|
| `SDLDrv/Src/SDLAutoTestLinux.cpp` | The Linux Autotest: `UT2004_AUTOTEST=<script>` runs the script on the game thread, a line a frame. Commands: `wait <s>`, `cmd <console command>`, `waitmap <map> [s]`, `mem <label>`, `gc`, `state`, `quit` (see the file's header). |
| `make_tour.py` | Writes a tour script: every map of the chosen modes back to back (DM, CTF, BR, DOM, ONS, AS, INV for Default.ini's Invasion list), per map `open`, wait for the level, play N seconds with bots, `mem`, `gc`, `mem`; the menu level `Entry` between modes as the baseline. |
| `run_tour.sh` | Runs `build/linux64/System/ut2004-bin` on a script under Xvfb (starts one on `:9` if no X answers), OpenAL's null driver, copies `UT2004.log` out. `NODXT=1` hides S3TC from Mesa, so every DXT texture is decompressed to RGBA as on a GPU without BC formats. |
| `mem_report.py` | The `AUTOTEST MEM` lines of a log as a table, the baselines' growth, and the biggest maps. `--csv` for a spreadsheet. |
| `build_asan.sh` | The client with AddressSanitizer + LeakSanitizer in `build/linux64-asan`. Release builds already allocate through `FMallocAnsi` (plain `malloc`), so LSan sees each allocation. |

## Use

```sh
cmake --preset linux64 && cmake --build --preset linux64-release
# content: the retail Maps/, Textures/, Sounds/, StaticMeshes/, Animations/, Music/ next to ~/.ut2004/System
python3 ios/qa/tools/make_tour.py --play 30 --bots 8 > tour.txt          # all modes
python3 ios/qa/tools/make_tour.py --modes CTF --maps CTF-Face3 --play 5 --repeat 20 > loop.txt
ios/qa/tools/run_tour.sh tour.txt out.log 14400
python3 ios/qa/tools/mem_report.py out.log
```

`mem` reports (KB): `rss` and `hwm` (VmRSS, VmHWM), `heap` (malloc in use, mallinfo2), `mmap`
(malloc's large blocks), and counts of objects, packages, levels, actors, textures, materials,
static meshes, sounds and names. `gc` is a garbage collection then `malloc_trim(0)`, so the
`rss` after it is what the process still holds (glibc keeps freed memory otherwise).

An ASan run: `ios/qa/tools/build_asan.sh`, then `run_tour.sh tour.txt out.log 14400 build/linux64-asan/System`
with `ASAN_OPTIONS=detect_leaks=1:log_path=/tmp/asan`; the leak report comes at exit.
A game-mode script needs no `mem` lines: `cmd`, `waitmap`, `wait` and `state` are enough to
drive a game.
