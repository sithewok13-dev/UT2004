/*=============================================================================
	SDLCameraIOS.cpp: UT2004's side of the iOS CAMERA (iOS/touch/IOSCamera.h).

	As the owner's DOOM port's IOSCamera.cpp, on UT2004's engine:
	  - photos and bursts: IOSCapture asks for a frame drawn without the HUD
	    (the clean photo: the HUD is hidden for that frame, the weapon stays)
	    and the next one as it shows; both are read as they go to the screen
	    (IOSCameraPresent, from OpenGLDrv's Present);
	  - a selfie, Action Freeze and the cinematic burst hold the game still
	    (LevelInfo's Pauser, as the Pause key; offline only) and draw the view
	    from a camera of their own (IOSCameraView, from UGameEngine::Draw):
	    behind view, so the player's character is drawn, no HUD, no weapon;
	  - a selfie poses the player's character in a taunt half way through and
	    turns the bots in view to the lens (AnimForcePose, and bone
	    controllers for the poses of the arms; their places, rotations and
	    controllers are put back when it ends).
	Everything the camera changes for a frame is put back after it
	(IOSCameraViewEnd); the game's own state is only paused.
=============================================================================*/

#include "SDLDrv.h"

#if __IOS__

#include <stdio.h>
#include <string.h>

#pragma pack(push,8)
#include "IOSTouch.h"
#include "IOSCamera.h"
#include "IOSCapture.h"
#pragma pack(pop)

#define CAM_BURST_MAX		10
#define CAM_BURST_GAP		0.2
#define CAM_PHOTO_TIMEOUT	0.5
#define CAM_SHOW_TIME		0.8		// a selfie's or cinema's last photo stays on screen this long
#define CAM_GIVE_UP			4.0
#define CAM_FREEZE_NEAR		48.f	// unreal units (a player is about 88 tall)
#define CAM_FREEZE_FAR		2400.f
#define CAM_FREEZE_ZOOM		8.f
#define CAM_WALL_GAP		16.f
#define CAM_PITCH_MAX		(40.f * PI / 180.f)
#define CINEMA_SHOTS		5
#define SELFIE_RANGE		1600.f

enum { STAGE_NONE, STAGE_SELFIE, STAGE_FREEZE, STAGE_CINEMA };

/*-----------------------------------------------------------------------------
	Options (IOSPhotos keeps them).
-----------------------------------------------------------------------------*/

static int optKinds = IOSCAPTURE_CLEAN, optShots = 3, optFreeze = 1, optFlash = 0;
extern "C" int IOSCamera_GetFlash(void) { return optFlash; }
extern "C" void IOSCamera_SetFlash(int f) { optFlash = (f == 1 || f == 2) ? f : 0; }
extern "C" int IOSCamera_GetKinds(void) { return optKinds; }
extern "C" void IOSCamera_SetKinds(int k) { k &= IOSCAPTURE_ALL; optKinds = k ? k : IOSCAPTURE_CLEAN; }
extern "C" int IOSCamera_GetSelfieShots(void) { return optShots; }
extern "C" void IOSCamera_SetSelfieShots(int n) { optShots = (n == 1 || n == 5) ? n : 3; }
extern "C" int IOSCamera_GetFreezeOn(void) { return optFreeze; }
extern "C" void IOSCamera_SetFreezeOn(int on) { optFreeze = on != 0; }

/*-----------------------------------------------------------------------------
	State.
-----------------------------------------------------------------------------*/

static INT Stage = STAGE_NONE;
static APlayerController* PC = NULL;		// this frame's player (IOSCamera_Frame)
static UBOOL EyeKnown = 0;
static FVector EyeLoc(0,0,0);				// what the player saw last, before a stage began
static FRotator EyeRot(0,0,0);
static FLOAT EyeFov = 90.f;
static UBOOL CamOn = 0;						// the stage's camera draws the view
static FVector CamLoc(0,0,0);
static FRotator CamRot(0,0,0);
static FLOAT CamZoom = 1.f;
static UBOOL HidePlayer = 0;				// the player's character left out (cinema's first shot: the player's own view)
static UBOOL Paused = 0;					// the camera set the Pauser
static INT Taken = 0, Shots = 0;
static DOUBLE TStage = 0, TShown = 0, TWaited = 0;
static UBOOL Asked = 0;


static FLOAT Rand01()
{
	return appFrand();
}

/*-----------------------------------------------------------------------------
	The level.
-----------------------------------------------------------------------------*/

static ULevel* Level()
{
	return PC ? PC->GetLevel() : NULL;
}

// How far from From toward To before something of the level is in the way.
static FLOAT Clear( const FVector& From, const FVector& To )
{
	FLOAT Len = (To - From).Size();
	ULevel* L = Level();
	if( !L || Len < 1.f )
		return Len;
	FCheckResult Hit(1.f);
	if( L->SingleLineCheck( Hit, NULL, To, From, TRACE_World ) )
		return Len;
	return Len * Hit.Time;
}

static UBOOL Sees( const FVector& From, const FVector& To )
{
	return Clear( From, To ) >= (To - From).Size() - 4.f;
}

static FVector Dir( FLOAT YawRad, FLOAT PitchRad )
{
	return FVector( appCos(PitchRad) * appCos(YawRad), appCos(PitchRad) * appSin(YawRad), appSin(PitchRad) );
}

static FRotator Look( FVector Direction )
{
	return Direction.Rotation();
}

static FLOAT YawOf( const FRotator& R )		{ return (R.Yaw & 65535) * 2.f * PI / 65536.f; }
static FLOAT PitchOf( const FRotator& R )	{ INT P = R.Pitch & 65535; if( P > 32767 ) P -= 65536; return P * 2.f * PI / 65536.f; }

static APawn* Player()
{
	return PC ? PC->Pawn : NULL;
}

static FVector Head( APawn* P )
{
	return P->Location + FVector( 0, 0, P->BaseEyeHeight );
}

/*-----------------------------------------------------------------------------
	Holding the game: the Pause key's Pauser, offline only.
-----------------------------------------------------------------------------*/

static void Hold( UBOOL On )
{
	ALevelInfo* Info = PC ? PC->Level : NULL;
	if( On && Info && !Info->Pauser && PC->PlayerReplicationInfo )
	{
		Info->Pauser = PC->PlayerReplicationInfo;
		Paused = 1;
	}
	if( !On && Paused )
	{
		if( Info && PC && Info->Pauser == PC->PlayerReplicationInfo )
			Info->Pauser = NULL;
		Paused = 0;
	}
}

/*-----------------------------------------------------------------------------
	Action Freeze: a camera orbiting a focus.
-----------------------------------------------------------------------------*/

static FVector Focus(0,0,0);
static FLOAT OrbYaw = 0, OrbPitch = 0, OrbDist = 300, OrbDistNow = 300, DistStart = 300;

// The camera where the orbit puts it, kept out of walls.
static void PlaceOrbit()
{
	// From the focus toward the camera: behind it along the orbit's yaw, higher up for a pitch above 0.
	FVector Back = -Dir( OrbYaw, -OrbPitch );
	FLOAT Room = Clear( Focus, Focus + Back * (OrbDist + CAM_WALL_GAP) ) - CAM_WALL_GAP;
	OrbDistNow = Clamp( Room, CAM_FREEZE_NEAR * 0.5f, OrbDist );
	CamLoc = Focus + Back * OrbDistNow;
	CamRot = Look( Focus - CamLoc );
	CamOn = 1;
}

// What the player was looking at: a pawn near the middle of the view, or where the view meets the level.
static void FindFocus()
{
	APawn* Me = Player();
	FVector Ahead = EyeRot.Vector();
	for( AController* C = PC->Level->ControllerList; C; C = C->nextController )
	{
		APawn* P = C->Pawn;
		if( !P || P == Me || P->bHidden )
			continue;
		FVector To = P->Location - EyeLoc;
		FLOAT D = To.Size();
		if( D < 64.f || D > 3000.f || (To / D | Ahead) < 0.97f || !Sees( EyeLoc, P->Location ) )
			continue;
		Focus = P->Location;
		OrbDist = Clamp( D * 0.6f, 160.f, 700.f );
		return;
	}
	FLOAT Free = Clear( EyeLoc, EyeLoc + Ahead * 3000.f ) - 32.f;
	if( Free < 96.f )
	{
		// Up against a wall: round the player's character, from behind.
		Focus = Me ? Me->Location : EyeLoc;
		OrbDist = 200.f;
		return;
	}
	OrbDist = Clamp( Free, 128.f, 900.f );
	Focus = EyeLoc + Ahead * OrbDist;
}

// How far ahead of the player Action Freeze's focus may be, flat, for the player's
// character to stay in the picture from just behind them.
#define CAM_FREEZE_REACH	600.f
#define CAM_FREEZE_BACK		170.f	// the camera from the player: behind, to the right, above
#define CAM_FREEZE_SIDE		60.f
#define CAM_FREEZE_UP		70.f

