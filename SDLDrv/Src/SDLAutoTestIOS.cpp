/*=============================================================================
	SDLAutoTestIOS.cpp: Autotest, an unattended run of the iOS app.

	Off unless the environment variable UT2004_AUTOTEST names a readable file
	(an absolute path, or one in the app's Documents folder); with it unset
	the only cost is the one getenv on the first frame. The simulator test
	starts the app with SIMCTL_CHILD_UT2004_AUTOTEST=<path>.

	The file is a script, one command a line, '#' starts a comment:
	  wait <seconds>          real seconds, the game going on meanwhile
	  cmd <console command>   the local player's console command (the viewport's
	                          Exec, as the console runs it: "open <url>" from the
	                          main menu, "addbots 3", "god")
	  mark <name>             "AUTOTEST MARK <name>" in the log and <name> as a new
	                          line of Documents/autotest-marks.txt, where the host
	                          takes a screenshot
	  state                   "AUTOTEST STATE map=.. pawn=.. health=.. viewtarget=..
	                          fps=.. players=.."
	  camera photo|selfie|freeze|end   the CAMERA, as its button's tap, hold and
	                          slide down do (IOSCamera.h); end: out of Action Freeze
	  flash on|off|auto       the selfie's flash (CAMERA's options)
	  perf <0-3>              the tray's PERF level
	  overlay hide|show       the touch controls off the screen, or back
	  quit                    "AUTOTEST DONE" and the app ends
	Each line run is logged as "AUTOTEST <line>", a failure as
	"AUTOTEST FAIL <reason>", and the script goes on. It runs on the game
	thread, from the per-frame touch hook (IOSTouchFrame), a line a frame;
	wait doesn't hold the frame loop. A cmd waits for a player controller
	(none while a level loads).

	The launcher's side (SDLLaunchIOS.cpp): no content question on the first
	launch, the game folder copied into Documents is taken. Here: the intro
	skipped to the main menu.
=============================================================================*/

#include "SDLDrv.h"

#if __IOS__

#pragma pack(push,8)
#include "IOSTouch.h"
#include "IOSCamera.h"
#pragma pack(pop)
#include <stdio.h>

// Frames shown (OpenGLRenderDevice.cpp).
extern "C" unsigned int GIOSPresents;

enum { AUTOTEST_UNKNOWN = 0, AUTOTEST_OFF, AUTOTEST_ON };
static INT GAutoTest = AUTOTEST_UNKNOWN;
static TArray<FString> GLines;
static INT GNext = 0;
static DOUBLE GWaitUntil = 0.0;
static UBOOL GOverlayHidden = 0;
static FILE* GMarks = NULL;
static UBOOL GDone = 0;

// The frame rate over the last second or so.
static DOUBLE GFpsStart = 0.0;
static unsigned int GFpsPresents = 0;
static FLOAT GFps = 0.f;

static void Say( const TCHAR* Line )
{
	GLog->Logf( TEXT("AUTOTEST %s"), Line );
	GLog->Flush();
}

static void Fail( const TCHAR* Reason )
{
	GLog->Logf( TEXT("AUTOTEST FAIL %s"), Reason );
	GLog->Flush();
}

// The Documents folder, with its '/' at the end.
static FString Documents()
{
	const char* Folder = SDL_GetUserFolder( SDL_FOLDER_DOCUMENTS );
	FString Path = Folder ? appFromAnsi( Folder ) : TEXT("");
	if( Path.Len() && Path.Right(1) != TEXT("/") )
		Path += TEXT("/");
	return Path;
}

static UBOOL Start()
{
	const char* Env = getenv( "UT2004_AUTOTEST" );
	if( !Env || !Env[0] )
		return 0;
	FString Path = appFromAnsi( Env );
	if( Path.Left(1) != TEXT("/") )
		Path = Documents() + Path;
	size_t Size = 0;
	char* Text = (char*)SDL_LoadFile( appToAnsi( *Path ), &Size );
	if( !Text )
	{
		debugf( TEXT("AUTOTEST off: can't read %s"), *Path );
		return 0;
	}
	// One command a line: a '#' and what follows it, the spaces round it, the empty lines left out.
	for( char* Line = Text; Line && *Line; )
	{
		char* End = strchr( Line, '\n' );
		if( End )
			*End = 0;
		if( char* Hash = strchr( Line, '#' ) )
			*Hash = 0;
		char* Back = Line + strlen( Line );
		while( Back > Line && (Back[-1] == ' ' || Back[-1] == '\t' || Back[-1] == '\r') )
			*--Back = 0;
		while( *Line == ' ' || *Line == '\t' )
			Line++;
		if( *Line )
			new(GLines) FString( appFromAnsi( Line ) );
		Line = End ? End + 1 : NULL;
	}
	SDL_free( Text );
	FString Marks = Documents() + TEXT("autotest-marks.txt");
	GMarks = fopen( appToAnsi( *Marks ), "w" );
	GLog->Logf( TEXT("AUTOTEST START %s (%i lines)"), *Path, GLines.Num() );
	if( !GMarks )
		Fail( *FString::Printf( TEXT("can't write %s"), *Marks ) );
	GLog->Flush();
	return 1;
}

