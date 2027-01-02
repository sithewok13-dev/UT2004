# QA: Onslaught, Assault, Invasion, Mutant, LAN (modes-b)

Branch team/modes-b, from the build 12 branch. Tested on Linux x86-64 only; no simulator or phone
was available to this review.

How it was tested:

- **Linux server**: `ucc-bin server` with bots, driven by the ModesQA watcher
  (`ios/qa/tools/ModesQA`, never shipped). The watcher starts the match, logs every objective,
  power node, wave, round and match end, watches every karma vehicle for NaN, huge positions or
  speeds and for bot vehicles that sit still with the throttle held, and (on ONS and AS) makes a bot
  enter, drive, fire and leave every vehicle and turret on the map, and every passenger seat. In the
  "forced" runs it also pushes the match along (disables the next Assault objective, steers a bot
  onto the next Onslaught node, kills the monsters of an Invasion wave) so that a whole match fits
  in a few minutes. A run passes when the match ends on its own rules and the next map in the
  rotation loads and starts.
- **Linux ASan**: the same on an AddressSanitizer build (`build/linux64-asan`).
- **Linux GL**: `ut2004-bin` client under Xvfb with Mesa (GLES 3.2), joining a server.
- **Code reading**: read against the engine and game scripts, no run.
- Runner: `ios/qa/tools/tour.py ios/qa/tools/jobs/<file>.txt`, LAN: `ios/qa/tools/lan.sh`.

Rig results that are not bugs (seen many times, checked against the game scripts):

- A stand-alone node turret (ONSManualGunPawn) refuses a bot while its node is not powered for the
  bot's team (`team=255` or the other team): the stock rule.
- Assault sentinels (ASVehicle_Sentinel_*) are AI-only (bNonHumanControl). Assault turrets
  (ASTurret_*) are entered through their Trigger_ASUseAndPossess, not TryToDrive; a direct
  TryToDrive by the rig can fail and KDriverLeave without force can find no room beside a turret.
- "another bot got in first", "driver gone before leaving" and "destroyed during test": the game
  kept playing around the test.
- "stuck" in the drive test: the rig parks the driving bot's AI and holds the throttle from
  script. The native AI steering still overrides it (AVehicle::rotateToward zeroes the throttle when
  the vehicle faces its focal point; the watcher now works around that, which fixed the hover tank),
  and wheeled vehicles (RV, PRV, Paladin, MAS, SPMA) still often sit still under a parked bot. The
  same vehicles drove normally every time the bot's own AI drove them (first pass: RV, PRV, SPMA and
  Paladin reached 700 to 1100 speed), and the in-play watch for bot vehicles that sit still with
  the throttle held never fired on any ONS map. So this is a limit of the rig; a human drive on a
  device is still needed.

## Onslaught (Linux server, forced, GoalScore=1, 12 bots)

| Map | Result | Notes |
|---|---|---|
| ONS-Adara | pass | core destroyed t=276, next map loaded. Vehicles 12 ok / 2 rig (locked turrets). Link setups Alternate, Alternate_2, Default |
| ONS-ArcticStronghold | pass | rerun: match end t=744, next map. 21 ok / 5 rig. First pass hit the old 1200 s limit while still playing |
| ONS-Crossfire | pass | t=289, next map. 10 ok / 2 rig |
| ONS-Dawn | pass | t=299, next map. 17 ok / 3 rig |
| ONS-Dria | pass | rerun: t=523, next map. 20 ok / 6 rig. First pass hit the old time limit |
| ONS-FrostBite | pass | t=712, next map. 9 ok / 2 rig |
| ONS-IslandHop | pass | t=379, next map. 15 ok / 5 rig |
| ONS-Primeval | pass | t=229, next map. 10 ok / 1 rig. Link setups Default, One_Way |
| ONS-RedPlanet | pass | t=769, next map. 19 ok / 16 rig (all unpowered node turrets) |
| ONS-Severance | pass | t=354, next map. 17 ok / 2 rig |
| ONS-Torlan | pass | t=332, next map. 17 ok / 1 rig. LINKS walk reached 7/7 nodes, blue core reachable |
| ONS-Tricky | pass | t=360, next map. 16 ok / 3 rig |
| ONS-Urban | pass | t=450, next map. 12 ok / 7 rig. Five link setups listed |
| Vehicles: ONSRV, ONSPRV (+ side and rear gun), ONSHoverBike, ONSHoverTank (+ secondary turret), ONSAttackCraft, ONSMobileAssaultStation, ONSArtillery (+ side gun), ONSDualAttackCraft, ONSShockTank, ONSManualGunPawn, node turrets | pass | each entered, driven 6 s, fired and left by a bot on several maps; passenger seats entered by a second bot. Drive: see the "stuck" note above. Rerun on Dria, Severance, Tricky and Urban with the fixed watcher: all four matches ended and changed map again |
| Power nodes, cores, link setups | pass | node stages (neutral, building, held, vulnerable) and core damage logged on every map; both cores reachable through the default links |
| Karma to Bullet physics | pass | no NaN, no position or speed blowup, no stuck bot vehicle in any ONS or AS run |
| Touch ENTER / USE at vehicles | code reading | team and lock rules match ONSVehicle.TryToDrive. Minor, not fixed: ENTER can show at a same-team node turret whose node is unpowered (bPowered is not replicated); pressing it only prints the stock "not powered" message |

