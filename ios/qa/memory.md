# Memory, leaks and long sessions

Branch `team/memory`. Tools and how to rerun everything: [tools/README.md](tools/README.md).

## How it was tested

- **Linux GL:** the Linux desktop client (`build/linux64`, Release) under Xvfb, drawing OpenGL ES 3.2
  with Mesa llvmpipe. llvmpipe keeps GL textures and buffers in the process's own heap, so RSS counts
  them. That is close to the phone, where the GPU shares RAM and ANGLE/Metal's textures count against
  the app's footprint. Resolution 640x480, OpenAL null driver, retail content.
- **Tours:** one process opens every stock map back to back: 46 DM, 25 CTF, 12 BR, 12 DOM, 13 ONS,
  11 AS, and the 12 maps of Default.ini's Invasion list. Each map gets 30 s of play with 8 bots
  (`?QuickStart=1`, see below), then `mem`, a garbage collection, and `mem` again. Between modes the
  tour goes to `Entry`, then `FLUSH` and a garbage collection, as a baseline. `mem` is RSS, VmHWM
  (peak), the malloc heap in use, and object counts.
- **ASan/LSan:** the same client built with `-fsanitize=address` (`tools/build_asan.sh`). Release builds
  already allocate through `FMallocAnsi`, which is plain `malloc`, so LSan sees every allocation with
  no rerouting. A 7-mode tour ran, then all 131 maps, with the leak report at exit.
- **Long session:** DM-Deck17 with 12 bots, `slomo 3`, and no time or score limit, for 100 real minutes
  (about 4.5 hours of game time). `mem` ran every 2 minutes, with a collection every 20. It ran before and after the decal fix, plus a 40-minute run under heaptrack before and after, and 30 minutes under ASan.
- **Code reading:** the iOS-only code, which Linux can't run.

Note on the first tours: a standalone match waits for the player's Fire before it starts, and the bots
join only then. The first two all-maps tours (the before/after comparison of the Karma fix) therefore
ran each level with no bots. Both ran under the same conditions, so the comparison holds. The tours
with bots (`?QuickStart=1`) are the absolute numbers below.

## Bugs found and fixed

| # | Bug | Where | Effect | Found by | Fix tested |
|---|---|---|---|---|---|
| 1 | Karma's batch context leaks about 1 MB every level | `Engine/Src/KarmaSupport.cpp` | KBridgeCreate allocated Karma's original batch buffers. The Bullet-based toolkit (`metoolkit-karma`) never uses them, and its `McdBatchContextReset` zeroes the context, so the buffers were dropped. The context itself was never freed. Measured: **+0.86 MB per map change** (linear fit over 131 maps). By the end of the tour the process held 115 MB more than after the fix. | LSan (7.5 MB at exit over 7 levels), then the tours | Linux ASan: 8.9 KB at exit over 7 levels, 77 KB over 131; tour heap flat |
| 2 | `UNameProperty::ImportText` returns a pointer into its own dead stack frame, and its unbounded `appStrcpy` into a 1024-char local can overrun it | `Core/Src/UnProp.cpp` | Struct and config parsing (the input bindings at start, every `LoadConfig`) went on reading freed stack. clang defines `__GNUC__`, so the phone runs this path. | ASan, stack-use-after-return at start | Linux ASan, clean over all maps |
| 3 | A sorted static mesh section's index buffer goes out of scope before the draw that reads it | `Engine/Src/UnRenderStaticMesh.cpp` | The GL renderer's deferred beams call `GetSize`/`GetContents` on it at `DrawPrimitive`. It only worked while the stack slot was left alone. | ASan, stack-use-after-scope | Linux ASan, clean over all maps |
| 4 | Expired decals on static meshes and BSP surfaces out of view are never freed until the level ends | `Engine/Src/UnLevTic.cpp` | A decal leaves a surface's list only when that surface is drawn again after the decal expired. Blood and scorch marks on surfaces out of view piled up with their clipped triangles: **about 7 MB per hour of game** on DM-Deck17 with 12 bots, the main growth of a long match. Now a sweep every 10 s of game time removes the expired ones, as the draw would. | Long session + heaptrack | Linux heaptrack, same 40-minute session: decal memory held at the end went from ~9 MB to 0. ASan: 1.5 h of game, clean |
| 5 | Nothing answers iOS's memory warning | `SDLLaunch/Src/SDLLaunchIOS.cpp` | There was no `SDL_EVENT_LOW_MEMORY` handling anywhere: no flush, and no log line before jetsam ends the app. Now the next frame runs a garbage collection (at most once in 10 s) and logs the footprint before and after, plus `os_proc_available_memory`. The 5 s frame-rate line also logs the footprint and the memory left. | Code reading | **Untested**: not compiled (no Mac) |