extern "C" int IOSAutoTestOn( void )
{
	return GAutoTest == AUTOTEST_ON;
}

// The touch controls kept off the screen (overlay hide).
extern "C" int IOSAutoTestHidesOverlay( void )
{
	return GAutoTest == AUTOTEST_ON && GOverlayHidden;
}

static UBOOL IsClassNamed( UObject* Object, const TCHAR* Name )
{
	for( UClass* Class = Object ? Object->GetClass() : NULL; Class; Class = Class->GetSuperClass() )
		if( appStricmp( Class->GetName(), Name ) == 0 )
			return 1;
	return 0;
}

static void State( APlayerController* PC )
{
	ULevel* XLevel = PC ? PC->GetLevel() : NULL;
	const TCHAR* Map = XLevel && XLevel->GetOuter() ? XLevel->GetOuter()->GetName() : TEXT("none");
	APawn* Pawn = PC ? PC->Pawn : NULL;
	INT Players = 0;
	if( PC && PC->Level )
		for( AController* C = PC->Level->ControllerList; C; C = C->nextController )
			if( C->PlayerReplicationInfo )
				Players++;
	GLog->Logf( TEXT("AUTOTEST STATE map=%s pawn=%s health=%i viewtarget=%s fps=%.1f players=%i"),
		Map, Pawn ? TEXT("yes") : TEXT("no"), Pawn ? Pawn->Health : 0,
		PC && PC->ViewTarget ? PC->ViewTarget->GetClass()->GetName() : TEXT("none"), GFps, Players );
	GLog->Flush();
}

static void Camera( const TCHAR* What, APlayerController* PC )
{
	if( !PC || !PC->Pawn )
		Fail( TEXT("camera: no player in a level") );
	if( !appStricmp( What, TEXT("photo") ) )
	{
		if( IOSCamera_IsBusy() )
			Fail( TEXT("camera photo: the camera is busy") );
		IOSCamera_Photo();
	}
	else if( !appStricmp( What, TEXT("selfie") ) )
	{
		if( IOSCamera_IsBusy() )
			Fail( TEXT("camera selfie: the camera is busy") );
		IOSCamera_Selfie();
		if( IOSCamera_Stage() != 1 )
			Fail( TEXT("camera selfie: not started (offline, alive, on foot, and not saving?)") );
	}
	else if( !appStricmp( What, TEXT("freeze") ) )
	{
		if( !IOSCamera_GetFreezeOn() )
			Fail( TEXT("camera freeze: Action Freeze is off in CAMERA's options") );
		UBOOL Was = IOSCamera_IsFrozen();
		IOSCamera_Freeze();
		if( !Was && !IOSCamera_IsFrozen() )
			Fail( TEXT("camera freeze: not started") );
	}
	else if( !appStricmp( What, TEXT("end") ) )
	{
		if( !IOSCamera_IsFrozen() )
			Fail( TEXT("camera end: not in Action Freeze") );
		IOSCamera_FreezeEnd();
	}
	else
		Fail( *FString::Printf( TEXT("camera: unknown %s"), What ) );
}