// The orbit that puts the camera just behind the player's character, a little above and to one
// side, looking at the focus. The camera is placed from the player and the orbit worked out from
// that spot; orbiting the focus at a distance of its own put the player below the frame, or behind
// the lens, when the focus was far.
static void OrbitFromPlayer( APawn* Me )
{
	FVector ToF = Focus - Me->Location;
	FLOAT Flat2 = ToF.Size2D();
	if( Flat2 > CAM_FREEZE_REACH )
	{
		// A far focus is brought in (its height too, in step), so the orbit now turns round a
		// point on the way to what was looked at rather than round it.
		Focus = Me->Location + ToF * (CAM_FREEZE_REACH / Flat2);
		ToF = Focus - Me->Location;
		Flat2 = CAM_FREEZE_REACH;
	}
	FLOAT Yaw = Flat2 > 64.f ? (FLOAT)appAtan2( ToF.Y, ToF.X ) : YawOf( EyeRot );
	FVector Cam = Me->Location - Dir( Yaw, 0.f ) * CAM_FREEZE_BACK + Dir( Yaw + PI * 0.5f, 0.f ) * CAM_FREEZE_SIDE + FVector( 0, 0, CAM_FREEZE_UP );
	FVector V = Cam - Focus;
	OrbDist = Max( V.Size(), CAM_FREEZE_NEAR );
	// (PlaceOrbit: CamLoc = Focus - Dir( OrbYaw, -OrbPitch ) * OrbDist.)
	OrbYaw = (FLOAT)appAtan2( -V.Y, -V.X );
	OrbPitch = Clamp( (FLOAT)appAsin( Clamp( V.Z / OrbDist, -1.f, 1.f ) ), (FLOAT)-CAM_PITCH_MAX, (FLOAT)CAM_PITCH_MAX );
}

// Whether a point is inside the picture's height as the camera stands (the vertical half angle
// is the 4:3 one for any screen wider than that: UnRender.cpp's perspective).
static UBOOL InFrameHeight( const FVector& Point )
{
	FCoords C = GMath.UnitCoords / CamRot;
	FVector To = Point - CamLoc;
	FLOAT Along = To | C.XAxis;
	if( Along < 1.f )
		return 0;
	FLOAT TanV = 0.75f * appTan( EyeFov * PI / 360.f ) / Max( CamZoom, 1.f );
	return Abs( (To | C.ZAxis) / Along ) < TanV * 0.95f;
}

static UBOOL FreezeBegin()
{
	FindFocus();
	OrbYaw = YawOf( EyeRot );
	OrbPitch = 0.12f;
	CamZoom = 1.f;
	// From behind the player's character, a little above and to one side, so they are in the
	// picture with what they were looking at (from their own eye they weren't).
	APawn* Me = Player();
	if( Me && (Focus - Me->Location).Size() > 1.f )
	{
		for( INT Try=0; ; Try++ )
		{
			OrbitFromPlayer( Me );
			PlaceOrbit();
			// A wall or a low ceiling brought the camera in toward the focus: it may be past the
			// player now. Round the player's character from behind instead (as against a wall).
			if( OrbDistNow < OrbDist - CAM_WALL_GAP )
			{
				Focus = Me->Location;
				OrbDist = 200.f;
				OrbYaw = YawOf( EyeRot );
				OrbPitch = 0.12f;
				break;
			}
			// The player's head and feet both in the picture; if not, the focus nearer the player.
			FVector Up( 0, 0, Me->CollisionHeight );
			if( Try >= 3 || (InFrameHeight( Me->Location + Up ) && InFrameHeight( Me->Location - Up )) )
				break;
			Focus = Focus + (Me->Location - Focus) * 0.25f;
		}
	}
	DistStart = OrbDist;
	PlaceOrbit();
	return 1;
}

extern "C" int IOSCamera_IsFrozen(void) { return Stage == STAGE_FREEZE; }

extern "C" void IOSCamera_FreezeOrbit(float yawDeg, float pitchDeg)
{
	if( Stage != STAGE_FREEZE )
		return;
	FLOAT K = 1.f / Max( CamZoom, 1.f );	// zoomed in, a slide turns less
	// (+yaw to the left: UT2004's yaw turns right)
	OrbYaw -= yawDeg * K * PI / 180.f;
	OrbPitch = Clamp( OrbPitch + pitchDeg * K * PI / 180.f, -CAM_PITCH_MAX, CAM_PITCH_MAX );
	PlaceOrbit();
}

extern "C" void IOSCamera_FreezePan(float right, float down)
{
	if( Stage != STAGE_FREEZE )
		return;
	// What is seen follows the fingers: the focus moves across the view.
	FLOAT Span = 2.f * Max( OrbDistNow, 24.f ) * appTan( EyeFov * PI / 360.f ) / Max( CamZoom, 1.f );
	FVector Right = Dir( OrbYaw + PI * 0.5f, 0.f );
	FVector To = Focus - Right * (right * Span) + FVector( 0, 0, down * Span );
	FLOAT Len = (To - Focus).Size();
	if( Len > 0.01f )
		Focus = Focus + (To - Focus) * Clamp( (Clear( Focus, To ) - CAM_WALL_GAP) / Len, 0.f, 1.f );
	PlaceOrbit();
}

extern "C" float IOSCamera_FreezeZoomNow(void) { return Stage == STAGE_FREEZE ? CamZoom : 1.f; }

extern "C" void IOSCamera_FreezeZoom(float factor)
{
	if( Stage != STAGE_FREEZE || factor <= 0.f )
		return;
	// One scale: above 1 the lens's zoom; below, how far the camera has backed off.
	FLOAT Z = CamZoom > 1.f ? CamZoom : DistStart / Max( OrbDist, 0.01f );
	Z = Clamp( Z * factor, DistStart / CAM_FREEZE_FAR, CAM_FREEZE_ZOOM );
	if( Z >= 1.f )
	{
		CamZoom = Z;
		OrbDist = DistStart;
	}
	else
	{
		CamZoom = 1.f;
		OrbDist = DistStart / Z;
	}
	PlaceOrbit();
}

/*-----------------------------------------------------------------------------
	The selfie, as the owner's Jedi Knight port has it (OpenJKDF2-iOS'
	iosSelfie.c): a group photo. Up to SELFIE_MAX_PEOPLE bots, the nearest,
	are brought in round the player for it -- a front row beside the player,
	rows behind -- all facing the lens, three quarters on now and then, some
	of the front row crouching. Each strikes a pose: the characters' own
	gestures (point, beckon, halt, cheer: TauntAnims 0..3) and taunts, held
	half way through. The player turns to the camera held out at arm's
	length, the phone arm out to it (the point gesture), the weapon put
	away; now and then showing the weapon off instead. The camera is held
	higher or lower now and then, and tilted. Now and then a rare moment:
	everyone points at the player, or one didn't get the memo and faces
	away; one selfie in a few, a photobomber pops up at the edge of the
	photo. Now and then a bot crosses its arms, puts its hands on its hips,
	or, beside the player, puts an arm round the player's shoulder.
	Everyone is lit a little for the flash. Nothing of it stays: the
	places, turns, light and weapon are put back when the selfie ends, and
	the game was held all along.
-----------------------------------------------------------------------------*/

#define SELFIE_MAX_PEOPLE		8
#define SELFIE_GATHER_RANGE		1000.f	// bots further than this (about 20 m), or out of sight, stay out of it
#define SELFIE_ARM				125.f	// the camera from the player's head
#define SELFIE_FLASH_GLOW		56		// everyone's AmbientGlow at least this (a little light on the faces, flash or not)
#define SELFIE_FLASH_GLOW_ADD	20		// and up to this much more with the flash in the dark
// The selfie's flash (the options: AUTO, ON, OFF): a white light at the lens, lighting the group
// and what is near them and falling off with distance, as a phone's flash does. On AUTO and ON the
// first frame of the selfie is metered (the middle of nine patches' brightness, 0..1) before the
// first photo. On AUTO the flash fires when that is dark; on ON always. How dark it is sets how
// strong the flash is: a fill light where there is light already, more in the dark. Never so much
// that the faces turned to it go flat white (the lighting is clamped in the shader; a fixed strong
// flash did that to the front row and the walls near the lens).
#define SELFIE_FLASH_DARK		0.22f	// AUTO fires below this
#define SELFIE_FLASH_BLACK		0.05f	// at or below this the flash is at its strongest
#define SELFIE_FLASH_MIN		40.f	// LightBrightness just under SELFIE_FLASH_DARK
#define SELFIE_FLASH_MAX		120.f	// LightBrightness in the dark
#define SELFIE_FLASH_FILL		28.f	// LightBrightness on ON where it isn't dark
#define SELFIE_FLASH_RADIUS		28.f	// LightRadius: 25 * (28 + 1) = 725 units, the group and a little beyond
#define SELFIE_FLASH_SETTLE		0.45	// seconds: meshes fade a light new to them in over 0.35 (UnRenderVisibility.cpp)
#define SELFIE_CROUCH_CHANCE	0.35f	// each of the front row
#define SELFIE_TURN_CHANCE		0.45f	// three quarters on
#define SELFIE_WEAPON_CHANCE	0.3f	// the player shows the weapon off
#define SELFIE_RARE_CHANCE		0.05f	// one photo in 20
#define SELFIE_PHOTOBOMB_CHANCE	0.17f	// one selfie in 6
#define SELFIE_HIGH_CHANCE		0.2f
#define SELFIE_LOW_CHANCE		0.15f
#define SELFIE_TILT_CHANCE		0.3f
// Poses of the arms, now and then instead of a gesture (each bot, each photo).
#define SELFIE_HUG_CHANCE		0.35f	// each of the front row: an arm round the player's shoulder
#define SELFIE_CROSSED_CHANCE	0.12f	// arms crossed
#define SELFIE_HIPS_CHANCE		0.10f	// hands on hips
#define SELFIE_HUG_LATERAL		40.f	// an arm round the shoulder: this far to the side of the player
#define SELFIE_HUG_UP			3.f		// the hand above the player's neck bone,
#define SELFIE_HUG_BEHIND		5.f		// and behind it
#define SELFIE_HUG_LEAN			1000	// the hugger's spine toward the player (rotator units)

