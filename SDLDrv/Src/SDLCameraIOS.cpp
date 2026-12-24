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
	    turns the bots in view to the lens (AnimForcePose; their rotations are
	    put back when it ends).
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

static UBOOL FreezeBegin()
{
	FindFocus();
	OrbYaw = YawOf( EyeRot );
	OrbPitch = 0.12f;
	// From behind the player's character, a little above and to one side, so they are in the
	// picture with what they were looking at (from their own eye they weren't).
	APawn* Me = Player();
	if( Me && (Focus - Me->Location).Size() > 1.f )
	{
		FVector ToFocus = Focus - Me->Location;
		ToFocus.Z = 0.f;
		OrbDist = Clamp( ToFocus.Size() + 190.f, 260.f, 1100.f );
		OrbYaw += 0.3f;
		OrbPitch = 0.28f;
	}
	DistStart = OrbDist;
	CamZoom = 1.f;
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
	photo. Everyone is lit a little for the flash. Nothing of it stays: the
	places, turns, light and weapon are put back when the selfie ends, and
	the game was held all along.
-----------------------------------------------------------------------------*/

#define SELFIE_MAX_PEOPLE		8
#define SELFIE_GATHER_RANGE		1000.f	// bots further than this (about 20 m), or out of sight, stay out of it
#define SELFIE_ARM				125.f	// the camera from the player's head
#define SELFIE_FLASH_GLOW		56		// everyone's AmbientGlow at least this (a little light on the faces, flash or not)
// The selfie's flash (the options: AUTO, ON, OFF): a white light at the lens, lighting the group
// and what is near them and falling off with distance, as a phone's flash does. On AUTO it fires
// when the picture is dark: the first frame of the selfie is metered (the middle of nine patches'
// brightness, 0..1) before the first photo.
#define SELFIE_FLASH_DARK		0.22f
#define SELFIE_FLASH_BRIGHT		230.f	// LightBrightness
#define SELFIE_FLASH_RADIUS		24.f	// LightRadius (about 625 units)
#define SELFIE_CROUCH_CHANCE	0.35f	// each of the front row
#define SELFIE_TURN_CHANCE		0.45f	// three quarters on
#define SELFIE_WEAPON_CHANCE	0.3f	// the player shows the weapon off
#define SELFIE_RARE_CHANCE		0.05f	// one photo in 20
#define SELFIE_PHOTOBOMB_CHANCE	0.17f	// one selfie in 6
#define SELFIE_HIGH_CHANCE		0.2f
#define SELFIE_LOW_CHANCE		0.15f
#define SELFIE_TILT_CHANCE		0.3f

// Everyone in it, and what to put back.
struct FPosed
{
	APawn*		Pawn;
	FVector		Location;
	FRotator	Rotation;
	BYTE		AmbientGlow;
	UBOOL		Crouch;
	UBOOL		Photobomber;
	FLOAT		Lateral, Depth;		// their place in the group (from the player: to the lens's right, away from it)
};
static TArray<FPosed> Posed;			// [0]: the player
static AActor* HiddenWeapon = NULL;		// the player's weapon in hand, put away for the photo
static UBOOL HiddenWeaponWas = 0;
static AActor* FlashLight = NULL;			// the flash's light, at the lens while a selfie has it
static UBOOL FlashOn = 0, MeterWanted = 0, Metered = 0;
static FLOAT MeterValue = 1.f;
extern "C" float IOSCapture_FrameBrightness( int Width, int Height );	// (OpenGLRenderDevice.cpp)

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
		FlashLight->bHidden = 0;	// (nothing to see: DT_None; a hidden actor's light isn't gathered)
		FlashLight->LightType = LT_Steady;
		FlashLight->LightBrightness = SELFIE_FLASH_BRIGHT;
		FlashLight->LightRadius = SELFIE_FLASH_RADIUS;
		FlashLight->LightHue = 0;
		FlashLight->LightSaturation = 255;	// (white)
		FlashLight->bDynamicLight = 1;
	}
	L->FarMoveActor( FlashLight, CamLoc, 0, 1 );
	FlashLight->bLightChanged = 1;
}

static void EndFlash()
{
	if( FlashLight && !FlashLight->bDeleteMe && Level() )
		Level()->DestroyActor( FlashLight );
	FlashLight = NULL;
	FlashOn = MeterWanted = Metered = 0;
}

static FLOAT SelfieYaw = 0;				// the lens looks this way (radians), at the player
static FLOAT SelfieFov = 0;				// its lens (0: the player's own)

static FVector Flat( FLOAT YawRad ) { return Dir( YawRad, 0.f ); }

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
	return R;
}

static void PutBack()
{
	for( INT i=0; i<Posed.Num(); i++ )
	{
		APawn* P = Posed(i).Pawn;
		if( !P || P->bDeleteMe )
			continue;
		P->Location = Posed(i).Location;
		P->Rotation = Posed(i).Rotation;
		P->AmbientGlow = Posed(i).AmbientGlow;
	}
	Posed.Empty();
	if( HiddenWeapon && !HiddenWeapon->bDeleteMe )
		HiddenWeapon->bHidden = HiddenWeaponWas;
	HiddenWeapon = NULL;
	SelfieFov = 0;
}