## Numbers

All in MB, Linux GL (llvmpipe, DXT supported), after all fixes unless marked.

**Per map change (what stays behind):**

| | Before fixes | After |
|---|---|---|
| Heap growth per map change, 131 maps back to back (linear fit, same map list and conditions) | **+0.86 MB** (Karma) | ~0 |
| Extra heap held by the 131st map, compared with the same map after the fix | +115 | 0 |
| Menu baseline (Entry, FLUSH, GC), 6 cycles of one map per mode (no bots) | - | 209.9, 209.5, 210.7: flat |
| Menu baseline at the start → after DM → ... → after AS → after INV (with bots) | - | 132 → 184 → 192 → 198 → 199 → 220 → 262 → 206 (heap) |

The baseline rises with the modes because the first map of each mode loads the mode's code packages,
vehicles and their sounds. They stay loaded, and they drop again when the next mode's level replaces
them (INV after AS: -56 MB). It doesn't keep climbing with the number of maps played.

**Per mode (with bots, 8 bots, 30 s of play):**

| Mode | Maps | RSS in play, median / max | RSS after GC, median / max |
|---|---|---|---|
| DM | 46 | 513 / 562 | 452 / 530 |
| CTF | 25 | 598 / 667 | 514 / 639 |
| BR | 12 | 574 / 675 | 490 / 645 |
| DOM | 12 | 534 / 568 | 465 / 492 |
| ONS | 13 | 688 / 755 | 604 / 700 |
| AS | 11 | 746 / 796 | 678 / 729 |
| INV | 12 | 585 / 607 | 483 / 545 |

The peak (VmHWM) of the whole 131-map session was 795 MB, at a map change. Loading a map holds the old
level until the new one is in, then collects.

**Long session** (DM-Deck17, 12 bots, slomo 3, about 4.5 hours of game time). This is heap after a
collection, in MB. One interval is 10 collections apart, about an hour of game:

| | hour 0 | 1 | 2 | 3 | 4 |
|---|---|---|---|---|---|
| Before the decal fix | 372 | 404 (+32) | 413 (+9) | 424 (+11) | 432 (+8) |
| After | 407 | 457 (+51) | 469 (+12) | 476 (+7) | 479 (+3) |

The first hour is warm-up: every bot character, weapon, effect and announcer line gets loaded once.
The two runs start apart because the bots pick different characters each run. After the fix the
growth tapers off, at about 3 MB per game hour by hour 4. Before it, it held at 8 to 11 MB per hour.
Without a collection, RSS in play runs 5 to 15 MB above these numbers (garbage: destroyed actors and
names, freed at the next map change or memory warning). The program and resource counts of the GL
device (GLSTATS) are flat after warm-up: 90 programs, about 1050 resources.

**Closest to the iPhone's limits:** AS-RobotFactory, AS-BP2-Jumpship, AS-BP2-Outback, ONS-Urban,
AS-MotherShip, AS-Glacier, ONS-IslandHop (700 to 730 MB after GC, 750 to 800 MB in play). That is with
DXT on the GPU. Without it, the same maps measure 1.2 to 1.4 GB after GC (no-bot runs), with a peak of
1.75 GB. Then only a 6 GB+ iPhone with the increased-memory-limit entitlement has room.

## Found, not fixed