enum { BODY_GESTURE, BODY_CROSSED, BODY_HIPS, BODY_HUG };

// Everyone in it, and what to put back.
struct FPosed
{
	APawn*		Pawn;
	FVector		Location;
	FRotator	Rotation;
	BYTE		AmbientGlow;
	FLOAT		Ch1Alpha;			// the weight of the upper body's animation channel (firing, the weapon's idle)
	FVector		Spot;				// where they stand in the group (each photo starts from it)
	UBOOL		Crouch;
	UBOOL		Photobomber;
	BYTE		Body;				// BODY_*: a gesture, or a pose of the arms
	FLOAT		Lateral, Depth;		// their place in the group (from the player: to the lens's right, away from it)
};
static TArray<FPosed> Posed;			// [0]: the player
static AActor* HiddenWeapon = NULL;		// the player's weapon in hand, put away for the photo
static UBOOL HiddenWeaponWas = 0;
// A bot's weapons put away for a pose of the arms (all its inventory attachments: the akimbo
// Assault Rifle's second gun is one of its own).
struct FStowed
{
	APawn*		Pawn;
	AActor*		Actor;
	UBOOL		Hidden;
};
static TArray<FStowed> Stowed;
static AActor* FlashLight = NULL;			// the flash's light, at the lens while a selfie has it
static UBOOL FlashOn = 0, MeterWanted = 0, Metered = 0;
static FLOAT MeterValue = 1.f;
static FLOAT FlashBright = SELFIE_FLASH_MAX;	// the flash's LightBrightness for this selfie
static FLOAT FlashK = 0.f;					// how dark the metered frame was: 0 (SELFIE_FLASH_DARK) .. 1 (SELFIE_FLASH_BLACK)
static DOUBLE FlashReady = 0;				// no photo before this: the flash faded in on everything
extern "C" float IOSCapture_FrameBrightness( int Width, int Height );	// (OpenGLRenderDevice.cpp)

// How strong the flash is for the metered frame's brightness.
// A pawn takes at most four lights (xPawn's dramatic lighting), the brightest and nearest first
// (UnRenderVisibility.cpp's CalcSortKey: nearness times LightBrightness), and the first one is
// made up to twice as strong over a second or so. A weak fill flash in a place full of lamps may
// not be among a pawn's four; the strong dark-scene flash, close to the group, normally comes first.
// The photos of one selfie may differ a little for that ramp; with the strengths here the faces
// stay under the clamp either way.
static void FlashFromMeter( FLOAT Meter )
{
	FlashK = Clamp( (SELFIE_FLASH_DARK - Meter) / (SELFIE_FLASH_DARK - SELFIE_FLASH_BLACK), 0.f, 1.f );
	FLOAT B = Meter >= SELFIE_FLASH_DARK ? SELFIE_FLASH_FILL : SELFIE_FLASH_MIN + (SELFIE_FLASH_MAX - SELFIE_FLASH_MIN) * FlashK;
	// (A light's colour is multiplied by the level's Brightness: UnRenderLight.cpp.)
	FLOAT LevelBright = PC && PC->Level ? Max( PC->Level->Brightness, 0.25f ) : 1.f;
	FlashBright = Clamp( B / LevelBright, 1.f, 255.f );
}

// The flash's light where the lens is now (made the first time).
static void PlaceFlash()
{
	ULevel* L = Level();
	if( !L )
		return;
	if( !FlashLight || FlashLight->bDeleteMe )
	{
		static UClass* LightClass = NULL;
		if( !LightClass )
		{
			LightClass = UObject::StaticLoadClass( AActor::StaticClass(), NULL, TEXT("XInterface.SpinnyWeap"), NULL, LOAD_NoWarn | LOAD_Quiet, NULL );
			if( LightClass )
				LightClass->AddToRoot();
		}
		FlashLight = LightClass ? L->SpawnActor( LightClass, NAME_None, CamLoc, FRotator(0,0,0), NULL, 1 ) : NULL;
		if( !FlashLight )
			return;
		FlashLight->SetDrawType( DT_None );
		FlashLight->LightType = LT_Steady;
		FlashLight->LightHue = 0;
		FlashLight->LightSaturation = 255;	// (white)
		FlashLight->bDynamicLight = 1;
		// Meshes fade a light new to them in, from nothing to full over 0.35 seconds, where BSP
		// takes it at once: the first photo waits for that, or the walls would be lit and the
		// group not. The same light moves on with the lens for the later photos.
		FlashReady = appSeconds() + SELFIE_FLASH_SETTLE;
	}
	FlashLight->LightBrightness = FlashBright;
	FlashLight->LightRadius = SELFIE_FLASH_RADIUS;
	L->FarMoveActor( FlashLight, CamLoc, 0, 1 );
	FlashLight->bLightChanged = 1;
}

static void EndFlash()
{
	if( FlashLight && !FlashLight->bDeleteMe && Level() )
		Level()->DestroyActor( FlashLight );
	FlashLight = NULL;
	FlashOn = MeterWanted = Metered = 0;
	FlashK = 0.f;
}

static FLOAT SelfieYaw = 0;				// the lens looks this way (radians), at the player
static FLOAT SelfieFov = 0;				// its lens (0: the player's own)

static FVector Flat( FLOAT YawRad ) { return Dir( YawRad, 0.f ); }

static USkeletalMeshInstance* Skeleton( APawn* P )
{
	if( !P || !P->Mesh || !P->Mesh->IsA( USkeletalMesh::StaticClass() ) )
		return NULL;
	return Cast<USkeletalMeshInstance>( P->Mesh->MeshGetInstance( P ) );
}

static FPosed* Remember( APawn* P )
{
	for( INT i=0; i<Posed.Num(); i++ )
		if( Posed(i).Pawn == P )
			return &Posed(i);
	FPosed* R = new(Posed) FPosed;
	appMemzero( R, sizeof(FPosed) );
	R->Pawn = P;
	R->Location = P->Location;
	R->Rotation = P->Rotation;
	R->AmbientGlow = P->AmbientGlow;
	R->Spot = P->Location;
	USkeletalMeshInstance* Instance = Skeleton( P );
	R->Ch1Alpha = Instance ? Instance->GetBlendAlpha( 1 ) : 0.f;
	return R;
}

// The bones the poses of the arms set, by the names the characters' skeletons have (their
// ragdolls' KarmaData). Not the root, head or spines the pawn names in RootBone, HeadBone and
// SpineBone1/2: the torso's twist has those.
static const TCHAR* const PoseBones[] =
{
	TEXT("Bip01 L UpperArm"), TEXT("Bip01 L Forearm"), TEXT("Bip01 L Hand"),
	TEXT("Bip01 R UpperArm"), TEXT("Bip01 R Forearm"), TEXT("Bip01 R Hand"),
	TEXT("Bip01 Spine"),
};
enum { BONE_UPPER, BONE_FORE, BONE_HAND };
#define BONE_SPINE	6

// One of an arm's bones: Side -1 the left arm, +1 the right.
static FName PoseBone( INT Side, INT Which )
{
	return FName( PoseBones[(Side > 0 ? 3 : 0) + Which] );
}

static UBOOL IsPoseBone( FName Name )
{
	for( INT k=0; k<ARRAY_COUNT(PoseBones); k++ )
		if( Name == FName( PoseBones[k] ) )
			return 1;
	return 0;
}

