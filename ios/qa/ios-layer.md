# iOS app layer review (team/ios)

Base: origin/claude/adoring-davinci-ieg32j (build 12). No Mac or iOS simulator was reachable:
the GitHub Actions runners API is refused by this session's proxy, and the repo has no
self-hosted-Mac simulator workflow (only ci.yml and ios.yml, both on GitHub's macos-15). So
everything below is code reading; the fixes are **unbuilt**. Second pass: full reads of IOSTouch.m, SDLTouchIOS.cpp, SDLCameraIOS.cpp, IOSPhotos.mm, IOSCapture.cpp, IOSAngle.cpp and the __IOS__ parts of SDLViewport.cpp / SDLClient.cpp.

| Item | Result | How checked | Notes |
|---|---|---|---|
| Settings saved atomically (inis) | bug, fixed | code reading | FConfigFile::Write wrote UT2004.ini / User.ini in place (O_TRUNC). On iOS it now writes `<ini>.tmp` and renames it. Commit "write the inis to a temporary file". |
| Settings saved atomically (touch/HUD prefs) | pass | code reading | NSUserDefaults (atomic by design). Photos use `writeToFile:atomically:YES`. |
| Settings flushed on going to the background | pass | code reading | WaitWhileInBackground calls GConfig->Flush(0). |
| First start: interrupted install | bug, fixed | code reading | Any map in Documents/UT2004/Maps was taken as a complete install on the next launch, so a download the app didn't survive started the game with part of the content. Now a `content.pending` marker. |
| First start: download waits serve the run loop | bug, fixed | code reading | Streamed ten-map download blocked the main thread in read() for up to 20–30 s on a stall. Now poll() in 100 ms steps with PumpSetup. Shared with Android. |
| First start: full-game download resumable | pass | code reading | HttpFile.cpp keeps UT2004.zip.part and resumes with a range; checks free space first. |
| First start: ten-map download resumable | not resumable (by design) | code reading | Streams into the unpacker, restarts from zero after a failure or kill. Files it wrote are removed if the download fails or the digest is wrong. |
| Bounded error text | pass | code reading | All messages go through snprintf into 1024-byte buffers; curl reason is CURL_ERROR_SIZE. |
| Disk full | pass | code reading | Every write is checked ("Is the device out of storage?"); full game checks free space first. |
| Archive path safety | pass | code reading | ContentPath rejects `..` and writes only under the six content folders. |
| Background mid-match | pass | code reading | Frame loop waits in WaitWhileInBackground: glFinish, pumps events every 50 ms, OpenAL device paused. |
| Background mid-load / mid-download | bug, fixed (present only) | code reading | A long map load doesn't reach WaitWhileInBackground. IOSAngle_SwapBuffers now skips the present between will-enter-background and did-enter-foreground. The frame's draws and glReadPixels (photo, icon read-backs) can still be submitted in that window: Metal rejects them, not a kill; at worst a black photo. Needs a phone. |
| Audio after a phone call / Siri | bug, fixed | code reading | The AVAudioSession was never reactivated after an interruption. Now set active again before the OpenAL device resumes. |
| Audio interruption in front (call banner, alarm, Siri) | bug, fixed | code reading | Now AVAudioSessionInterruptionNotification sets a flag; the frame loop pauses OpenAL at the begin and reactivates and resumes at the end. A successful reactivation on return clears the flag (iOS doesn't always send the end). |
| Memory warnings | not handled (team/memory) | code reading | No handling. Hook: SDL_EVENT_LOW_MEMORY in WatchApp (SDLLaunchIOS.cpp), which runs on the main thread from SDL_PumpEvents; set a flag there and act on it at the start of the next frame in WaitWhileInBackground, as the audio flag does. |
| Frame pace / max FPS | pass | code reading | CADisplayLink preferredFrameRateRange 60 or 80–120; logs Low Power Mode. Hang watchdog writes Hang.log. |
| Safe areas | pass | code reading | Touch layout, tray and photos read safeAreaInsets. |
| Game controller | not tested | code reading | SDL_INIT_GAMEPAD in SDLClient; the touch stick is a virtual SDL joystick. Needs a real controller. |
| Keyboard on iPad | not tested | — | Needs an iPad with a keyboard. |
| Multiplayer: local network permission | pass | code reading | NSLocalNetworkUsageDescription present; LAN query also sent to unicast since the multicast entitlement is missing (MasterServerClient/Uplink). |
| Touches stuck after backgrounding / system gesture | bug, fixed | code reading | touchesCancelled is handled, but nothing reset the controls when the app resigned active. WatchApp now calls IOSTouch_Hide on will-enter-background; the next frame's IOSTouch_Update shows the overlay again. |
| HUD/BUTTONS panel taps | bug, fixed | code reading | Taps on the panel's gaps or value labels fell through: closed the tray and pressed JUMP/ALT FIRE/CROUCH underneath. The panel now swallows them (IOSTouchLevelPanel). |
| Cheat menu rows after a reset | bug, fixed | code reading | Picked rows weren't cleared with the menu. |
| Accented game text on the wheel / camera messages | bug, fixed | code reading | ANSI text decoded as UTF-8 gave nil (blank names). Now falls back to Windows-1252. |
| Photo with HUD after a window resize | bug, fixed | code reading | The clean image was handed on with the next frame's size (read past the buffer on a rotation or Split View between frames). Now keeps its size, or drops the photos if the size changed. |
| Camera state across a level change | bug, not fixed | code reading | SDLCameraIOS.cpp IOSCameraFrame: a new level is told only by Player != PC, and Abort() then dereferences the old PC, FlashLight and Posed pawns. Only if a level changes during a selfie / Action Freeze / cinematic with no menu frame in between (autotest, engine-side travel). Fix: compare SDLTouchIOS's GLevelEpoch and on a new epoch drop Posed/Stowed/FlashLight/HiddenWeapon/Paused without dereferencing before Abort. |
| Weapon wheel / BUTTONS with no pawn, spectating, vehicle, turret | pass | code reading (full read) | Wheel opens only with a valid, selectable, non-empty list; picks bounds-checked in the game; JUMP, ALT FIRE, DODGE, USE, TAUNT, VOICE gated on a valid HUD; FIRE and CROUCH only set bits. |
| Map change / disconnect / menu | pass | code reading (full read) | Going HIDDEN resets touches, wheel, tray, menus, look and gyro; icon caches keyed on GLevelEpoch; cached pawn pointers in SDLTouchIOS are compared only, never dereferenced. |
| Buffers and strings in the overlay and camera | pass | code reading (full read) | snprintf and bounded copies throughout; counts capped (14 slots, 64 icons). |
| Main-thread waits in the overlay / photos | pass | code reading (full read) | None. Photo saving on a serial queue; permission asked asynchronously. By design: one synchronous glReadPixels per photo and small per-frame icon read-backs. |
| Touch controls, HUD opacity, weapon wheel, MENU tray, PERF, CAMERA, cheats in use | not tested | — | Needs a phone. |
| Rotation | not tested | — | Needs a phone. |
| Secrets in CI (ios.yml) | pass | code reading | Only GITHUB_TOKEN, used as GH_TOKEN and in one clone URL (masked by Actions, --quiet, the clone removed). No signing secrets: the ipa is unsigned. Artifact is UT2004.ipa only, with a check that no game content is in it. |
| Secrets in packaging/ios, iOS/sign.py | pass | code reading | sign.py takes identity/profile as arguments, prints nothing from them, removes the entitlements temp file. |