- **Textures without BC (DXT) on the GPU double the memory.** `OpenGLDrv` decompresses every DXT
  texture to RGBA8 when the GL lacks S3TC (`OpenGLResource.cpp`, squish). That is 8x for DXT1 and 4x
  for DXT3/5. Whether the phone's ANGLE on Metal offers BC is the first thing to read off a phone log:
  the line `OpenGLDrv: DXT1 x, DXT3/5 y`. Metal exposes BC only on some Apple GPUs, so phones may well
  take this path. Measured with S3TC hidden from Mesa (`NODXT=1`), RSS after GC:

  | Map (no bots) | DXT on the GPU | No DXT (RGBA8) | No DXT, one mip down |
  |---|---|---|---|
  | AS-BP2-Jumpship | 736 | 1334 | 608 |
  | AS-RobotFactory | 741 | 1317 | 624 |
  | AS-Glacier | 688 | 1169 | 632 |
  | AS-MotherShip | 683 | 1216 | 660 |
  | ONS-Urban | 670 | 1398 | 665 |
  | ONS-IslandHop | 637 | 1228 | 619 |
  | ONS-Torlan | 553 | 1066 | 538 |
  | CTF-Face3 | 515 | 1059 | 483 |
  | DM-Deck17 | 439 | 949 | 469 |
  | DM-Rankin | 404 | 791 | 410 |
  | Peak (VmHWM) of the 10-map run | - | 1751 | 766 |

  One lever, if the phone has no BC: this port always uploads the top mip (`UTexture::DefaultLOD` is
  hard-wired to the highest detail; `NormalLOD - 4`, clamped). An experiment (not committed) started
  one mip lower for everything but the interface textures. It **halved** the memory on the
  DXT-less path: AS-BP2-Jumpship 1334 → 608 MB, peak 1751 → 766 MB, DM-Rankin 791 → 410 MB. It's a
  quality trade-off for the owner to decide, perhaps only when BC is missing, or on devices with
  less RAM. The patch: in `DefaultLOD`, after `LOD = NormalLOD - 4;`, add
  `if( LODSet != LODSET_Interface ) LOD += 5;`. That is the value tested. +1 changed almost nothing (4 to 6%), because the result is clamped to the texture's MinLOD. Check the picture on a phone before picking the value.
- **Garbage is collected only at a map change.** UE2 runs no collection during a match, so what dies
  in a match waits for the next map change: destroyed actors' objects, the unique name each spawned
  actor gets (DM-Deck17 with 12 bots: about 600 new names a game minute, freed by the collection), and level
  leftovers. A collection mid-game freed 15 to 40 MB on busy maps. The memory-warning handler (fix 5)
  now collects when iOS asks.