// The poses' bone controllers taken off (only ours, by name: a weapon's own, such as the akimbo
// Assault Rifle's on 'lfarm', stay).
static void ClearBody( USkeletalMeshInstance* Instance )
{
	if( !Instance )
		return;
	for( INT t=Instance->WorldSpacers.Num()-1; t>=0; t-- )
		if( IsPoseBone( Instance->WorldSpacers(t).BoneName ) )
			Instance->WorldSpacers.Remove( t );
	for( INT t=Instance->Directors.Num()-1; t>=0; t-- )
		if( IsPoseBone( Instance->Directors(t).BoneName ) )
			Instance->Directors.Remove( t );
	Instance->LastGTicks = 0;
}

// A bot's weapons hidden (a pose of the arms has no hand free for them).
static void Stow( APawn* P )
{
	for( INT a=0; a<P->Attached.Num(); a++ )
	{
		AActor* A = P->Attached(a);
		if( !A || A->bDeleteMe || !A->IsA( AInventoryAttachment::StaticClass() ) )
			continue;
		UBOOL Known = 0;
		for( INT s=0; s<Stowed.Num(); s++ )
			Known |= Stowed(s).Actor == A;
		if( !Known )
		{
			FStowed* S = new(Stowed) FStowed;
			S->Pawn = P;
			S->Actor = A;
			S->Hidden = A->bHidden;
		}
		A->bHidden = 1;
	}
}

// ... and back (P NULL: everyone's).
static void Unstow( APawn* P )
{
	for( INT s=Stowed.Num()-1; s>=0; s-- )
	{
		if( P && Stowed(s).Pawn != P )
			continue;
		AActor* A = Stowed(s).Actor;
		if( A && !A->bDeleteMe )
			A->bHidden = Stowed(s).Hidden;
		Stowed.Remove( s );
	}
}

// Everyone's AmbientGlow for the photo: a little light on the faces, a little more with the flash
// in the dark. Only a little: it lights from all round and would flatten the faces the flash
// shades by their angle to it; it fills the sides turned away, as a flash's bounce does. Never
// 255, which pulses; a de-resing pawn's 254 is kept.
// The engine keeps a pawn's render data (the leaves it is in, which decide whether it is drawn
// and which lights it takes, and its ambient light with AmbientGlow) until it moves the pawn
// itself, which it doesn't while the game is held: ClearRenderData has it worked out afresh for
// the next frame, where the pawn now is.
static void Glow( FPosed& R )
{
	APawn* P = R.Pawn;
	BYTE G = SELFIE_FLASH_GLOW + (FlashOn ? (BYTE)appRound( SELFIE_FLASH_GLOW_ADD * FlashK ) : 0);
	P->AmbientGlow = Max<BYTE>( R.AmbientGlow, G );
	P->ClearRenderData();
}

static void PutBack()
{
	for( INT i=0; i<Posed.Num(); i++ )
	{
		APawn* P = Posed(i).Pawn;
		if( !P || P->bDeleteMe )
			continue;
		USkeletalMeshInstance* Instance = Skeleton( P );
		if( Instance )
		{
			// The poses' bone controllers off, the upper body's channel back as it was. (The
			// torso's twist, let go by HoldPose, is set again by the pawn's next tick.)
			ClearBody( Instance );
			Instance->SetBlendAlpha( 1, Posed(i).Ch1Alpha );
			Instance->LastGTicks = 0;
		}
		P->Location = Posed(i).Location;
		P->Rotation = Posed(i).Rotation;
		P->AmbientGlow = Posed(i).AmbientGlow;
		P->ClearRenderData();
	}
	Posed.Empty();
	Unstow( NULL );
	if( HiddenWeapon && !HiddenWeapon->bDeleteMe )
		HiddenWeapon->bHidden = HiddenWeaponWas;
	HiddenWeapon = NULL;
	SelfieFov = 0;
}

// A pose held: the sequence at a point of it; the body's twist toward where it last aimed let go
// (the turn here is the whole body's).
static UBOOL HoldPose( APawn* P, FName Sequence, FLOAT Frame )
{
	USkeletalMeshInstance* Instance = Skeleton( P );
	if( !Instance || Sequence == NAME_None )
		return 0;
	if( !Instance->AnimForcePose( Sequence, Frame, 0.f, 0 ) )
		return 0;
	Instance->SetBoneRotation( P->RootBone, FRotator(0,0,0), 0, 0.f );
	Instance->SetBoneDirection( P->HeadBone, FRotator(0,0,0), FVector(0,0,0), 0.f, 0 );
	Instance->SetBoneDirection( P->SpineBone1, FRotator(0,0,0), FVector(0,0,0), 0.f, 0 );
	Instance->SetBoneDirection( P->SpineBone2, FRotator(0,0,0), FVector(0,0,0), 0.f, 0 );
	// The upper body's channel let go too: xPawn plays firing, and the weapon's idle after it, on
	// channel 1 at full weight from the spine up, which kept the arms and chest of anyone who had
	// just fired in that pose (held, the game never fades it). PutBack puts it back.
	Instance->SetBlendAlpha( 1, 0.f );
	Instance->LastGTicks = 0;
	return 1;
}

/*-----------------------------------------------------------------------------
	Poses of the arms: arms crossed, hands on hips, an arm round the player's
	shoulder. The pawn's rest pose, and on it each arm's bones turned to
	ways in the world (SetBoneDirection in world space, as the akimbo
	Assault Rifle aims its forearm: a bone points along its X axis, and the
	rotator's roll turns it about that). A skeleton without the bones, or
	whose bones don't point that way, gets a gesture instead.
-----------------------------------------------------------------------------*/

// The body's ways: forward, to its right, up.
struct FBodyAxes
{
	FVector F, Rt, U;
};

static FBodyAxes AxesOf( APawn* P )
{
	FCoords C = GMath.UnitCoords / P->Rotation;
	FBodyAxes A;
	A.F = C.XAxis;
	A.Rt = C.YAxis;
	A.U = FVector( 0, 0, 1 );
	return A;
}

// An arm's three ways (upper arm, forearm, hand) and the forearm's and hand's rolls.
struct FArmWays
{
	FVector Upper, Fore, Hand;
	INT ForeRoll, HandRoll;
};

static FArmWays Crossed( const FBodyAxes& A, INT Side )
{
	FVector Out = A.Rt * (FLOAT)Side;
	FArmWays W;
	W.Upper = A.U * -0.80f + A.F * 0.45f + Out * 0.20f;
	// (The right forearm a little higher, over the left.)
	W.Fore = Out * -0.90f + A.F * 0.30f + A.U * (Side < 0 ? 0.20f : 0.35f);
	W.Hand = -Out + A.F * 0.15f;
	W.ForeRoll = W.HandRoll = Side * 16384;
	return W;
}

static FArmWays OnHip( const FBodyAxes& A, INT Side )
{
	FVector Out = A.Rt * (FLOAT)Side;
	FArmWays W;
	W.Upper = A.U * -0.70f + Out * 0.60f - A.F * 0.25f;
	W.Fore = A.U * -0.55f - Out * 0.80f + A.F * 0.10f;
	W.Hand = A.U * -0.30f - Out * 0.55f - A.F * 0.50f;	// (the fingers round toward the back)
	W.ForeRoll = Side * 16384;
	W.HandRoll = Side * 16384 + 16384;
	return W;
}

static UBOOL Aim( USkeletalMeshInstance* Instance, FName Bone, const FVector& Way, INT Roll )
{
	FRotator R = Way.SafeNormal().Rotation();
	R.Roll = Roll;
	return Instance->SetBoneDirection( Bone, R, FVector(0,0,0), 1.f, 1 );
}

// One arm set (a missing hand bone left as it is; a missing arm bone, no pose).
static UBOOL Arm( USkeletalMeshInstance* Instance, INT Side, const FArmWays& W )
{
	if( !Aim( Instance, PoseBone( Side, BONE_UPPER ), W.Upper, 0 ) || !Aim( Instance, PoseBone( Side, BONE_FORE ), W.Fore, W.ForeRoll ) )
		return 0;
	Aim( Instance, PoseBone( Side, BONE_HAND ), W.Hand, W.HandRoll );
	return 1;
}