## Assault (Linux server)

Forced runs (QAStep=12, the next objective is disabled every 12 s): every map ran all its
objectives in priority order in round 1, swapped attackers, ran them again in round 2, ended the
match and loaded the next map.

| Map | Result | Notes |
|---|---|---|
| AS-Convoy | pass | 8 objectives, both rounds, t=281, next map |
| AS-FallenCity | pass | 6 objectives, both rounds, t=263, next map |
| AS-Glacier | pass | 13 objectives, both rounds, t=367, next map |
| AS-Junkyard | pass | 7 objectives, both rounds, t=257, next map |
| AS-MotherShip | pass | 13 objectives, both rounds, t=400, next map. Space fighters entered and flown |
| AS-RobotFactory | pass | 7 objectives, both rounds, t=273, next map |
| AS-BP2-Acatana | pass | 10 objectives, both rounds, t=314, next map |
| AS-BP2-Jumpship | pass | 12 objectives, both rounds, t=640, next map |
| AS-BP2-Outback | pass | 15 objectives, both rounds, t=452, next map |
| AS-BP2-SubRosa | bug, fixed | crashed (SIGSEGV in garbage collection) 80 s in, after a light actor was destroyed in play. Fixed in a76c072; after the fix 4 ASan runs ran all 11 objectives, both rounds, match end and next map with no ASan report |
| AS-BP2-Thrust | pass | 5 objectives, both rounds, t=210, next map |
| Natural play (no forcing, 10 min rounds, 12 bots) | pass | all 11 maps: bots played both rounds on their own, the match ended and the next map loaded and started. Round 1 ended by attackers finishing every objective (Convoy t=502, Junkyard 492, Glacier 742 with all 13, FallenCity 658, Acatana 627, Jumpship 625, Outback 537, Thrust 634) or by the defenders holding to the time limit (MotherShip, RobotFactory, SubRosa: t=754). Match ends t=880 to 1414. No crash, no NaN. The in-play watch flagged a bot vehicle sitting still at full throttle for 10 s five times (Ion tank on Glacier, PRV on Junkyard and Outback, RV on Outback and Thrust); the matches went on, and from the server alone it can't be told whether the bot was wedged against the map, as bots sometimes are in the PC game, or the wheel physics held it. Worth watching on a device |
| USE in the touch layer | code reading | USE always shows in Assault (also online, ce90030); inside a turret it becomes leave. Matches Trigger_ASUseAndPossess |
| ENTER at stand-alone turrets | code reading | same rules as Onslaught above |

## Invasion (Linux server, SkaarjPack)

Forced runs kill the monsters of a wave every 10 s of quiet. Rrajigar and Antalus run waves 0 to 15,
the others four waves each, so that together they cover all 16 waves.

