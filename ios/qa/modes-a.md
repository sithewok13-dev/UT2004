# QA: Deathmatch, Team DM, CTF, Bombing Run, Double Domination, bots, single-player ladder

Branch `team/modes-a`, from the build 12 iOS branch (`claude/adoring-davinci-ieg32j`, 12b5b03).
Everything here was run on Linux (x86-64, the same engine and script packages as the phone),
with the owner's retail content. No phone or simulator was used.

## How it was tested

- **Linux server** (`ios/qa/tools/mode_tour.py`): `ucc-bin server` with 8 bots per mode, every map
  of the mode in the map list, `?QuickStart=1` (a dedicated server with no human never leaves the
  countdown), time limit 2 min (DM, TDM, DOM) or 3 min (CTF, BR), game speed 2. Each match ends
  by itself, so the server goes to the next map through the normal end-of-match path
  (`RestartGame` → map list → `ServerTravel`), back to back, in one process. Bot and team scores
  are read over the server console (stdin `getall`) every 15 s; how the match ended comes from the
  local stats log. A match still running after 10 min (an overtime nobody scores in) is marked
  and the tour moves on with `servertravel`.
- **Linux GLES client** (`ios/qa/tools/render_tour.py`): one `ut2004-bin` process on Xvfb,
  OpenGL ES 3.2 through Mesa llvmpipe (the phone draws ES 3 through ANGLE), opens all 95 maps one
  after another from the console with 4 bots, spectating; a screenshot and the resident memory after
  each load. Screenshots were looked at by eye (kept out of the repo: retail content).
- **Single-player ladder**: the Linux client with a separate home folder, driven through the real
  menus with the keyboard (xdotool; the mouse does not reach an ungrabbed window under Xvfb).
  Matches won with the game's own `EnableCheats` + `WinMatch` (the ladder's result and save code
  runs as after a real win); `strace` on the running client for the profile writes.
- **Code reading** where noted.

Team scores in the tables are the last 15-second sample before the map changed, so a final
capture can be missing from them; "ended by" is the stats log's end-of-game reason.