// The arm toward the player round their shoulder: the hand on the back of their shoulders, by the
// neck; the elbow found from the arm's own lengths in the rest pose (two bones reaching a point),
// bent down and back. Upper: the way the upper arm was set.
static UBOOL ArmRound( USkeletalMeshInstance* Instance, const FBodyAxes& A, INT Side, APawn* Them, FVector& Upper )
{
	USkeletalMeshInstance* TheirInstance = Skeleton( Them );
	INT a = Instance->MatchRefBone( PoseBone( Side, BONE_UPPER ) );
	INT b = Instance->MatchRefBone( PoseBone( Side, BONE_FORE ) );
	INT c = Instance->MatchRefBone( PoseBone( Side, BONE_HAND ) );
	INT Neck = TheirInstance ? TheirInstance->MatchRefBone( FName( TEXT("Bip01 Neck") ) ) : -1;
	if( a < 0 || b < 0 || Neck < 0 )
		return 0;
	FVector S = Instance->GetBoneCoords( a ).Origin, Elbow = Instance->GetBoneCoords( b ).Origin;
	FLOAT L1 = (Elbow - S).Size(), L2 = c >= 0 ? (Instance->GetBoneCoords( c ).Origin - Elbow).Size() : L1;
	if( L1 < 1.f || L2 < 1.f )
		return 0;
	FVector TheirF = (GMath.UnitCoords / Them->Rotation).XAxis;
	FVector T = TheirInstance->GetBoneCoords( Neck ).Origin + A.U * SELFIE_HUG_UP - TheirF * SELFIE_HUG_BEHIND;
	FLOAT D = (T - S).Size();
	if( D < 1.f )
		return 0;
	FVector Dn = (T - S) / D;
	D = Clamp( D, Abs( L1 - L2 ) + 1.f, L1 + L2 - 1.f );	// (out of reach: as far as the arm goes)
	T = S + Dn * D;
	FLOAT Along = (L1 * L1 - L2 * L2 + D * D) / (2.f * D);
	FLOAT Out = appSqrt( Max( L1 * L1 - Along * Along, 0.f ) );
	FVector Bend = -A.U - A.F * 0.3f;
	Bend = (Bend - Dn * (Bend | Dn)).SafeNormal();
	FVector E = S + Dn * Along + Bend * Out;
	Upper = E - S;
	if( !Aim( Instance, PoseBone( Side, BONE_UPPER ), Upper, 0 ) || !Aim( Instance, PoseBone( Side, BONE_FORE ), T - E, Side * 16384 ) )
		return 0;
	Aim( Instance, PoseBone( Side, BONE_HAND ), (T - E).SafeNormal() - A.U * 0.6f, Side * 16384 );
	return 1;
}

// Whether the elbow went where the upper arm was aimed (the bones point along X on this skeleton).
static UBOOL ArmFollows( USkeletalMeshInstance* Instance, INT Side, const FVector& Upper )
{
	INT a = Instance->MatchRefBone( PoseBone( Side, BONE_UPPER ) ), b = Instance->MatchRefBone( PoseBone( Side, BONE_FORE ) );
	if( a < 0 || b < 0 )
		return 0;
	Instance->LastGTicks = 0;
	FVector Got = (Instance->GetBoneCoords( b ).Origin - Instance->GetBoneCoords( a ).Origin).SafeNormal();
	return (Got | Upper.SafeNormal()) > 0.8f;
}

static TArray<UMesh*> NoBodyMeshes;		// skeletons the poses of the arms didn't work on

// R's pose of the arms (R.Body), on the rest pose; 0 if it can't be had (nothing of it left on).
static UBOOL PoseBody( FPosed& R, APawn* Me )
{
	APawn* P = R.Pawn;
	USkeletalMeshInstance* Instance = Skeleton( P );
	if( !Instance || NoBodyMeshes.FindItemIndex( P->Mesh ) != INDEX_NONE || !HoldPose( P, P->IdleRestAnim, 0.f ) )
		return 0;
	FBodyAxes A = AxesOf( P );
	INT CheckSide = -1;
	FVector CheckWay( 0, 0, 0 );
	UBOOL Ok;
	if( R.Body == BODY_HUG )
	{
		// The arm on the player's side round them, the other hand on the hip (both arms set: an
		// akimbo Assault Rifle's own aim of the left forearm would hold it out otherwise).
		INT Side = ((Me->Location - P->Location) | A.Rt) > 0.f ? 1 : -1;
		Ok = ArmRound( Instance, A, Side, Me, CheckWay ) && Arm( Instance, -Side, OnHip( A, -Side ) );
		CheckSide = Side;
		if( Ok )
			Instance->SetBoneRotation( FName( PoseBones[BONE_SPINE] ), FRotator( Side * SELFIE_HUG_LEAN, 0, 0 ), 0, 1.f );
	}
	else
	{
		FArmWays L = R.Body == BODY_CROSSED ? Crossed( A, -1 ) : OnHip( A, -1 );
		FArmWays Rt = R.Body == BODY_CROSSED ? Crossed( A, 1 ) : OnHip( A, 1 );
		Ok = Arm( Instance, -1, L ) && Arm( Instance, 1, Rt );
		CheckWay = L.Upper;
	}
	if( Ok && !ArmFollows( Instance, CheckSide, CheckWay ) )
	{
		debugf( TEXT("iOS: selfie: the poses of the arms don't fit %s's skeleton; gestures only"), P->Mesh->GetName() );
		NoBodyMeshes.AddItem( P->Mesh );
		Ok = 0;
	}
	if( !Ok )
	{
		ClearBody( Instance );
		return 0;
	}
	Instance->LastGTicks = 0;
	return 1;
}

// One of the four gestures (TauntAnims 0..3: point, beckon, halt, cheer), or now and then a taunt.
static FName Gesture( APawn* P, INT Which = -1 )
{
	INT Count = P->TauntAnims.Num();
	if( !Count )
		return NAME_None;
	if( Which >= 0 && Which < Count )
		return P->TauntAnims(Which);
	if( Count > 4 && Rand01() < 0.3f )
		return P->TauntAnims(4 + appRand() % (Count - 4));
	return P->TauntAnims(appRand() % Min( Count, 4 ));
}

// The floor under a place, someone of this height standing on it there (0 if there is no floor
// near the player's, or the way from the player's head to it is blocked).
static UBOOL Stand( const FVector& Spot, APawn* P, FVector& Out )
{
	APawn* Me = Player();
	ULevel* L = Level();
	if( !L || !Sees( Head( Me ), Spot + FVector( 0, 0, Me->BaseEyeHeight ) ) )
		return 0;
	FVector Top = Spot + FVector( 0, 0, 60.f ), Bottom = Spot - FVector( 0, 0, 200.f );
	FCheckResult Hit(1.f);
	if( L->SingleLineCheck( Hit, NULL, Bottom, Top, TRACE_World ) )
		return 0;
	FLOAT FloorZ = Hit.Location.Z;
	if( Abs( FloorZ - (Me->Location.Z - Me->CollisionHeight) ) > 70.f )
		return 0;
	Out = FVector( Spot.X, Spot.Y, FloorZ + P->CollisionHeight );
	return 1;
}

// The group's places (to the lens's right of the player, away from the lens), nearest first.
static const FLOAT GroupPlaces[][2] =
{
	{ -72.f, 18.f }, { 72.f, 18.f },							// the front row, beside the player
	{ -38.f, 105.f }, { 38.f, 105.f }, { -112.f, 98.f }, { 112.f, 98.f },	// the second row
	{ 0.f, 185.f }, { -78.f, 190.f }, { 78.f, 190.f },			// the back
};

// Who is in it: the nearest bots, each put in the next place that has a floor and can be seen.
static void Gather()
{
	APawn* Me = Player();
	FVector Away = Flat( SelfieYaw ), Right = Flat( SelfieYaw + PI * 0.5f );
	// The bots by distance.
	TArray<APawn*> Bots;
	for( AController* C = PC->Level->ControllerList; C; C = C->nextController )
	{
		APawn* P = C->Pawn;
		if( !P || P == Me || P->bDeleteMe || P->bHidden || P->Health <= 0 || P->IsA( AVehicle::StaticClass() ) || !Skeleton( P ) )
			continue;
		if( (P->Location - Me->Location).Size() > SELFIE_GATHER_RANGE || !Sees( Head( Me ), Head( P ) ) )
			continue;
		INT At = 0;
		while( At < Bots.Num() && (Bots(At)->Location - Me->Location).SizeSquared() < (P->Location - Me->Location).SizeSquared() )
			At++;
		Bots.Insert( At );
		Bots(At) = P;
	}
	INT Next = 0;
	for( INT b=0; b<Bots.Num() && Posed.Num() <= SELFIE_MAX_PEOPLE; b++ )
	{
		APawn* P = Bots(b);
		for( ; Next < ARRAY_COUNT(GroupPlaces); Next++ )
		{
			FLOAT Lat = GroupPlaces[Next][0] + (Rand01() - 0.5f) * 16.f, Depth = GroupPlaces[Next][1] + (Rand01() - 0.5f) * 14.f;
			FVector Spot;
			if( !Stand( Me->Location + Away * Depth + Right * Lat, P, Spot ) )
				continue;
			FPosed* R = Remember( P );
			R->Lateral = Lat;
			R->Depth = Depth;
			R->Spot = Spot;
			P->Location = Spot;
			P->ClearRenderData();
			Next++;
			break;
		}
		if( Next >= ARRAY_COUNT(GroupPlaces) )
			break;
	}
	// One selfie in a few: a photobomber pops up at the edge of the photo, near the lens: the
	// nearest bot left out of the group.
	if( Rand01() < SELFIE_PHOTOBOMB_CHANCE )
		for( INT b=0; b<Bots.Num(); b++ )
		{
			UBOOL InIt = 0;
			for( INT i=0; i<Posed.Num(); i++ )
				InIt |= Posed(i).Pawn == Bots(b);
			if( InIt )
				continue;
			FLOAT Side = Rand01() < 0.5f ? -1.f : 1.f;
			FVector Spot;
			if( Stand( Me->Location - Away * 50.f + Right * (Side * 95.f), Bots(b), Spot ) )
			{
				FPosed* R = Remember( Bots(b) );
				R->Lateral = Side * 95.f;
				R->Depth = -50.f;
				R->Photobomber = 1;
				R->Spot = Spot;
				Bots(b)->Location = Spot;
				Bots(b)->ClearRenderData();
			}
			break;
		}
}