// Runs one line; 0 if it has to wait for a later frame (a cmd with no player controller yet).
static UBOOL Run( USDLViewport* Viewport, const FString& Line, DOUBLE Now )
{
	APlayerController* PC = Viewport->Actor;
	const TCHAR* Str = *Line;
	if( ParseCommand( &Str, TEXT("CMD") ) )
	{
		if( !PC )
			return 0;
		Say( *Line );
		if( !*Str )
			Fail( TEXT("cmd: no command") );
		else if( !Viewport->Exec( Str, *GLog ) )
			Fail( *FString::Printf( TEXT("cmd: not understood: %s"), Str ) );
		return 1;
	}
	Say( *Line );
	if( ParseCommand( &Str, TEXT("WAIT") ) )
	{
		FLOAT Seconds = appAtof( Str );
		if( Seconds < 0.f || (Seconds == 0.f && Str[0] != '0') )
			Fail( *FString::Printf( TEXT("wait: not a number of seconds: %s"), Str ) );
		else
			GWaitUntil = Now + Seconds;
	}
	else if( ParseCommand( &Str, TEXT("MARK") ) )
	{
		GLog->Logf( TEXT("AUTOTEST MARK %s"), Str );
		GLog->Flush();
		if( GMarks )
		{
			fprintf( GMarks, "%s\n", appToAnsi( Str ) );
			fflush( GMarks );
		}
		else
			Fail( TEXT("mark: no marks file") );
	}
	else if( ParseCommand( &Str, TEXT("STATE") ) )
		State( PC );
	else if( ParseCommand( &Str, TEXT("CAMERA") ) )
		Camera( Str, PC );
	else if( ParseCommand( &Str, TEXT("FLASH") ) )
	{
		// IOSCamera.h: 0 AUTO, 1 ON, 2 OFF
		if( !appStricmp( Str, TEXT("on") ) )
			IOSCamera_SetFlash( 1 );
		else if( !appStricmp( Str, TEXT("off") ) )
			IOSCamera_SetFlash( 2 );
		else if( !appStricmp( Str, TEXT("auto") ) )
			IOSCamera_SetFlash( 0 );
		else
			Fail( *FString::Printf( TEXT("flash: not on, off or auto: %s"), Str ) );
	}
	else if( ParseCommand( &Str, TEXT("PERF") ) )
	{
		if( Str[0] >= '0' && Str[0] <= '3' && !Str[1] )
			IOSTouch_SetPerfMode( Str[0] - '0' );
		else
			Fail( *FString::Printf( TEXT("perf: not 0 to 3: %s"), Str ) );
	}
	else if( ParseCommand( &Str, TEXT("OVERLAY") ) )
	{
		if( !appStricmp( Str, TEXT("hide") ) )
		{
			GOverlayHidden = 1;
			IOSTouch_Hide();
		}
		else if( !appStricmp( Str, TEXT("show") ) )
			GOverlayHidden = 0;
		else
			Fail( *FString::Printf( TEXT("overlay: not hide or show: %s"), Str ) );
	}
	else if( ParseCommand( &Str, TEXT("QUIT") ) )
	{
		Say( TEXT("DONE") );
		GDone = 1;
		if( GMarks )
		{
			fclose( GMarks );
			GMarks = NULL;
		}
		GIsRequestingExit = 1;
	}
	else
		Fail( *FString::Printf( TEXT("unknown command: %s"), *Line ) );
	return 1;
}

// Once a frame, at the end of IOSTouchFrame (as the overlay's touches come after it).
void IOSAutoTestFrame( USDLViewport* Viewport, UBOOL InMenu )
{
	guard(IOSAutoTestFrame);
	if( GAutoTest == AUTOTEST_UNKNOWN )
		GAutoTest = Start() ? AUTOTEST_ON : AUTOTEST_OFF;
	if( GAutoTest != AUTOTEST_ON )
		return;

	DOUBLE Now = appSeconds();
	if( GFpsStart == 0.0 || Now < GFpsStart )
	{
		GFpsStart = Now;
		GFpsPresents = GIOSPresents;
	}
	else if( Now - GFpsStart >= 1.0 )
	{
		GFps = (FLOAT)((GIOSPresents - GFpsPresents) / (Now - GFpsStart));
		GFpsStart = Now;
		GFpsPresents = GIOSPresents;
	}

	// The intro (CinematicPlayer) skipped to the main menu, as a tap does; once each.
	static APlayerController* Skipped = NULL;
	APlayerController* PC = Viewport->Actor;
	if( PC && !InMenu && PC != Skipped && IsClassNamed( PC, TEXT("CinematicPlayer") ) )
	{
		Skipped = PC;
		Say( TEXT("skipping the intro") );
		Viewport->Exec( TEXT("SHOWMENU"), *GLog );
	}

	if( GDone || Now < GWaitUntil )
		return;
	if( GNext < GLines.Num() && Run( Viewport, GLines(GNext), Now ) )
		GNext++;
	if( GNext >= GLines.Num() && !GDone )
	{
		GDone = 1;
		Say( TEXT("END (no quit at the end of the script)") );
	}
	unguard;
}

#endif