| Map | Result | Notes |
|---|---|---|
| DM-Antalus | pass | waves 0 to 15 all played, players won t=2225, next map |
| DM-Rrajigar | pass | waves 0 to 13 played, then the bots were all killed (a loss, winner None) t=2007, next map |
| DM-Asbestos | pass | waves 12 to 15, won t=603, next map |
| DM-Corrugation | pass | waves 8 to 11, won t=492, next map |
| DM-Deck17 | pass | waves 4 to 7, won t=364, next map |
| DM-DE-Grendelkeep | pass | waves 12 to 13, lost t=358, next map |
| DM-DE-Ironic | pass | waves 0 to 3, won t=346, next map |
| DM-DE-Osiris2 | pass | waves 4 to 7, won t=379, next map |
| DM-Gestalt | pass | waves 8 to 11, won t=494, next map |
| DM-IronDeity | pass | waves 12 to 15, won t=603, next map |
| DM-Metallurgy | pass | waves 0 to 3, won t=343, next map |
| DM-Rankin | pass | waves 4 to 7, won t=371, next map. Natural run (no forcing, 8 bots): waves 0 to 8, lost t=1277, next map |
| Monster classes | pass | all 12 stock classes spawned and died: SkaarjPupae, Razorfly, Manta, Krall, EliteKrall, Gasbag, Brute, Skaarj, Behemoth, IceSkaarj, FireSkaarj, WarLord |
| Script warnings | stock | Invasion.ScoreKill "Accessed None 'Killer'" when a monster dies to the world; the same in the PC game |

## Mutant (Linux ASan, BonusPack.xMutantGame, GoalScore=15, TimeLimit=5)

| Map | Result | Notes |
|---|---|---|
| DM-Antalus | pass | mutant picked and changed through the match, match end t=248, next map loaded and its match ended too; no ASan report in play |
| DM-Asbestos | pass | mutant picked and changed through the match, match end t=303, next map loaded and its match ended too; no ASan report in play |
| DM-Corrugation | pass | mutant picked and changed through the match, match end t=202, next map loaded and its match ended too; no ASan report in play |
| DM-Curse4 | pass | mutant picked and changed through the match, match end t=264, next map loaded and its match ended too; no ASan report in play |
| DM-Deck17 | pass | mutant picked and changed through the match, match end t=147, next map loaded and its match ended too; no ASan report in play |
| DM-DE-Grendelkeep | pass | mutant picked and changed through the match, match end t=76, next map loaded and its match ended too; no ASan report in play |
| DM-DE-Ironic | pass | mutant picked and changed through the match, match end t=266, next map loaded and its match ended too; no ASan report in play |
| DM-DE-Osiris2 | pass | mutant picked and changed through the match, match end t=158, next map loaded and its match ended too; no ASan report in play |
| DM-Gestalt | pass | mutant picked and changed through the match, match end t=338, next map loaded and its match ended too; no ASan report in play |
| DM-IronDeity | pass | mutant picked and changed through the match, match end t=120, next map loaded and its match ended too; no ASan report in play |
| DM-Metallurgy | pass | mutant picked and changed through the match, match end t=196, next map loaded and its match ended too; no ASan report in play |
| DM-Rankin | pass | mutant picked and changed through the match, match end t=264, next map loaded and its match ended too; no ASan report in play |
| DM-Rrajigar | pass | mutant picked and changed through the match, match end t=285, next map loaded and its match ended too; no ASan report in play |

## LAN multiplayer

| Item | Result | How | Notes |
|---|---|---|---|
| UDP client joins a Linux dedicated server | pass | Linux server + Linux GL client | ONS map, client stays connected |
| Map change with a UDP client connected | pass | Linux server + Linux GL | client followed the change to ONS-ArcticStronghold |
| WebRTC client joins a Linux dedicated server | pass | Linux server + Linux GL | server logs "WebRTC on port N, fingerprint"; client connects with ?WebRTC=port,fingerprint |
| Map change with a WebRTC client | pass | Linux server + Linux GL | after the change UDP got no answer, the client fell back to WebRTC and connected; the listener was recreated, no crash (the ICE-mux stopped-flag fix holds) |
| Listen server (ut2004-bin ?Listen) with a WebRTC client, map change | pass | 2 Linux GL clients | client followed the change |
| Linux dedicated server shutdown | bug, fixed | Linux ASan | UCC read the server commandlet after a map-change garbage collection had freed it. Fixed in cd3639b; after it a server stopped after four map changes exits with no report |
| "Browse Index?closed / Failed; returning to Entry" in the client log during travel | stock | Linux GL | travel still succeeds |
| iPhone / iPad as client or listen server over Wi-Fi | not tested | | needs real devices |

## Only a real phone can check

- Touch USE / ENTER at Onslaught vehicles and turrets and Assault triggers, online and offline.
- Frame rate, memory and heat on big ONS / AS maps with 12+ bots (RedPlanet, MotherShip, Jumpship).
- That lights destroyed in play (SubRosa) still look right after a76c072.
- WebRTC and UDP between devices on real Wi-Fi, backgrounding during a match, map change on a phone.