// The camera for this shot: out at arm's length toward the lens's side, now and then higher or
// lower and tilted, looking at the middle of everyone's heads; a lens wide enough for them all.
static UBOOL PlaceSelfie( INT Shot )
{
	APawn* Me = Player();
	FVector H = Head( Me );
	FLOAT Lift = 12.f;
	FLOAT Roll = 0.f;
	FLOAT R = Rand01();
	if( R < SELFIE_HIGH_CHANCE )
		Lift = 48.f;
	else if( R < SELFIE_HIGH_CHANCE + SELFIE_LOW_CHANCE )
		Lift = -14.f;
	if( Rand01() < SELFIE_TILT_CHANCE )
		Roll = (Rand01() - 0.5f) * 2.f * 6.f;
	FVector Want = H - Flat( SelfieYaw ) * SELFIE_ARM + Flat( SelfieYaw + PI * 0.5f ) * (Shot & 1 ? 18.f : -18.f) + FVector( 0, 0, Lift );
	FLOAT Room = Clear( H, Want );
	if( Room < 50.f )
		return 0;
	CamLoc = H + (Want - H) * ((Room - 8.f) / (Want - H).Size());
	// The middle of the heads.
	FVector Middle = H;
	for( INT i=1; i<Posed.Num(); i++ )
		Middle += Head( Posed(i).Pawn );
	Middle /= (FLOAT)Posed.Num();
	CamRot = Look( Middle - FVector( 0, 0, 10.f ) - CamLoc );
	CamRot.Roll = appRound( Roll * 65536.f / 360.f );
	// The lens: everyone's head well inside, at least the player's view's.
	FVector Ahead = CamRot.Vector();
	FLOAT Widest = 0.f;
	for( INT i=0; i<Posed.Num(); i++ )
	{
		FVector To = Head( Posed(i).Pawn ) - CamLoc;
		FLOAT Along = Max( To | Ahead, 1.f );
		Widest = Max( Widest, appAtan( (To - Ahead * Along).Size() / Along ) );
	}
	SelfieFov = Clamp( (FLOAT)(2.f * Widest * 1.35f * 180.f / PI), EyeFov, 115.f );
	CamOn = 1;
	return 1;
}

// Everyone posed afresh for a photo.
static void PoseSelfie()
{
	APawn* Me = Player();
	FVector Away = Flat( SelfieYaw ), Right = Flat( SelfieYaw + PI * 0.5f );
	FLOAT Rare = Rand01() < SELFIE_RARE_CHANCE ? Rand01() : -1.f;	// < 0.5: all point at the player; else one faces away
	INT Odd = Posed.Num() > 2 ? 1 + appRand() % (Posed.Num() - 1) : -1;
	for( INT i=0; i<Posed.Num(); i++ )
	{
		FPosed& R = Posed(i);
		APawn* P = R.Pawn;
		// Each photo from the start: back in their place standing, the arms let go, the weapons out.
		P->Location = R.Spot;
		R.Crouch = 0;
		R.Body = BODY_GESTURE;
		ClearBody( Skeleton( P ) );
		if( P != Me )
			Unstow( P );
		FLOAT Yaw = Look( CamLoc - P->Location ).Yaw * 2.f * PI / 65536.f;
		FName Pose;
		FLOAT Frame = 0.4f + 0.25f * Rand01();
		if( P == Me )
		{
			// The phone arm out to the lens (the point gesture), turned a little away from it; or the
			// weapon shown off.
			UBOOL ShowWeapon = Rand01() < SELFIE_WEAPON_CHANCE;
			Pose = ShowWeapon ? Gesture( P, 3 ) : Gesture( P, 0 );
			Yaw += 0.35f;
			if( HiddenWeapon )
				HiddenWeapon->bHidden = ShowWeapon ? HiddenWeaponWas : 1;
		}
		else
		{
			if( Rare >= 0.f && Rare < 0.5f )
			{
				// Everyone points at the player.
				Yaw = Look( Me->Location - P->Location ).Yaw * 2.f * PI / 65536.f;
				Pose = Gesture( P, 0 );
			}
			else if( Rare >= 0.5f && i == Odd )
			{
				// Didn't get the memo.
				Yaw += PI;
				Pose = Gesture( P );
			}
			else
			{
				// Now and then a pose of the arms instead of a gesture: an arm round the player's
				// shoulder (the front row, beside the player), arms crossed, hands on hips.
				if( !R.Photobomber )
				{
					FLOAT Hug = R.Depth < 50.f ? SELFIE_HUG_CHANCE : 0.f, r = Rand01();
					R.Body = r < Hug ? BODY_HUG
						: r < Hug + SELFIE_CROSSED_CHANCE ? BODY_CROSSED
						: r < Hug + SELFIE_CROSSED_CHANCE + SELFIE_HIPS_CHANCE ? BODY_HIPS
						: BODY_GESTURE;
				}
				FVector Spot;
				if( R.Body == BODY_HUG && Stand( Me->Location + Away * R.Depth + Right * (R.Lateral < 0.f ? -SELFIE_HUG_LATERAL : SELFIE_HUG_LATERAL), P, Spot ) )
				{
					// Up against the player, facing the lens, turned a little toward them.
					P->Location = Spot;
					Yaw = Look( CamLoc - P->Location ).Yaw * 2.f * PI / 65536.f;
					Yaw += ((Me->Location - P->Location) | Flat( Yaw + PI * 0.5f )) > 0.f ? 0.12f : -0.12f;
				}
				else
				{
					if( R.Body == BODY_HUG )
						R.Body = BODY_GESTURE;
					if( Rand01() < SELFIE_TURN_CHANCE )
						Yaw += (Rand01() - 0.5f) * 2.f * 0.6f;
					else
						Yaw += (Rand01() - 0.5f) * 2.f * 0.12f;
				}
				Pose = R.Photobomber ? Gesture( P, 4 ) : Gesture( P );
			}
		}
		P->Rotation = FRotator( 0, appRound( Yaw * 65536.f / (2.f * PI) ), 0 );
		if( R.Body != BODY_GESTURE && !PoseBody( R, Me ) )
		{
			R.Body = BODY_GESTURE;
			P->Location = R.Spot;
		}
		if( R.Body != BODY_GESTURE )
			Stow( P );
		else
		{
			// Some of the front row crouch (their place lower by what crouching takes off).
			if( P != Me && !R.Photobomber && R.Depth < 50.f && Rand01() < SELFIE_CROUCH_CHANCE && P->IdleCrouchAnim != NAME_None )
			{
				P->Location.Z -= P->CollisionHeight - P->CrouchHeight;
				R.Crouch = 1;
				Pose = P->IdleCrouchAnim;
				Frame = 0.f;
			}
			HoldPose( P, Pose, Frame );
		}
		Glow( R );
	}
}

static UBOOL SelfieBegin()
{
	APawn* Me = Player();
	if( !Me || !Skeleton( Me ) )
		return 0;
	Remember( Me );
	// The lens looks back at the player from where the player was looking; the way with the most
	// room for the camera if not there.
	FVector H = Head( Me );
	FLOAT EyeYaw = YawOf( EyeRot );
	static const FLOAT Turns[] = { 0.f, 0.7f, -0.7f, 1.4f, -1.4f, PI };
	SelfieYaw = EyeYaw + PI;
	FLOAT Best = -1.f;
	for( INT t=0; t<ARRAY_COUNT(Turns); t++ )
	{
		FLOAT Y = EyeYaw + PI + Turns[t];
		FLOAT Room = Clear( H, H - Flat( Y ) * SELFIE_ARM ) + 0.3f * Clear( H, H + Flat( Y ) * 200.f );
		if( Room > Best + 20.f )
		{
			Best = Room;
			SelfieYaw = Y;
		}
	}
	// The weapon put away (the third person one, in the player's hand).
	AWeapon* W = Me->Weapon;
	HiddenWeapon = W ? W->ThirdPersonActor : NULL;
	if( HiddenWeapon )
		HiddenWeaponWas = HiddenWeapon->bHidden;
	Gather();
	if( !PlaceSelfie( 0 ) )
		return 0;
	PoseSelfie();
	return 1;
}

/*-----------------------------------------------------------------------------
	The cinematic burst: the player's view, then four sweeping round the
	action.
-----------------------------------------------------------------------------*/

