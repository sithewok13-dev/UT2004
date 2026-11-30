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

static int optKinds = IOSCAPTURE_CLEAN, optShots = 3, optFreeze = 1;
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

// The bots turned to the lens: put back when the stage ends.
struct FTurned { APawn* Pawn; FRotator Rotation; };
static TArray<FTurned> Turned;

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

static FRotator Look( const FVector& Direction )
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
	The selfie: the camera at arm's length, the player's character and the
	bots in view posed facing it.
-----------------------------------------------------------------------------*/

static FLOAT SelfieYaw = 0;

static void PoseIn( APawn* P, UBOOL Taunting )
{
	if( !P || !P->Mesh || !P->Mesh->IsA( USkeletalMesh::StaticClass() ) )
		return;
	USkeletalMeshInstance* Instance = Cast<USkeletalMeshInstance>( P->Mesh->MeshGetInstance( P ) );
	INT Count = P->TauntAnims.Num();
	if( !Instance || !Count )
		return;
	// The player: any taunt; the bots: one of the four gestures (point, beckon, halt, cheer).
	INT Pick = Taunting ? appRand() % Count : appRand() % Min( Count, 4 );
	if( Instance->AnimForcePose( P->TauntAnims(Pick), 0.35f + 0.3f * Rand01(), 0.f, 0 ) )
		Instance->LastGTicks = 0;
}

static void TurnToLens( APawn* P )
{
	FTurned* T = NULL;
	for( INT i=0; i<Turned.Num(); i++ )
		if( Turned(i).Pawn == P )
			T = &Turned(i);
	if( !T )
	{
		T = new(Turned) FTurned;
		T->Pawn = P;
		T->Rotation = P->Rotation;
	}
	FRotator R = Look( CamLoc - P->Location );
	P->Rotation = FRotator( 0, R.Yaw, 0 );
}

static void PutBack()
{
	for( INT i=0; i<Turned.Num(); i++ )
		if( Turned(i).Pawn && !Turned(i).Pawn->bDeleteMe )
			Turned(i).Pawn->Rotation = Turned(i).Rotation;
	Turned.Empty();
}

// The camera for this shot: in front of the player's face, a little up and to the side; the side
// with room. 0 if there is none.
static UBOOL PlaceSelfie( INT Shot )
{
	APawn* Me = Player();
	FVector H = Head( Me );
	static const FLOAT Turns[] = { 0.f, 0.6f, -0.6f, 1.2f, -1.2f, PI };
	for( INT t=0; t<ARRAY_COUNT(Turns); t++ )
	{
		FLOAT Yaw = SelfieYaw + Turns[t] + (Shot ? (Rand01() - 0.5f) * 0.5f : 0.f);
		FLOAT Arm = 120.f + 20.f * Rand01();
		FVector Want = H + Dir( Yaw, 0.f ) * Arm + Dir( Yaw + PI * 0.5f, 0.f ) * (20.f * (Shot & 1 ? -1.f : 1.f)) + FVector( 0, 0, 18.f );
		if( Clear( H, Want ) < (Want - H).Size() - 8.f )
			continue;
		CamLoc = Want;
		// Looking back at the face, the people behind in the shot too.
		CamRot = Look( H - FVector( 0, 0, 12.f ) - CamLoc );
		Me->Rotation = FRotator( 0, Look( CamLoc - Me->Location ).Yaw, 0 );
		CamOn = 1;
		return 1;
	}
	return 0;
}

static void PoseSelfie()
{
	APawn* Me = Player();
	PoseIn( Me, 1 );
	// The bots in the shot (behind the player, within range, seen by the lens) turn to it.
	FVector Lens = CamRot.Vector();
	for( AController* C = PC->Level->ControllerList; C; C = C->nextController )
	{
		APawn* P = C->Pawn;
		if( !P || P == Me || P->bHidden || P->IsA( AVehicle::StaticClass() ) )
			continue;
		FVector To = P->Location - CamLoc;
		FLOAT D = To.Size();
		if( D > SELFIE_RANGE || (To / Max( D, 1.f ) | Lens) < 0.75f || !Sees( CamLoc, P->Location ) )
			continue;
		TurnToLens( P );
		PoseIn( P, 0 );
	}
}

static UBOOL SelfieBegin()
{
	if( !Player() )
		return 0;
	SelfieYaw = YawOf( EyeRot );
	TurnToLens( Player() );	// (its rotation saved, to put back)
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
		Turned.Empty();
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
	}
	if( Stage != STAGE_NONE && CamOn )
	{
		Location = CamLoc;
		Rotation = CamRot;
		Fov = 2.f * appAtan( appTan( EyeFov * PI / 360.f ) / Max( CamZoom, 1.f ) ) * 180.f / PI;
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
		SavedHUD->bHideHUD = SavedHideHUD;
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
