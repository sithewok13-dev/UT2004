<!--
  The GitHub release text for ios-v0.1: a manual run of .github/workflows/ios.yml on branch claude/adoring-davinci-ieg32j with "release" set to ios-v0.1. The run publishes this file, as it is in the commit it builds, as the release body, and stops before building unless the file has a "### What's in ios-v0.1" line, written exactly like that, alone on its line. Each numbered release has its own file, packaging/ios/RELEASE_NOTES_<tag>.md. The SideStore / AltStore source gets a summary of the list under "What's in". Only UT2004.ipa is attached. Links must be absolute. Keep each paragraph and list item on one line: a release page turns every line break into a visible one.
-->

**UT2004 for iOS v0.1**: an unofficial iPhone and iPad app of *Unreal Tournament 2004*, running natively (no emulator) on [K-Adam's UT2004 Modernized](https://github.com/K-Adam/UT2004) engine, drawing through Metal, with touch controls made for the game.

**No game files are included, and you don't need to buy anything:** on its first start the app downloads the free game files for you (ten maps, about 1 GB, or the whole game from the Internet Archive, 3.8 GB). If you have a UT2004 folder, you can copy it in instead.

**Setup guide:** https://github.com/sithewok13-dev/ut2004-builder#installing

**New here?** *Known limitations*, *Requirements* and *Install* are near the bottom of this page, just above the download.

### What's in ios-v0.1

The first numbered release. In it:

- **Touch controls:** a move stick wherever your left thumb lands, drag anywhere else to look, FIRE, ALT FIRE, JUMP and CROUCH under your right thumb, and tilt aiming. You always run, as in the PC game.
- **A weapon wheel:** every weapon you carry, with its HUD picture and its ammo.
- **TAUNT and VOICE:** a tap does one at random. Hold or slide for a wheel of your character's taunts (with pictures) or your voice pack's lines.
- **USE when there's something to use:** it shows ENTER by a vehicle, EXIT while you drive, and USE for Assault objectives and switches. DODGE is an extra button you can turn on.
- **A camera (offline matches):** photos, bursts, group selfies with the bots nearby, a selfie flash (AUTO, ON or OFF), Action Freeze (stop the game and move the camera round it) and a cinematic burst. Photos go to your Photos app.
- **A cheat menu (offline matches, not in the ladder):** god mode with every weapon and full ammo, plus Fly, Ghost, Invisible, Slow motion, Freeze bots, Big jump, Kill all bots and Win match.
- **60 or 120 frames a second:** 120 on iPhones with a ProMotion screen. *PERF* has three levels that trade detail for speed, for older iPhones.
- **Game controllers:** use one and the touch controls move out of the way. Touch the screen to bring them back.
- **LAN and internet games:** the PC game's server browser, and it finds games on your Wi-Fi too.
- **Graphics through ANGLE on Metal**, Apple's current graphics system.

**Not everything here has been tried on every device:** see *Known limitations*.

---

### How to play: every control explained

```
 NEXT  PREV    VOICE     TAUNT   CAMERA   CHEAT    FPS   MENU
 WPN   WPN

                                                     USE
                                           JUMP          ALT
                                  DODGE                  FIRE
   ( move stick where             CROUCH      FIRE
     your left thumb lands )
```

The controls show only while you play. In the game's menus you tap things directly. They hide while a level loads.

#### Moving and looking

- **Move:** put your left thumb down anywhere on the left part of the screen (a little less than half of it) and a stick appears under it. Push it to move. You always run.
- **Look:** drag anywhere else. A drag that starts on FIRE, ALT FIRE, JUMP, CROUCH or USE also looks, so you can aim while you shoot.

#### Buttons

- **FIRE** and **ALT FIRE:** each weapon's two attacks. Held for as long as you touch them.
- **JUMP** and **CROUCH**. In a vehicle, JUMP and CROUCH do what they do in the PC game.
- **USE:** shows only when there's something to use. It says **ENTER** by a vehicle, **EXIT** while you drive one, and **USE** for an Assault objective or a switch. You can make it always shown, or never, in *HUD* (below).
- **DODGE:** off at first; turn it on in *HUD*. Tap it to dodge the way the stick points.

#### The weapon wheel (NEXT WPN and PREV WPN)

- **Tap** NEXT WPN or PREV WPN for the next or previous weapon.
- **Slide** your finger off one a little and the weapon wheel opens straight away. Keep sliding onto a weapon and lift your finger to take it.
- **Hold** one for about a third of a second and the wheel opens and stays open. Tap a weapon.
- Each slice shows the weapon's HUD picture and its ammo. To cancel, lift your finger in the gap at the bottom.

#### TAUNT and VOICE

- **Tap TAUNT** for a random taunt (your character's moves). **Tap VOICE** for a random voice line, which other players hear.
- **Hold or slide** either one for its wheel. TAUNT's slices show each move. VOICE's slices show each line; if there are more than 12, tap the middle of the wheel for the next page.
- If you turned mature language off in the game's settings, those voice lines are left out.

#### CAMERA (offline matches)

- **Tap:** a photo. **Hold** (a ring fills): a group selfie. Your character strikes a pose and bots that are close and in sight turn to the lens.
- **Slide sideways:** a burst. **Slide down:** Action Freeze, where the game stops and you move the camera round the scene. **Slide up:** a cinematic burst.
- **Options** (hold *CAM* in MENU's tray): PHOTO (CLEAN, HUD, or HUD + BUTTONS), SELFIES (1, 3 or 5 shots), ACTION FREEZE, and SELFIE FLASH (AUTO, ON, OFF). AUTO fires the flash only when the scene is dark.
- Photos are saved to your Photos app. The first time, iOS asks for permission.

#### MENU and its hidden tray

**Tap MENU** for the game's menu. **Hold MENU** until its ring fills (about half a second) and a tray opens under it. Your choices are remembered. From the left:

- **LOOK:** drag look speed (0.5x to 3x). Each tap goes up a step; hold it to go back to 1x.
- **SENS** and **GYRO:** tilt aiming. GYRO switches between OFF, TOUCH (aims only while a thumb is on the screen) and ALWAYS. SENS sets how far the view turns (1x to 3x).
- **HUD:** a panel with DODGE (on or off), USE (AUTO, ON or OFF), and sliders for the game HUD's opacity and the buttons' opacity. Hold a slider still to reset it.
- **FPS:** tap to show or hide a frame-rate readout. Hold it to switch between 60 and 120 frames a second. 120 is smoother and uses more battery.
- **CAM:** tap to show or hide CAMERA. Hold it for the camera options.
- **CHEAT:** turns the cheat on and shows the CHEAT button (see *Cheats*). Tap it again to turn it all off.
- **PERF:** off, 1, 2 or 3. 1 gives simple shadows and fewer particles. 2 also shortens the draw distance and halves the grass. 3, for older iPhones, also removes the grass, uses lighter effects and a lower resolution.
- **Keyboard** (right under MENU): the console.
- Under the open tray, a small line says which build you have, for bug reports: on this release it reads *build … · v0.1 · …*.

#### Cheats (offline matches, not in the ladder)

- Turn them on with *CHEAT* in MENU's tray. You hear "Godlike!": god mode, every weapon, and ammo kept full. This comes back each time you respawn.
- **Hold CHEAT** (top row) to switch the main cheat off or on.
- **Tap CHEAT** for the cheat menu: Fly, Ghost (through walls), Invisible, Slow motion, Freeze bots, Big jump, Kill all bots, Win match. Tap a row to switch it.
- Not in the ladder, so the bonus characters can still be won fairly.

#### Game controllers

- Connect a controller in iOS's Bluetooth settings and press a button or push a stick. The touch controls move out of the way and the game takes the controller. Touch the screen to bring them back.

#### Menus, leaving the app, the console

- In the menus, tap to choose. Hold your finger still on something for about a second for a right-click, such as the server list's *Open IP* and *Add to Favorites*.
- The main menu has no Exit: close the app from the app switcher.
- The console opens from the keyboard key in MENU's tray.

#### Small print

- The game holds still while the camera's selfie, Action Freeze or cinematic burst runs, and while the cheat menu is open.
- PERF only changes how the game is drawn. Your settings in the game's own menus stay as you set them.

### Known limitations

- **Tested on one phone only:** an iPhone 18 Pro Max (A20 Pro). It has never been tried on an iPad or an older iPhone. PERF 3 is meant for older iPhones but hasn't been tried on one.
- On that phone it holds 120 frames a second on DM-TokaraForest. At 60 Hz with PERF off, it dips to about 45 in the biggest fights.
- **The selfie flash** is new. How strong it is, and when AUTO fires it, haven't been checked on a phone yet.
- **The ladder's first tutorial** (TUT-DM) used to fail to place the player. A fix is in but hasn't been confirmed on a phone.
- **The camera and the cheats work only in offline matches.** The cheats are also off in the ladder.
- **No quick save or quick load:** UT2004 has none.
- **LAN search:** iOS doesn't let a sideloaded app search the whole network, so the app asks each address on your Wi-Fi (up to 1,024 around the phone's). Games on another network or over a VPN won't show up in the search.
- **Hosting:** a phone can host a game only while the app is open (a listen server). iOS pauses apps in the background, so it can't run a dedicated server.
- **The app's version number reads 3369** (UT2004's own). To see which release and build you have, hold MENU: the line under the tray reads *build … · v0.1 · …*.
- The app is unsigned, so you need a sideloading tool (below).

### Requirements

- An iPhone or iPad with iOS 18 or newer. Only an iPhone 18 Pro Max has been tried.
- Free space: the ten maps are a 1 GB download, plus room to unpack them. The full game (3.8 GB) needs 13 GB free while it downloads and unpacks.
- An internet connection on the first start, unless you copy the game files in yourself.
- A sideloading tool or signing service: SideStore, AltStore, Feather or Sideloadly. With a free Apple ID, sideloaded apps must be re-signed every 7 days, and only 3 can be installed at once.

### Install

1. Download **UT2004.ipa** below. Or add the SideStore / AltStore source: https://raw.githubusercontent.com/sithewok13-dev/UT2004/claude/adoring-davinci-ieg32j/packaging/ios/altstore-source.json
2. Sideload it with your tool (it signs the app for your device).
3. Open the app. It asks: *"Choose where the game content comes from."* Pick **Ten maps (1 GB download)** or **Full game (3.8 GB download, needs 13 GB free)**, keep the app open until it's done, and the game starts.
4. Or, to use your own UT2004 folder: open the Files app, go to **On My iPhone (or iPad) > UT2004**, and copy in the UT2004 folder (the one that holds Maps and Textures) or a .zip, .tar or .tar.xz of it. Then open the app and pick **Use files I copied in**.
5. Updating with the same tool and Apple ID keeps the game files and your settings.
6. Your settings and ladder progress are in **On My iPhone > UT2004 > UT2004 > System**. Copy that folder somewhere safe before you delete or reinstall the app.

**Found a bug?** Please report it at https://github.com/sithewok13-dev/ut2004-builder/issues, not to K-Adam's UT2004 Modernized project, and say you're on **ios-v0.1** (the app's version number reads 3369; hold MENU and the line under the tray says *v0.1* and the build). UT2004.log, in that System folder, helps too.

---

Thank you to K-Adam for [UT2004 Modernized](https://github.com/K-Adam/UT2004), which this port is built on, to OldUnreal and the [Internet Archive](https://archive.org/details/ut2004-3369) for the free game download, and to Epic Games and Digital Extremes for the game.

UT2004's original code and content belong to Epic Games. The files this port added are under the [Mozilla Public License 2.0](https://github.com/sithewok13-dev/UT2004/blob/claude/adoring-davinci-ieg32j/LICENSE). Third-party libraries keep their own licences ([NOTICE.md](https://github.com/sithewok13-dev/UT2004/blob/claude/adoring-davinci-ieg32j/NOTICE.md)).

This is a fan project, not affiliated with or endorsed by Epic Games. See K-Adam's [ownership and takedown note](https://github.com/K-Adam/UT2004#ownership).