- **Long session:** see Numbers. The decal growth is fixed (#4). What remains is about 3 MB per game hour by hour 4, still falling, that a collection doesn't free. It isn't attributed: heaptrack shows no other single source that grows.
- **iOS, from code reading** (details in the table below):
  - There is no `@autoreleasepool` on a few Objective-C entry points that run per photo or once:
    `IOSPhotos_FreezeShown`, `IOSPhotos_SetBatch`, `IOSCamera_ShowOptions`, `IOSPhotos_Init`,
    `IOSTouch_SetHudOpacityFromGame` and `IOSTouch_CheatIconPixels`. The game thread's outer pool never
    drains, so each call leaks a few KB.
  - The ANGLE shader blob cache in `Library/Caches/ANGLE` (`IOSAngle.cpp`, `CacheSet`) has no size cap.
    It costs disk, not memory.
  - `MessagesShifted` (`SDLTouchIOS.cpp`) keeps `UClass*` across levels. That is a stale-pointer
    correctness risk, not a leak.

## Only a real phone can check

- Does ANGLE on Metal report DXT? Read the `OpenGLDrv: DXT1 ..` log line. That decides between the
  Linux GL numbers and the no-DXT numbers above.
- The real footprint: the new 5 s line `iOS: .. footprint N MB, M MB left`, over a tour of the AS and
  ONS maps. Check whether the memory warning fires and what the collection frees.
- Whether jetsam kills the app on the largest maps (AS-BP2-Jumpship, AS-RobotFactory, ONS-Urban) on a
  4 GB and a 6 GB iPhone. The app's limit is roughly half to two thirds of RAM, more with the
  increased-memory-limit entitlement.
- Metal's own per-texture overhead and the ANGLE pipeline cache, which Mesa doesn't model.
- The iOS-only caches: the icon cache is bounded (64 icons, about 4 MB at most); photo capture is
  bounded by `IOSCAPTURE_BUDGET_IMAGES`.

## Per map

RSS in MB. Linux GL (llvmpipe). "Before → after" is RSS after GC on the two no-bot tours, the Karma
fix's effect, which grows with the number of maps played before. "With bots" is the QuickStart tour
after all fixes. Every map also passed the ASan tour (4 bots, 10 s) with no error.

| Mode | Map | Result | Tested | With bots: RSS in play | With bots: RSS after GC | With bots: heap after GC | No bots, RSS after GC: before fix → after | Notes |
|---|---|---|---|---|---|---|---|---|
| DM | DM-1on1-Albatross | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 416 | 406 | 326 | 386 → 369 |  |
| DM | DM-1on1-Crash | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 465 | 426 | 327 | 392 → 378 |  |
| DM | DM-1on1-Desolation | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 520 | 487 | 384 | 436 → 427 |  |
| DM | DM-1on1-Idoma | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 515 | 402 | 291 | 355 → 354 |  |
| DM | DM-1on1-Irondust | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 497 | 473 | 365 | 427 → 418 |  |
| DM | DM-1on1-Mixer | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 509 | 474 | 361 | 436 → 427 |  |
| DM | DM-1on1-Roughinery | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 505 | 418 | 304 | 369 → 364 |  |
| DM | DM-1on1-Serpentine | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 464 | 411 | 301 | 371 → 360 |  |
| DM | DM-1on1-Spirit | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 482 | 430 | 320 | 381 → 371 |  |
| DM | DM-1on1-Squader | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 467 | 419 | 304 | 364 → 351 |  |
| DM | DM-1on1-Trite | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 464 | 411 | 299 | 378 → 372 |  |
| DM | DM-Antalus | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 476 | 431 | 321 | 405 → 387 |  |
| DM | DM-Asbestos | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 517 | 487 | 374 | 453 → 436 |  |
| DM | DM-BP2-Calandras | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 510 | 428 | 309 | 416 → 402 |  |
| DM | DM-BP2-GoopGod | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 506 | 479 | 364 | 443 → 423 |  |
| DM | DM-Compressed | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 520 | 471 | 349 | 428 → 415 |  |
| DM | DM-Corrugation | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 541 | 514 | 396 | 470 → 454 |  |
| DM | DM-Curse4 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 538 | 455 | 330 | 414 → 394 |  |
| DM | DM-DE-Grendelkeep | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 509 | 449 | 332 | 409 → 387 |  |
| DM | DM-DE-Ironic | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 501 | 451 | 334 | 421 → 403 |  |
| DM | DM-DE-Osiris2 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 524 | 451 | 331 | 410 → 396 |  |
| DM | DM-Deck17 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 550 | 530 | 419 | 485 → 439 | no DXT: 949 MB after GC; no DXT, one mip down: 469 MB |
| DM | DM-DesertIsle | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 546 | 453 | 327 | 424 → 402 |  |
| DM | DM-Flux2 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 517 | 466 | 351 | 431 → 411 |  |
| DM | DM-Gael | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 504 | 422 | 304 | 377 → 352 |  |
| DM | DM-Gestalt | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 497 | 450 | 325 | 403 → 382 |  |
| DM | DM-Goliath | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 517 | 465 | 357 | 424 → 409 |  |
| DM | DM-HyperBlast2 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 548 | 511 | 395 | 488 → 454 |  |
| DM | DM-Icetomb | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 542 | 421 | 305 | 403 → 380 |  |
| DM | DM-Inferno | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 507 | 473 | 362 | 453 → 412 |  |
| DM | DM-Injector | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 522 | 476 | 362 | 456 → 433 |  |
| DM | DM-Insidious | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 525 | 431 | 313 | 414 → 388 |  |
| DM | DM-IronDeity | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 525 | 466 | 353 | 449 → 433 |  |
| DM | DM-Junkyard | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 527 | 454 | 341 | 450 → 423 |  |
| DM | DM-Leviathan | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 494 | 428 | 314 | 388 → 365 |  |
| DM | DM-Metallurgy | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 499 | 463 | 353 | 435 → 406 |  |
| DM | DM-Morpheus3 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 526 | 475 | 358 | 463 → 430 |  |
| DM | DM-Oceanic | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 526 | 481 | 362 | 442 → 409 |  |
| DM | DM-Phobos2 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 562 | 503 | 390 | 499 → 456 |  |
| DM | DM-Plunge | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 550 | 489 | 367 | 472 → 436 |  |
| DM | DM-Rankin | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 527 | 449 | 328 | 435 → 404 | no DXT: 791 MB after GC; no DXT, one mip down: 410 MB |
| DM | DM-Rrajigar | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 511 | 450 | 331 | 419 → 395 |  |
| DM | DM-Rustatorium | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 505 | 465 | 348 | 459 → 419 |  |
| DM | DM-Sulphur | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 514 | 448 | 335 | 426 → 395 |  |
| DM | DM-TokaraForest | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 492 | 441 | 329 | 438 → 410 |  |
| DM | DM-TrainingDay | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 489 | 436 | 316 | 410 → 374 |  |
| CTF | CTF-1on1-Joust | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 443 | 400 | 311 | 384 → 343 |  |
| CTF | CTF-AbsoluteZero | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 628 | 584 | 482 | 573 → 539 |  |
| CTF | CTF-Avaris | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 646 | 575 | 465 | 570 → 539 |  |
| CTF | CTF-BP2-Concentrate | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 627 | 503 | 384 | 476 → 429 |  |
| CTF | CTF-BP2-Pistola | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 565 | 514 | 400 | 503 → 463 |  |
| CTF | CTF-BridgeOfFate | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 600 | 524 | 400 | 525 → 487 |  |
| CTF | CTF-Chrome | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 586 | 501 | 376 | 482 → 446 |  |
| CTF | CTF-Citadel | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 556 | 473 | 350 | 453 → 422 |  |
| CTF | CTF-Colossus | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 539 | 483 | 367 | 487 → 453 |  |
| CTF | CTF-DE-ElecFields | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 572 | 485 | 361 | 476 → 439 |  |
| CTF | CTF-December | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 626 | 582 | 475 | 586 → 538 |  |
| CTF | CTF-DoubleDammage | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 667 | 639 | 524 | 656 → 614 |  |
| CTF | CTF-Face3 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 667 | 551 | 430 | 567 → 515 | no DXT: 1059 MB after GC; no DXT, one mip down: 483 MB |
| CTF | CTF-FaceClassic | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 603 | 482 | 356 | 480 → 431 |  |
| CTF | CTF-Geothermal | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 555 | 489 | 375 | 479 → 436 |  |
| CTF | CTF-Grassyknoll | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 598 | 534 | 415 | 532 → 490 |  |
| CTF | CTF-Grendelkeep | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 582 | 489 | 362 | 482 → 440 |  |
| CTF | CTF-January | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 610 | 580 | 458 | 582 → 535 |  |
| CTF | CTF-Lostfaith | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 614 | 505 | 380 | 511 → 461 |  |
| CTF | CTF-Magma | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 565 | 477 | 356 | 478 → 430 |  |
| CTF | CTF-Maul | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 540 | 454 | 336 | 450 → 405 |  |
| CTF | CTF-MoonDragon | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 597 | 560 | 452 | 570 → 526 |  |
| CTF | CTF-Orbital2 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 620 | 526 | 401 | 529 → 482 |  |
| CTF | CTF-Smote | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 606 | 524 | 397 | 523 → 471 |  |
| CTF | CTF-TwinTombs | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 591 | 522 | 392 | 525 → 472 |  |
| BR | BR-Anubis | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 525 | 477 | 382 | 491 → 436 |  |
| BR | BR-Bifrost | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 567 | 518 | 409 | 527 → 476 |  |
| BR | BR-BridgeOfFate | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 586 | 507 | 394 | 518 → 471 |  |
| BR | BR-Canyon | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 553 | 470 | 348 | 484 → 424 |  |
| BR | BR-Colossus | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 546 | 492 | 381 | 507 → 457 |  |
| BR | BR-DE-ElecFields | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 581 | 485 | 365 | 494 → 435 |  |
| BR | BR-Disclosure | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 625 | 564 | 460 | 577 → 512 |  |
| BR | BR-IceFields | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 586 | 487 | 363 | 492 → 433 |  |
| BR | BR-Serenity | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 538 | 477 | 361 | 499 → 442 |  |
| BR | BR-Skyline | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 528 | 477 | 367 | 486 → 429 |  |
| BR | BR-Slaughterhouse | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 675 | 645 | 532 | 686 → 602 |  |
| BR | BR-TwinTombs | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 667 | 515 | 389 | 529 → 465 |  |
| DOM | DOM-Access | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 489 | 456 | 368 | 477 → 414 |  |
| DOM | DOM-Aswan | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 535 | 463 | 358 | 482 → 419 |  |
| DOM | DOM-Atlantis | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 509 | 425 | 318 | 447 → 381 |  |
| DOM | DOM-Conduit | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 490 | 446 | 337 | 468 → 408 |  |
| DOM | DOM-Core | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 514 | 478 | 372 | 484 → 420 |  |
| DOM | DOM-Junkyard | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 553 | 492 | 376 | 517 → 448 |  |
| DOM | DOM-OutRigger | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 550 | 487 | 376 | 495 → 432 |  |
| DOM | DOM-Renascent | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 537 | 453 | 330 | 464 → 400 |  |
| DOM | DOM-Ruination | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 533 | 468 | 357 | 492 → 424 |  |
| DOM | DOM-ScorchedEarth | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 568 | 466 | 354 | 462 → 401 |  |
| DOM | DOM-SepukkuGorge | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 533 | 462 | 350 | 480 → 407 |  |
| DOM | DOM-Suntemple | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 536 | 474 | 363 | 494 → 427 |  |
| ONS | ONS-Adara | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 617 | 602 | 527 | 642 → 546 |  |
| ONS | ONS-ArcticStronghold | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 664 | 617 | 511 | 652 → 565 |  |
| ONS | ONS-Crossfire | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 686 | 576 | 466 | 618 → 550 |  |
| ONS | ONS-Dawn | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 657 | 579 | 467 | 623 → 546 |  |
| ONS | ONS-Dria | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 664 | 604 | 492 | 655 → 576 |  |
| ONS | ONS-FrostBite | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 667 | 593 | 479 | 633 → 558 |  |
| ONS | ONS-IslandHop | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 726 | 679 | 563 | 722 → 637 | no DXT: 1228 MB after GC; no DXT, one mip down: 619 MB |
| ONS | ONS-Primeval | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 727 | 631 | 509 | 654 → 582 |  |
| ONS | ONS-RedPlanet | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 693 | 567 | 456 | 622 → 549 |  |
| ONS | ONS-Severance | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 688 | 621 | 513 | 657 → 576 |  |
| ONS | ONS-Torlan | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 692 | 593 | 471 | 630 → 553 | no DXT: 1066 MB after GC; no DXT, one mip down: 538 MB |
| ONS | ONS-Tricky | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 693 | 624 | 500 | 688 → 618 |  |
| ONS | ONS-Urban | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 755 | 700 | 562 | 748 → 670 | no DXT: 1398 MB after GC; no DXT, one mip down: 665 MB |
| AS | AS-BP2-Acatana | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 662 | 646 | 600 | 705 → 613 |  |
| AS | AS-BP2-Jumpship | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 770 | 727 | 624 | 831 → 736 | no DXT: 1334 MB after GC; no DXT, one mip down: 608 MB |
| AS | AS-BP2-Outback | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 796 | 720 | 619 | 795 → 716 |  |
| AS | AS-BP2-SubRosa | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 765 | 678 | 570 | 766 → 676 |  |
| AS | AS-BP2-Thrust | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 748 | 655 | 551 | 697 → 615 |  |
| AS | AS-Convoy | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 711 | 586 | 481 | 651 → 561 |  |
| AS | AS-FallenCity | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 713 | 653 | 550 | 702 → 620 |  |
| AS | AS-Glacier | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 740 | 694 | 595 | 783 → 688 | no DXT: 1169 MB after GC; no DXT, one mip down: 632 MB |
| AS | AS-Junkyard | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 734 | 603 | 492 | 693 → 605 |  |
| AS | AS-MotherShip | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 746 | 697 | 595 | 772 → 683 | no DXT: 1216 MB after GC; no DXT, one mip down: 660 MB |
| AS | AS-RobotFactory | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 762 | 729 | 621 | 823 → 741 | no DXT: 1317 MB after GC; no DXT, one mip down: 624 MB |
| INV | DM-Rrajigar | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 518 | 443 | 342 | 508 → 413 |  |
| INV | DM-Rankin | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 526 | 474 | 365 | 529 → 440 |  |
| INV | DM-Corrugation | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 601 | 534 | 428 | 581 → 487 |  |
| INV | DM-DE-Grendelkeep | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 589 | 470 | 353 | 518 → 438 |  |
| INV | DM-DE-Ironic | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 538 | 489 | 373 | 534 → 445 |  |
| INV | DM-DE-Osiris2 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 561 | 476 | 356 | 529 → 437 |  |
| INV | DM-Gestalt | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 539 | 466 | 348 | 523 → 433 |  |
| INV | DM-IronDeity | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 607 | 496 | 386 | 567 → 469 |  |
| INV | DM-Metallurgy | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 589 | 493 | 378 | 552 → 460 |  |
| INV | DM-Deck17 | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 595 | 545 | 438 | 570 → 499 |  |
| INV | DM-Antalus | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 592 | 476 | 354 | 537 → 452 |  |
| INV | DM-Asbestos | pass | Linux GL, 8 bots, 30 s; Linux ASan, no bots, 10 s | 580 | 528 | 416 | 580 → 490 |  |

## iOS-only code, read for leaks

| Item | Result | Tested | Notes |
|---|---|---|---|
| ARC on the Objective-C files | pass | code reading | `-fobjc-arc` on IOSTouch.m, IOSAudioSession.m, IOSPhotos.mm (SDLDrv/CMakeLists.txt) |
| Memory warning | bug, fixed (#5) | code reading | nothing handled `SDL_EVENT_LOW_MEMORY` |
| IOSTouch.m icon images (CGImage, CFData, colour space) | pass | code reading | released; `CFBridgingRelease` at the callers |
| Icon cache (SDLTouchIOS.cpp) | pass | code reading | emptied at 64 icons, about 4 MB at most |
| Views, layers, CADisplayLink, CMMotionManager | pass | code reading | built once; no observers or timers added repeatedly |
| IOSPhotos.mm / IOSCapture.cpp | pass | code reading | CGImage, data provider and image destination balanced; the save queue is bounded |
| SDLCameraIOS.cpp | pass | code reading | per-level arrays emptied; the flash light actor destroyed |
| Autorelease pools on the game thread | minor | code reading | the per-frame entry points have pools; six rare ones don't (above) |
| Taunt icon actors (SpinnyWeap) | minor | code reading | spawned and destroyed per frame while an icon is drawn; freed at the next collection |
| ANGLE context, FAuxRenderTarget, glGen* per frame | pass | code reading | none per frame; render targets flush their GL resource |
| ANGLE blob cache on disk | minor | code reading | no cap (disk only) |
| IpDrv `getifaddrs`, curl, AppleTrust CF objects | pass | code reading | paired frees |
