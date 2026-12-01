/* The CAMERA (photos, bursts, selfies, Action Freeze, the cinematic burst),
   as the owner's DOOM, Jedi Knight, Serious Sam, Raze and Wolf3D ports have
   it, for UT2004. SDLDrv/Src/SDLCameraIOS.cpp is the game's side,
   IOSCapture.cpp takes the frames, IOSPhotos.mm saves them to Photos and
   shows the options and Action Freeze's controls.

   - A photo (CAMERA tapped): of each kind ticked in the options: clean (the
     3D view and the weapon, no HUD), with the HUD, with the HUD and the
     touch buttons. The clean one is a frame drawn without the HUD, the HUD
     ones the next frame, as it shows.
   - A burst (CAMERA slid sideways): 10 clean photos, 0.2 s apart.
   - A selfie (CAMERA held 0.5 s): the game holds still and the camera turns
     round to face the player from arm's length, the player's character in
     a taunt's pose, the bots in view facing the lens. 1, 3 or 5 photos
     (the options), a different pose each.
   - Action Freeze (CAMERA slid down): the game holds still and a camera
     turns round what the player was looking at: one finger orbits it, two
     move it and pinch to zoom (the lens up to 8x; pinched in past 1x the
     camera backs off); it keeps out of walls. The player's character
     stands where the player is. The shutter takes clean photos; X goes back.
   - The cinematic burst (CAMERA slid up): the game holds still, five photos
     as the camera sweeps round the action (the first is what the player saw,
     without the weapon), then the game goes on.

   Held means paused (LevelInfo's Pauser, as the Pause key), offline only;
   the view, the poses and the bots' turns are put back when it ends. */

#ifndef UT2004_IOSCAMERA_H
#define UT2004_IOSCAMERA_H

#ifdef __cplusplus
extern "C" {
#endif

/* What the overlay calls (IOSTouch.m) */
void IOSCamera_Photo(void);       /* CAMERA tapped (in Action Freeze: the shutter) */
void IOSCamera_Selfie(void);      /* CAMERA held IOSTOUCH_SELFIE_HOLD */
void IOSCamera_Burst(void);       /* CAMERA slid sideways */
void IOSCamera_Freeze(void);      /* CAMERA slid down (in Action Freeze: out of it) */
void IOSCamera_Cinematic(void);   /* CAMERA slid up */
int IOSCamera_IsBusy(void);       /* a stage, a burst or a photo waiting: CAMERA dimmed, no new press */
int IOSCamera_Stage(void);        /* 0 none, 1 selfie, 2 Action Freeze, 3 cinematic burst: the overlay hides its buttons */
void IOSCamera_ShowOptions(void); /* the tray's CAMERA held: the options (IOSPhotos) */

/* The options (IOSPhotos keeps them in the app's settings): what a tap
   takes (IOSCAPTURE_* bits), photos per selfie (1, 3, 5), FREEZE on */
int IOSCamera_GetKinds(void);
void IOSCamera_SetKinds(int kinds);
int IOSCamera_GetSelfieShots(void);
void IOSCamera_SetSelfieShots(int n);
int IOSCamera_GetFreezeOn(void);
void IOSCamera_SetFreezeOn(int on);
/* (UT2004) the selfie's flash: 0 AUTO (when the picture is dark), 1 ON, 2 OFF */
int IOSCamera_GetFlash(void);
void IOSCamera_SetFlash(int f);

/* Action Freeze's moves (IOSPhotos' view): degrees round the focus (+yaw to
   the left, +pitch from higher up); the focus moved across the view
   (fractions of the view's height: right, down); the pinch (> 1 in) */
int IOSCamera_IsFrozen(void);
void IOSCamera_FreezeOrbit(float yawDeg, float pitchDeg);
void IOSCamera_FreezePan(float right, float down);
void IOSCamera_FreezeZoom(float factor);
float IOSCamera_FreezeZoomNow(void);
void IOSCamera_FreezeEnd(void);
int IOSCamera_NumTaken(void);     /* photos so far in this selfie or cinematic burst */

/* The host's side (IOSPhotos.mm) */
void IOSPhotos_Init(void);              /* once: the remembered options */
void IOSPhotos_FreezeShown(int bOn);    /* Action Freeze's controls on or off */
void IOSCamera_Message(const char *str);/* a line for the player (the overlay's message line) */

/* The picture's place for the touch buttons drawn over a "HUD and buttons"
   photo: x, y, w, h of the game's picture in the frame's pixels, the
   frame's width and height (UT2004's picture is the whole frame) */
int IOSGame_LastPictureRect(int r[6]);

#ifdef __cplusplus
}
#endif

#endif /* UT2004_IOSCAMERA_H */