static FLOAT CineYaw[CINEMA_SHOTS];

static UBOOL CinemaBegin()
{
	APawn* Me = Player();
	FVector Ahead = EyeRot.Vector();
	APawn* Target = NULL;
	for( AController* C = PC->Level->ControllerList; C && !Target; C = C->nextController )
	{
		APawn* P = C->Pawn;
		if( !P || P == Me || P->bHidden )
			continue;
		FVector To = P->Location - EyeLoc;
		FLOAT D = To.Size();
		if( D < 1600.f && (To / Max( D, 1.f ) | Ahead) > 0.6f && Sees( EyeLoc, P->Location ) )
			Target = P;
	}
	FLOAT Start, Step;
	if( Target )
	{
		Focus = (Me->Location + Target->Location) * 0.5f + FVector( 0, 0, 20.f );
		OrbDist = Clamp( (Target->Location - Me->Location).Size() * 0.9f, 300.f, 900.f );
		Start = 60.f * PI / 180.f;
		Step = 30.f * PI / 180.f;
	}
	else
	{
		Focus = Me->Location + FVector( 0, 0, 20.f );
		OrbDist = 280.f;
		Start = 60.f * PI / 180.f;
		Step = 40.f * PI / 180.f;
	}
	// The side with the most room.
	FLOAT EyeYaw = YawOf( EyeRot ), Room[2] = { 0, 0 };
	for( INT Side=0; Side<2; Side++ )
		for( INT i=0; i<4; i++ )
		{
			FLOAT Y = EyeYaw + (Side ? -1.f : 1.f) * (Start + Step * i);
			Room[Side] += Min( Clear( Focus, Focus - Dir( Y, 0.f ) * OrbDist ), OrbDist );
		}
	FLOAT Sign = Room[0] >= Room[1] ? 1.f : -1.f;
	for( INT i=0; i<4; i++ )
		CineYaw[i + 1] = EyeYaw + Sign * (Start + Step * i);
	OrbPitch = 0.3f;
	CamZoom = 1.f;
	return 1;
}

static void CinemaPlace( INT Shot )
{
	if( Shot == 0 )
	{
		// What the player saw, without the weapon (nor the inside of the player's head).
		CamLoc = EyeLoc;
		CamRot = EyeRot;
		HidePlayer = 1;
		CamOn = 1;
		return;
	}
	HidePlayer = 0;
	OrbYaw = CineYaw[Shot];	// (PlaceOrbit looks along the orbit's yaw at the focus)
	PlaceOrbit();
}

/*-----------------------------------------------------------------------------
	Stages.
-----------------------------------------------------------------------------*/

static DOUBLE TPhotoAsked = 0, TBurstNext = 0;
static INT BurstCount = 0;
static UBOOL Burst = 0;

static void EndBurst()
{
	if( !Burst )
		return;
	Burst = 0;
	IOSPhotos_SetBatch(0);
}

static void EndStage()
{
	if( Stage == STAGE_FREEZE )
		IOSPhotos_FreezeShown(0);
	if( Stage == STAGE_SELFIE || Stage == STAGE_CINEMA )
		IOSPhotos_SetBatch(0);
	if( Stage != STAGE_NONE )
		IOSCapture_NoteFreeze( appSeconds() - TStage );
	Stage = STAGE_NONE;
	CamOn = 0;
	HidePlayer = 0;
	CamZoom = 1.f;
	EndFlash();
	PutBack();
	Hold( 0 );
}

extern "C" void IOSCamera_FreezeEnd(void)
{
	if( Stage != STAGE_FREEZE )
		return;
	IOSCapture_Cancel();
	EndStage();
}

extern "C" int IOSCamera_NumTaken(void) { return Taken; }
extern "C" int IOSCamera_Stage(void) { return Stage; }
extern "C" int IOSCamera_IsBusy(void) { return Stage != STAGE_NONE || Burst || IOSCapture_IsPending(); }

static void Abort()
{
	EndBurst();
	IOSCapture_Cancel();
	EndStage();
	TPhotoAsked = 0;
}

// Why not here (NULL: it can be had).
static const char* CantHere()
{
	if( !PC || !PC->Level || PC->Level->NetMode != NM_Standalone )
		return "offline";
	APawn* Me = PC->Pawn;
	if( !Me || Me->Health <= 0 || Me->IsA( AVehicle::StaticClass() ) || !Me->Mesh )
		return "here";
	return NULL;
}

static void Say( const char* Why, INT What )
{
	static const char* const Names[] = { "", "Selfies", "Action Freeze", "The cinematic burst" };
	char Msg[96];
	if( Why && !strcmp( Why, "offline" ) )
		snprintf( Msg, sizeof(Msg), "%s %s for offline matches", Names[What], What == STAGE_SELFIE ? "are" : "is" );
	else if( What == STAGE_SELFIE )
		snprintf( Msg, sizeof(Msg), "No room for a selfie here" );
	else
		snprintf( Msg, sizeof(Msg), "Can't freeze here" );
	IOSCamera_Message( Msg );
}

extern "C" void IOSCamera_Photo(void)
{
	if( Stage == STAGE_SELFIE || Stage == STAGE_CINEMA )
		return;
	// In Action Freeze: a clean photo of the view.
	INT Kinds = Stage == STAGE_FREEZE ? IOSCAPTURE_CLEAN : optKinds;
	if( IOSCapture_Request( Kinds, IOSCAPTURE_MODE_PHOTO ) )
		TPhotoAsked = appSeconds();
	else
		IOSCamera_Message("Still saving the last photo");
}

extern "C" void IOSCamera_Burst(void)
{
	if( Stage != STAGE_NONE || Burst )
		return;
	Burst = 1;
	BurstCount = 0;
	TBurstNext = appSeconds();
	IOSPhotos_SetBatch(1);
}

static UBOOL StartHeld( INT Which )
{
	EndBurst();
	if( Stage != STAGE_NONE )
		return 0;
	if( const char* Why = CantHere() )
	{
		Say( Why, Which );
		return 0;
	}
	if( Which != STAGE_FREEZE && !IOSCapture_HasRoom( IOSCAPTURE_CLEAN, 1 ) )
	{
		IOSCamera_Message("Still saving the last photo");
		return 0;
	}
	if( !EyeKnown )
		return 0;
	IOSCapture_Cancel();	// (a photo not taken yet would be of the held view)
	Stage = Which;
	TStage = appSeconds();
	Taken = 0;
	Asked = 0;
	TShown = TWaited = 0;
	UBOOL Ok = Which == STAGE_SELFIE ? SelfieBegin() : Which == STAGE_FREEZE ? FreezeBegin() : CinemaBegin();
	if( !Ok )
	{
		EndStage();
		Say( NULL, Which );
		return 0;
	}
	Hold( 1 );
	if( Which == STAGE_SELFIE )
	{
		Shots = optShots;
		if( Shots > 1 )
			IOSPhotos_SetBatch(1);
		// The flash: AUTO and ON once the first frame is metered (TickShots: how strong it is, and on
		// AUTO whether it fires); OFF none.
		EndFlash();
		if( optFlash != 2 )
			MeterWanted = 1;
	}
	if( Which == STAGE_CINEMA )
	{
		Shots = CINEMA_SHOTS;
		IOSPhotos_SetBatch(1);
		CinemaPlace(0);
	}
	if( Which == STAGE_FREEZE )
		IOSPhotos_FreezeShown(1);
	return 1;
}

extern "C" void IOSCamera_Selfie(void) { StartHeld( STAGE_SELFIE ); }
extern "C" void IOSCamera_Cinematic(void) { StartHeld( STAGE_CINEMA ); }

extern "C" void IOSCamera_Freeze(void)
{
	if( Stage == STAGE_FREEZE )
	{
		IOSCamera_FreezeEnd();
		return;
	}
	if( !optFreeze )
	{
		IOSCamera_Message("Action Freeze is off (CAMERA's options)");
		return;
	}
	StartHeld( STAGE_FREEZE );
}