Result key: **pass**, **bug** (with notes), **slow** (loads, bots fight, no crash, but the
objective was not reached within the 10 min wait, so the match ran into overtime; see "Bots and
objectives"), **not tested**.

## Summary

- No crash, assert or critical in any mode on any stock map: 46 DM, 25 CTF, 12 BR, 12 DOM maps on
  the server; all 95 again in one GLES client; TDM on 12 DM maps.
- Level change at match end worked on every map whose match ended, in map-list order, and each
  list wrapped around to its first map. DOM and TDM tours ran 12 maps back to back in one server
  process each; DM ran 46; the client opened 95 maps in one process.
- Memory in one client over 95 map changes: 442 MB after the first map, rising to ~695 MB by about
  the 25th map, then flat (±2 MB) for the remaining 70: no per-map growth seen in the client. The DM
  server (no rendering) went from 169 MB at about its 21st map to 180 MB at its 46th, in steps at a
  few map loads rather than every one (~0.45 MB per map on average); a fresh CTF server was at
  ~130 MB. Small, but worth the memory owner's look.
- Bugs fixed (see commits): the single-player profile and the ini files were not written atomically
  on Unix/iOS.
- Bugs found, not fixed: a listen server started on a different port than the last time it ran ends
  the game with an assert (retail script logic, see below); BR-IceFields bots never scored.

## Deathmatch (all 46 DM maps)

| Map | Result | How | Notes |
|---|---|---|---|
| DM-1on1-Albatross | pass | Linux server, Linux GLES client | top player score 9; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-1on1-Crash | pass | Linux server, Linux GLES client | top player score 9; ended by TimeLimit; GLES render ok, client RSS 694 MB |
| DM-1on1-Desolation | pass | Linux server, Linux GLES client | top player score 9; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-1on1-Idoma | pass | Linux server, Linux GLES client | top player score 9; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-1on1-Irondust | pass | Linux server, Linux GLES client | top player score 7; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-1on1-Mixer | pass | Linux server, Linux GLES client | top player score 7; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-1on1-Roughinery | pass | Linux server, Linux GLES client | top player score 8; ended by fraglimit; GLES render ok, client RSS 695 MB |
| DM-1on1-Serpentine | pass | Linux server, Linux GLES client | top player score 13; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-1on1-Spirit | pass | Linux server, Linux GLES client | top player score 10; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-1on1-Squader | pass | Linux server, Linux GLES client | top player score 11; ended by TimeLimit; GLES render ok, client RSS 694 MB |
| DM-1on1-Trite | pass | Linux server, Linux GLES client | top player score 10; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-Antalus | pass | Linux server, Linux GLES client | top player score 5; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-Asbestos | pass | Linux server, Linux GLES client | top player score 6; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-BP2-Calandras | pass | Linux server, Linux GLES client | top player score 9; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-BP2-GoopGod | pass | Linux server, Linux GLES client | top player score 8; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-Compressed | pass | Linux server, Linux GLES client | top player score 11; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-Corrugation | pass | Linux server, Linux GLES client | top player score 6; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-Curse4 | pass | Linux server, Linux GLES client | top player score 9; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-DE-Grendelkeep | pass | Linux server, Linux GLES client | top player score 7; ended by TimeLimit; GLES render ok, client RSS 694 MB |
| DM-DE-Ironic | pass | Linux server, Linux GLES client | top player score 10; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-DE-Osiris2 | pass | Linux server, Linux GLES client | top player score 6; ended by TimeLimit; GLES render ok, client RSS 694 MB |
| DM-Deck17 | pass | Linux server, Linux GLES client | top player score 5; ended by TimeLimit; GLES render ok, client RSS 697 MB |
| DM-DesertIsle | pass | Linux server, Linux GLES client | top player score 5; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-Flux2 | pass | Linux server, Linux GLES client | top player score 7; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-Gael | pass | Linux server, Linux GLES client | top player score 10; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-Gestalt | pass | Linux server, Linux GLES client | see note on the cyan floor panels under Bugs; top player score 6; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-Goliath | pass | Linux server, Linux GLES client | top player score 8; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-HyperBlast2 | pass | Linux server, Linux GLES client | top player score 6; ended by fraglimit; GLES render ok, client RSS 696 MB |
| DM-Icetomb | pass | Linux server, Linux GLES client | top player score 7; ended by fraglimit; GLES render ok, client RSS 695 MB |
| DM-Inferno | pass | Linux server, Linux GLES client | top player score 9; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-Injector | pass | Linux server, Linux GLES client | top player score 7; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-Insidious | pass | Linux server, Linux GLES client | top player score 10; ended by TimeLimit; GLES render ok, client RSS 697 MB |
| DM-IronDeity | pass | Linux server, Linux GLES client | top player score 6; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-Junkyard | pass | Linux server, Linux GLES client | top player score 6; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-Leviathan | pass | Linux server, Linux GLES client | top player score 9; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-Metallurgy | pass | Linux server, Linux GLES client | top player score 5; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-Morpheus3 | pass | Linux server, Linux GLES client | top player score 5; ended by fraglimit; GLES render ok, client RSS 696 MB |
| DM-Oceanic | pass | Linux server, Linux GLES client | top player score 10; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DM-Phobos2 | pass | Linux server, Linux GLES client | top player score 5; ended by TimeLimit; GLES render ok, client RSS 697 MB |
| DM-Plunge | pass | Linux server, Linux GLES client | top player score 5; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-Rankin | pass | Linux server, Linux GLES client | top player score 8; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-Rrajigar | pass | Linux server, Linux GLES client | top player score 9; ended by fraglimit; GLES render ok, client RSS 695 MB |
| DM-Rustatorium | pass | Linux server, Linux GLES client | top player score 8; ended by fraglimit; GLES render ok, client RSS 696 MB |
| DM-Sulphur | pass | Linux server, Linux GLES client | top player score 5; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-TokaraForest | pass | Linux server, Linux GLES client | top player score 4; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DM-TrainingDay | pass | Linux server, Linux GLES client | top player score 13; ended by TimeLimit; GLES render ok, client RSS 696 MB |

## Team Deathmatch (12 DM maps, the default TDM list plus others)

| Map | Result | How | Notes |
|---|---|---|---|
| DM-Rankin | pass | Linux server | top player score 5; team scores 16/12; ended by TimeLimit |
| DM-Rrajigar | pass | Linux server | top player score 8; team scores 15/19; ended by TimeLimit |
| DM-Corrugation | pass | Linux server | top player score 8; team scores 11/12; ended by TimeLimit |
| DM-DE-Grendelkeep | pass | Linux server | top player score 5; team scores 13/12; ended by TimeLimit |
| DM-DE-Ironic | pass | Linux server | top player score 8; team scores 21/20; ended by teamscorelimit |
| DM-DE-Osiris2 | pass | Linux server | top player score 8; team scores 14/11; ended by TimeLimit |
| DM-Deck17 | pass | Linux server | top player score 5; team scores 13/14; ended by TimeLimit |
| DM-Antalus | pass | Linux server | top player score 3; team scores 6/10; ended by TimeLimit |
| DM-1on1-Trite | pass | Linux server | top player score 8; team scores 17/21; ended by TimeLimit |
| DM-BP2-Calandras | pass | Linux server | top player score 9; team scores 17/16; ended by TimeLimit |
| DM-Gael | pass | Linux server | top player score 11; team scores 21/26; ended by TimeLimit |
| DM-Junkyard | pass | Linux server | top player score 5; team scores 11/5; ended by TimeLimit |

The other 34 DM maps were not run as TDM; they pass as DM above and TDM uses the same maps, bots and end-of-match path. No stock map is TDM-only.

## Capture the Flag (all 25 CTF maps)

| Map | Result | How | Notes |
|---|---|---|---|
| CTF-1on1-Joust | pass | Linux server, Linux GLES client | top player score 59; team scores 1/0; ended by TimeLimit; GLES render ok, client RSS 673 MB |
| CTF-AbsoluteZero | pass | Linux server, Linux GLES client | top player score 22; team scores 0/1; ended by teamscorelimit; GLES render ok, client RSS 677 MB |
| CTF-Avaris | pass | Linux server, Linux GLES client | top player score 24; team scores 0/1; ended by TimeLimit; GLES render ok, client RSS 676 MB |
| CTF-BP2-Concentrate | pass | Linux server, Linux GLES client | top player score 37; team scores 1/2; ended by teamscorelimit; GLES render ok, client RSS 676 MB |
| CTF-BP2-Pistola | pass | Linux server, Linux GLES client | top player score 28; team scores 0/1; ended by teamscorelimit; GLES render ok, client RSS 676 MB |
| CTF-BridgeOfFate | pass | Linux server, Linux GLES client | top player score 18; team scores 0/1; ended by TimeLimit; GLES render ok, client RSS 675 MB |
| CTF-Chrome | pass | Linux server, Linux GLES client | top player score 38; team scores 1/0; ended by teamscorelimit; GLES render ok, client RSS 676 MB |
| CTF-Citadel | pass | Linux server, Linux GLES client | top player score 30; team scores 0/2; ended by TimeLimit; GLES render ok, client RSS 676 MB |
| CTF-Colossus | pass | Linux server, Linux GLES client | top player score 15; team scores 1/0; ended by TimeLimit; GLES render ok, client RSS 675 MB |
| CTF-DE-ElecFields | pass | Linux server, Linux GLES client | top player score 13; team scores 1/0; ended by teamscorelimit; GLES render ok, client RSS 676 MB |
| CTF-December | pass | Linux server, Linux GLES client | top player score 16; team scores 1/0; ended by TimeLimit; GLES render ok, client RSS 678 MB |
| CTF-DoubleDammage | slow | Linux server, Linux GLES client | top player score 19; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 680 MB |
| CTF-Face3 | pass | Linux server, Linux GLES client | top player score 18; team scores 0/1; ended by teamscorelimit; GLES render ok, client RSS 695 MB |
| CTF-FaceClassic | pass | Linux server, Linux GLES client | top player score 28; team scores 0/1; ended by teamscorelimit; GLES render ok, client RSS 694 MB |
| CTF-Geothermal | pass | Linux server, Linux GLES client | top player score 27; team scores 0/1; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| CTF-Grassyknoll | slow | Linux server, Linux GLES client | top player score 33; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 695 MB |
| CTF-Grendelkeep | pass | Linux server, Linux GLES client | top player score 23; team scores 1/0; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| CTF-January | slow | Linux server, Linux GLES client | top player score 29; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 696 MB |
| CTF-Lostfaith | pass | Linux server, Linux GLES client | top player score 25; team scores 0/1; ended by teamscorelimit; GLES render ok, client RSS 696 MB |
| CTF-Magma | slow | Linux server, Linux GLES client | top player score 50; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 695 MB |
| CTF-Maul | pass | Linux server, Linux GLES client | top player score 29; team scores 0/1; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| CTF-MoonDragon | slow | Linux server, Linux GLES client | top player score 15; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 696 MB |
| CTF-Orbital2 | slow | Linux server, Linux GLES client | top player score 27; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 695 MB |
| CTF-Smote | pass | Linux server, Linux GLES client | top player score 15; team scores 1/0; ended by teamscorelimit; GLES render ok, client RSS 695 MB |
| CTF-TwinTombs | pass | Linux server, Linux GLES client | top player score 29; team scores 1/0; ended by TimeLimit; GLES render ok, client RSS 696 MB |

## Bombing Run (all 12 BR maps)

| Map | Result | How | Notes |
|---|---|---|---|
| BR-Anubis | pass | Linux server, Linux GLES client | top player score 19; team scores 0/7; ended by teamscorelimit; GLES render ok, client RSS 442 MB |
| BR-Bifrost | slow | Linux server, Linux GLES client | top player score 43; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 510 MB |
| BR-BridgeOfFate | slow | Linux server, Linux GLES client | top player score 45; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 538 MB |
| BR-Canyon | pass | Linux server, Linux GLES client | top player score 25; team scores 7/0; ended by teamscorelimit; GLES render ok, client RSS 539 MB |
| BR-Colossus | slow | Linux server, Linux GLES client | top player score 30; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 538 MB |
| BR-DE-ElecFields | pass | Linux server, Linux GLES client | top player score 28; team scores 0/7; ended by teamscorelimit; GLES render ok, client RSS 538 MB |
| BR-Disclosure | pass | Linux server, Linux GLES client | top player score 12; team scores 7/0; ended by TimeLimit; GLES render ok, client RSS 548 MB |
| BR-IceFields | slow | Linux server, Linux GLES client | top player score 42; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 558 MB |
| BR-Serenity | slow | Linux server, Linux GLES client | top player score 36; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 559 MB |
| BR-Skyline | slow | Linux server, Linux GLES client | top player score 19; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 559 MB |
| BR-Slaughterhouse | slow | Linux server, Linux GLES client | top player score 45; 0-0 into overtime, no score in 10 min (moved on with servertravel); team scores 0/0; GLES render ok, client RSS 652 MB |
| BR-TwinTombs | pass | Linux server, Linux GLES client | top player score 34; team scores 0/7; ended by teamscorelimit; GLES render ok, client RSS 673 MB |

## Double Domination (all 12 DOM maps)

| Map | Result | How | Notes |
|---|---|---|---|
| DOM-Access | pass | Linux server, Linux GLES client | top player score 12; team scores 1/0; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DOM-Aswan | pass | Linux server, Linux GLES client | top player score 27; team scores 1/0; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DOM-Atlantis | pass | Linux server, Linux GLES client | top player score 9; team scores 1/0; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DOM-Conduit | pass | Linux server, Linux GLES client | top player score 22; team scores 0/2; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DOM-Core | pass | Linux server, Linux GLES client | top player score 11; team scores 1/0; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DOM-Junkyard | pass | Linux server, Linux GLES client | top player score 11; team scores 2/0; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DOM-OutRigger | pass | Linux server, Linux GLES client | top player score 6; team scores 0/1; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DOM-Renascent | pass | Linux server, Linux GLES client | top player score 19; team scores 1/2; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DOM-Ruination | pass | Linux server, Linux GLES client | top player score 9; team scores 0/1; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DOM-ScorchedEarth | pass | Linux server, Linux GLES client | top player score 17; team scores 0/1; ended by TimeLimit; GLES render ok, client RSS 696 MB |
| DOM-SepukkuGorge | pass | Linux server, Linux GLES client | top player score 16; team scores 0/2; ended by TimeLimit; GLES render ok, client RSS 695 MB |
| DOM-Suntemple | pass | Linux server, Linux GLES client | top player score 17; team scores 0/2; ended by TimeLimit; GLES render ok, client RSS 695 MB |


## Single-player ladder and profile

| Item | Result | How | Notes |
|---|---|---|---|
| Create profile | pass | Linux GLES client, menus | Single Player → Create New → Create wrote `Saves/SP_Jakob.uvx`, the tournament intro played, the Qualification ladder came up (balance 250). |
| Tutorial rung | pass | Linux GLES client | DM tutorial (TUT-DM) played through and returned to the ladder; the profile was saved afterwards. |
| Ladder match, won (One on One, DM-1on1-Idoma) | pass | Linux GLES client, `JumpMatch 1` + `WinMatch` | Results page, prize 150, back to the ladder with the next rung selected. |
| Ladder match through PLAY (Cut-throat DM, DM-1on1-Spirit) | pass | Linux GLES client, PLAY button, `WinMatch` after 1.5 min | Entry fee 75 taken, prize 250; balance 400 → 575. Bots joined and moved; they had 0 kills in the 1.5 min (both chased the god-mode player). |
| Profile saved atomically | pass (after fix) | strace on the running client | Each save is `Saves/Save.tmp` written, fsync, `rename()` onto `SP_Jakob.uvx` (commit "save the single-player profile with rename"). Before the fix it was copy-into-the-old-file-then-delete. |
| Profile reload after quitting the game | pass | Linux GLES client restarted | Profile list shows Jakob; details read from disk: 2 matches, 2 wins, balance 575, game time 2 min. (The LOAD button itself could not be reached with the keyboard; the details pane loads the same file.) |
| Draft team (hire teammates) | not tested | — | The team page needs drag and drop / pointer input, which Xvfb did not deliver. Code reading: hiring only changes the profile in memory; it is written by the same SavePackage path (on match start in `StartNewMatch`, after each match). |
| Team ladder matches (TDM/CTF/BR/DOM rungs) | not tested on the ladder | — | Need a drafted team. The same maps and game types pass in the server and client tours above. |
| Challenge matches | not tested | code reading | The "Challenges" box appears on the results page. A challenge starts through `StartNewMatch` (which saves the profile first) with `bIsChallenge`; its result goes through `RegisterGame` like a ladder match, so it uses the fixed save path. |
| iOS cheat menu in the ladder | pass (code reading) | SDLTouchIOS.cpp `CheatRefusal` | Refuses cheats while a profile is loaded, as the PC game locks bonus characters for cheaters. |
| Instant Action (standalone) map change at match end | pass | Linux GLES client, DM-Rankin, 1 min | A different map was up at 150 s, standalone game as on the phone. |

## Bots and objectives

Bots joined, moved and scored frags on every map in every mode (top player score per map is in
the tables). Objectives:

- **DOM**: points were scored on all 12 maps within 2 min.
- **CTF**: flags captured on 19 of 25 maps within the wait. The 6 maps marked **slow** reached overtime at 0–0 and saw no capture in the 10 min
  wait. A control run at normal game speed (1.0 instead of 2.0, 10 bots) on CTF-Magma, which was
  0–0 at speed 2, had a capture after about 2 min and ended 3–0; so speed 2 was what hurt there, and
  the other slow maps are most likely the same. The slow maps were not re-run at normal speed,
  except the two named here. CTF-Maul was 0–0 for 6 min in that control run
  although it had a capture in the main tour.
- **BR**: goals on 5 of 12 maps (Anubis, Canyon, DE-ElecFields, Disclosure, TwinTombs; on
  TwinTombs watched in the client too: red carried the ball in within 40 s), often only after
  4–5 min. The 7 slow BR maps are the big ones. At normal speed BR-Canyon scored after 2 min. **BR-IceFields never had a goal**: 0–0 for 10 min at speed 2 and
  again for 14 min at normal speed with 10 bots, while the bots fought the whole time. I can't tell
  whether the retail PC game behaves the same without a PC to compare; worth a look on the phone
  or a PC.

## Bugs

Fixed on this branch:

1. **Single-player profile not saved atomically** (commit fa124eb). `SavePackage` writes
   `Saves/Save.tmp` and then moves it over the profile; on Unix (so iOS and Android) `Move` was
   copy-then-delete, so a kill during the copy left a cut-off profile. Now `rename()` after an
   fsync; also a write error in the last buffer now fails the save before the old file is replaced.
2. **Ini files rewritten in place** (commit 68910b8). `UT2004.ini`/`User.ini` were truncated and
   written; now written to `<ini>.tmp` and renamed (non-Windows builds), and a write error on close
   is reported instead of success.

Found, not fixed:

3. **Listen server ends the game on a port change (PORTSWAP assert).** `IpDrv.UdpGamespyQuery`
   (retail script, spawned by `ServerActors=IpDrv.MasterServerUplink` on listen servers too)
   saves the query port it bound (game port + 10) in the ini, and asserts when a later start binds
   a different one (`bRestartServerOnPortSwap=True`, meant to restart dedicated servers). Reproduced
   on the Linux client: host with `?Listen` (saves 7787), then host with `?Listen?Port=7790` →
   "PORTSWAP detected" and `Critical: ... Assertion failed, line 58`. On the phone that is a crash
   whenever the query port differs from last time (the game port changed, or 7787 is taken so the
   next free port is used). Hosting, leaving and hosting again in one session on the same port is
   fine (checked). Fix options: `bRestartServerOnPortSwap=False` in the iOS default ini (no script
   change, keeps the packages identical to retail), or clear `OldQueryPortNumber` at start. Left to
   the network/hosting owner.
4. **BR-IceFields: bots never score** (above). Not known to be port-specific.

Notes, not bugs:

- DM-Gestalt: the glowing cyan floor panels have hard stair-stepped edges in the GLES client.
  Probably the map's low-resolution mask as designed; compare with a PC or the phone.
- Every GLES screenshot looked plausible (lighting, fog, sky, water, HUD); no missing textures or
  black surfaces seen on any of the 95 maps at 640×480 on llvmpipe.
- Mapvote (xVoting) was not tested: it needs human voters. Back-to-back map changes were tested
  through the end-of-match path, `servertravel` on the server console and `open` in the client.

## What only a real phone can check

- The ANGLE/Metal renderer on each map (these screenshots are Mesa GLES), and frame rate.
- Memory on the device over many map changes (jetsam limits), against the ~695 MB plateau the
  Linux client showed.
- A kill during a profile save (swipe the app away right after a ladder match ends) now keeps the
  old or the new profile, never a cut-off one; check the profile still loads afterwards.
- Drafting the team, team ladder rungs and challenge matches with touch (the menus need pointer
  input, which the Linux rig could not give).
- Hosting a listen server from the phone twice with different settings (the PORTSWAP assert).