static USkeletalMeshInstance* Skeleton( APawn* P )
{
	if( !P || !P->Mesh || !P->Mesh->IsA( USkeletalMesh::StaticClass() ) )
		return NULL;
	return Cast<USkeletalMeshInstance>( P->Mesh->MeshGetInstance( P ) );
}

// A pose held: the sequence at a point of it; the body's twist toward where it last aimed let go
// (the turn here is the whole body's).
static void HoldPose( APawn* P, FName Sequence, FLOAT Frame )
{
	USkeletalMeshInstance* Instance = Skeleton( P );
	if( !Instance || Sequence == NAME_None )
		return;
	if( Instance->AnimForcePose( Sequence, Frame, 0.f, 0 ) )
	{
		Instance->SetBoneRotation( P->RootBone, FRotator(0,0,0), 0, 0.f );
		Instance->SetBoneDirection( P->HeadBone, FRotator(0,0,0), FVector(0,0,0), 0.f, 0 );
		Instance->SetBoneDirection( P->SpineBone1, FRotator(0,0,0), FVector(0,0,0), 0.f, 0 );
		Instance->SetBoneDirection( P->SpineBone2, FRotator(0,0,0), FVector(0,0,0), 0.f, 0 );
		Instance->LastGTicks = 0;
	}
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
			P->Location = Spot;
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
				Bots(b)->Location = Spot;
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
	FLOAT Rare = Rand01() < SELFIE_RARE_CHANCE ? Rand01() : -1.f;	// < 0.5: all point at the player; else one faces away
	INT Odd = Posed.Num() > 2 ? 1 + appRand() % (Posed.Num() - 1) : -1;
	for( INT i=0; i<Posed.Num(); i++ )
	{
		FPosed& R = Posed(i);
		APawn* P = R.Pawn;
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
				if( Rand01() < SELFIE_TURN_CHANCE )
					Yaw += (Rand01() - 0.5f) * 2.f * 0.6f;
				else
					Yaw += (Rand01() - 0.5f) * 2.f * 0.12f;
				Pose = R.Photobomber ? Gesture( P, 4 ) : Gesture( P );
			}
			// Some of the front row crouch (their place lower by what crouching takes off).
			UBOOL Crouch = !R.Photobomber && R.Depth < 50.f && Rand01() < SELFIE_CROUCH_CHANCE && P->IdleCrouchAnim != NAME_None;
			FLOAT Drop = P->CollisionHeight - P->CrouchHeight;
			if( Crouch != R.Crouch )
			{
				P->Location.Z += Crouch ? -Drop : Drop;
				R.Crouch = Crouch;
			}
			if( Crouch )
			{
				Pose = P->IdleCrouchAnim;
				Frame = 0.f;
			}
		}
		P->Rotation = FRotator( 0, appRound( Yaw * 65536.f / (2.f * PI) ), 0 );
		P->AmbientGlow = Max<BYTE>( R.AmbientGlow, SELFIE_FLASH_GLOW );
		HoldPose( P, Pose, Frame );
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
		// The flash: ON at once; AUTO once the first frame is metered (TickShots); OFF none.
		EndFlash();
		if( optFlash == 1 )
		{
			FlashOn = 1;
			PlaceFlash();
		}
		else if( optFlash == 0 )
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
	// AUTO's flash: wait for the first frame's metering (IOSCameraPresent), then fire if it's dark.
	if( Stage == STAGE_SELFIE && MeterWanted )
	{
		if( !Metered )
			return;
		MeterWanted = 0;
		FlashOn = MeterValue < SELFIE_FLASH_DARK;
		debugf( TEXT("iOS: selfie metered %.2f: flash %s"), MeterValue, FlashOn ? TEXT("on") : TEXT("off") );
		if( FlashOn )
			PlaceFlash();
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
extern "C" void IOSCameraFrame( APlayerController* Player, UBOOL Play )
{
	static UBOOL Init = 0;
	if( !Init )
	{
		Init = 1;
		IOSPhotos_Init();
	}
	if( Player != PC )
	{
		// Another player controller (a new level): whatever was going on is over.
		if( Stage != STAGE_NONE || Burst )
			Abort();
		Paused = 0;
		Posed.Empty();
		HiddenWeapon = NULL;
		EyeKnown = 0;
		PC = Player;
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
static APawn* SavedPawn = NULL;
static INT LastW = 0, LastH = 0;

// The view about to be drawn: what the player sees is noted; a clean photo's frame hides the HUD;
// a stage's camera takes the view over.
extern "C" void IOSCameraView( UViewport* Viewport, AActor*& CameraActor, FVector& Location, FRotator& Rotation, FLOAT& Fov )
{
	APlayerController* P = Viewport ? Viewport->Actor : NULL;
	SavedHUD = NULL;
	SavedPawn = NULL;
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