// A selfie's or the cinematic burst's photos, one at a time as they are taken.
static void TickShots( DOUBLE Now )
{
	// The flash: wait for the first frame's metering (IOSCameraPresent); how dark it is sets the
	// flash's strength, and on AUTO whether it fires.
	if( Stage == STAGE_SELFIE && MeterWanted )
	{
		if( !Metered )
			return;
		MeterWanted = 0;
		FlashFromMeter( MeterValue );
		FlashOn = optFlash == 1 || MeterValue < SELFIE_FLASH_DARK;
		debugf( TEXT("iOS: selfie metered %.2f: flash %s (brightness %.0f)"), MeterValue, FlashOn ? TEXT("on") : TEXT("off"), FlashBright );
		if( FlashOn )
		{
			PlaceFlash();
			// The first photo's glow was set before it was known whether the flash fires.
			for( INT i=0; i<Posed.Num(); i++ )
				if( Posed(i).Pawn && !Posed(i).Pawn->bDeleteMe )
					Glow( Posed(i) );
		}
		return;	// (the light is in the next frame drawn)
	}
	if( TShown > 0 )
	{
		if( Now - TShown > CAM_SHOW_TIME )
			EndStage();
		return;
	}
	if( Asked )
	{
		if( IOSCapture_IsPending() )
		{
			if( Now - TWaited > CAM_GIVE_UP )
			{
				IOSCamera_Message("Couldn't take the photos");
				IOSCapture_Cancel();
				EndStage();
			}
			return;
		}
		Asked = 0;
		Taken++;
		if( Taken >= Shots )
		{
			TShown = Now;
			IOSPhotos_SetBatch(0);
			return;
		}
		if( Stage == STAGE_SELFIE )
		{
			PlaceSelfie( Taken );
			PoseSelfie();
			if( FlashOn )
				PlaceFlash();
		}
		else
			CinemaPlace( Taken );
		TWaited = 0;
	}
	// The first photo with the flash waits for it to fade in on the meshes (PlaceFlash).
	if( Stage == STAGE_SELFIE && FlashOn && Now < FlashReady )
		return;
	if( !IOSCapture_Request( IOSCAPTURE_CLEAN, Stage == STAGE_CINEMA ? IOSCAPTURE_MODE_BURST : IOSCAPTURE_MODE_SELFIE ) )
	{
		if( TWaited == 0 )
			TWaited = Now;
		if( Now - TWaited > CAM_GIVE_UP )
		{
			IOSCamera_Message("Couldn't take the photos");
			EndStage();
		}
		return;
	}
	TWaited = Now;
	Asked = 1;
}

// Once a frame (SDLTouchIOS.cpp): Play when a match is being played offline or online, no menu.
extern "C" void IOSCameraFrame( APlayerController* Player, UBOOL Play, INT LevelEpoch )
{
	static UBOOL Init = 0;
	static INT Epoch = -1;
	if( !Init )
	{
		Init = 1;
		IOSPhotos_Init();
	}
	if( Player != PC || LevelEpoch != Epoch )
	{
		// A new level (SDLTouchIOS.cpp's epoch: its player controller may come back at the old
		// one's address) or another player: whatever was going on is over. The old level's actors
		// (its controller and Pauser, the flash's light, the posed pawns, the weapon put away) were
		// freed with it, so they are dropped without being touched before Abort ends the rest.
		if( LevelEpoch != Epoch )
		{
			PC = NULL;
			FlashLight = NULL;
			Posed.Empty();
			Stowed.Empty();
			HiddenWeapon = NULL;
			Paused = 0;
		}
		if( Stage != STAGE_NONE || Burst )
			Abort();
		Paused = 0;
		Posed.Empty();
		Stowed.Empty();
		NoBodyMeshes.Empty();	// (the last level's meshes may be gone)
		HiddenWeapon = NULL;
		EyeKnown = 0;
		PC = Player;
		Epoch = LevelEpoch;
	}
	DOUBLE Now = appSeconds();
	if( !Play )
	{
		if( Stage != STAGE_NONE || Burst || IOSCapture_IsPending() )
			Abort();
		return;
	}
	if( Stage != STAGE_NONE && CantHere() )
	{
		IOSCapture_Cancel();
		EndStage();
	}
	if( TPhotoAsked > 0 && !IOSCapture_IsPending() )
		TPhotoAsked = 0;
	if( TPhotoAsked > 0 && Now - TPhotoAsked > CAM_PHOTO_TIMEOUT && Stage != STAGE_SELFIE && Stage != STAGE_CINEMA )
	{
		IOSCapture_Cancel();
		TPhotoAsked = 0;
	}
	if( Burst && Now >= TBurstNext )
	{
		if( BurstCount >= CAM_BURST_MAX )
			EndBurst();
		else if( IOSCapture_Request( IOSCAPTURE_CLEAN, IOSCAPTURE_MODE_BURST ) )
		{
			BurstCount++;
			TBurstNext = Now + CAM_BURST_GAP;
		}
	}
	if( Stage == STAGE_SELFIE || Stage == STAGE_CINEMA )
		TickShots( Now );
}

/*-----------------------------------------------------------------------------
	The frame (UGameEngine::Draw, OpenGLDrv's Present).
-----------------------------------------------------------------------------*/

static UBOOL FrameClean = 0, SavedHideHUD = 0, SavedBehindView = 0, SavedHidden = 0;
static AHUD* SavedHUD = NULL;
static UBOOL SavedCrosshair = 0;
static APawn* SavedCrosshairPawn = NULL;	// the pawn whose own crosshair a clean frame turned off
static UBOOL SavedSpecialCrosshair = 0;
static APawn* SavedPawn = NULL;
static INT LastW = 0, LastH = 0;

// The view about to be drawn: what the player sees is noted; a clean photo's frame hides the HUD;
// a stage's camera takes the view over.
extern "C" void IOSCameraView( UViewport* Viewport, AActor*& CameraActor, FVector& Location, FRotator& Rotation, FLOAT& Fov )
{
	APlayerController* P = Viewport ? Viewport->Actor : NULL;
	SavedHUD = NULL;
	SavedPawn = NULL;
	SavedCrosshairPawn = NULL;
	FrameClean = 0;
	if( !P || P != PC )
		return;
	if( Stage == STAGE_NONE )
	{
		EyeLoc = Location;
		EyeRot = Rotation;
		EyeFov = Fov;
		EyeKnown = 1;
	}
	FrameClean = Stage != STAGE_NONE || IOSCapture_WantsClean();
	if( FrameClean && P->myHUD )
	{
		SavedHUD = P->myHUD;
		SavedHideHUD = SavedHUD->bHideHUD;
		SavedHUD->bHideHUD = 1;
		// (The HUD draws the crosshair even hidden: HUD.PostRender's DrawInstructionGfx.)
		SavedCrosshair = SavedHUD->bCrosshairShow;
		SavedHUD->bCrosshairShow = 0;
		// A pawn with a crosshair of its own (Assault's turrets and fighters) draws it before the HUD
		// looks at bCrosshairShow (HudCDeathmatch's DrawCrosshair): that off too.
		SavedCrosshairPawn = SavedHUD->PawnOwner ? SavedHUD->PawnOwner : P->Pawn;
		if( SavedCrosshairPawn )
		{
			SavedSpecialCrosshair = SavedCrosshairPawn->bSpecialCrosshair;
			SavedCrosshairPawn->bSpecialCrosshair = 0;
		}
	}
	if( Stage != STAGE_NONE && CamOn )
	{
		Location = CamLoc;
		Rotation = CamRot;
		Fov = Stage == STAGE_SELFIE && SelfieFov > 0.f ? SelfieFov
			: 2.f * appAtan( appTan( EyeFov * PI / 360.f ) / Max( CamZoom, 1.f ) ) * 180.f / PI;
		CameraActor = P;
		SavedBehindView = P->bBehindView;
		P->bBehindView = 1;
		if( HidePlayer && P->Pawn )
		{
			SavedPawn = P->Pawn;
			SavedHidden = SavedPawn->bHidden;
			SavedPawn->bHidden = 1;
		}
	}
}

extern "C" void IOSCameraViewEnd( UViewport* Viewport )
{
	APlayerController* P = Viewport ? Viewport->Actor : NULL;
	if( SavedHUD )
	{
		SavedHUD->bHideHUD = SavedHideHUD;
		SavedHUD->bCrosshairShow = SavedCrosshair;
	}
	SavedHUD = NULL;
	if( SavedCrosshairPawn && !SavedCrosshairPawn->bDeleteMe )
		SavedCrosshairPawn->bSpecialCrosshair = SavedSpecialCrosshair;
	SavedCrosshairPawn = NULL;
	if( P && P == PC && Stage != STAGE_NONE && CamOn )
		P->bBehindView = SavedBehindView;
	if( SavedPawn )
		SavedPawn->bHidden = SavedHidden;
	SavedPawn = NULL;
}

// The frame as it goes to the screen (the window's framebuffer bound, all of it drawn).
extern "C" void IOSCameraPresent( int Width, int Height )
{
	LastW = Width;
	LastH = Height;
	// AUTO's flash: the selfie's first frame, as the lens sees it, how bright (TickShots decides).
	if( Stage == STAGE_SELFIE && MeterWanted && !Metered && CamOn )
	{
		MeterValue = IOSCapture_FrameBrightness( Width, Height );
		Metered = 1;
	}
	IOSCapture_FrameBegin( Width, Height );
	if( FrameClean )
		IOSCapture_AfterScene();
	else
		IOSCapture_AfterHud();
	FrameClean = 0;
}

extern "C" int IOSGame_LastPictureRect( int r[6] )
{
	if( LastW <= 0 || LastH <= 0 )
		return 0;
	r[0] = r[1] = 0;
	r[2] = r[4] = LastW;
	r[3] = r[5] = LastH;
	return 1;
}

#endif
