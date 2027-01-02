/*=============================================================================
	SDLAutoTestLinux.cpp: Autotest for the Linux desktop build, an unattended
	run for measuring memory across map changes (ios/qa/tools/README.md).

	Off unless the environment variable UT2004_AUTOTEST names a readable file;
	with it unset the only cost is one getenv on the first frame. The script
	is the iOS Autotest's (SDLAutoTestIOS.cpp), one command a line, '#' starts
	a comment, without the iOS-only commands:
	  wait <seconds>          real seconds, the game going on meanwhile
	  cmd <console command>   the local player's console command
	  waitmap <map> [secs]    until the level named <map> is running, at most
	                          secs (default 180) real seconds, then a FAIL
	  mem <label>             "AUTOTEST MEM <label> rss=.. hwm=.. heap=..
	                          objects=.. textures=.. ..." (sizes in KB)
	  gc                      a garbage collection (OBJ GARBAGE), then
	                          malloc_trim, so the next rss is what is held
	  state                   "AUTOTEST STATE map=.. pawn=.. players=.. gametime=..
	                          realtime=.." (seconds)
	  quit                    "AUTOTEST DONE" and the game ends
	Each line run is logged as "AUTOTEST <line>", a failure as
	"AUTOTEST FAIL <reason>". It runs on the game thread, from the viewport's
	per-frame input update, a line a frame.
=============================================================================*/

#include "SDLDrv.h"

#if defined(__linux__) && !defined(__ANDROID__)

#include <stdio.h>
#include <malloc.h>

static INT GAutoTest = 0;	// 0 not known yet, 1 off, 2 on
static TArray<FString> GLines;
static INT GNext = 0;
static DOUBLE GWaitUntil = 0.0;
static UBOOL GDone = 0;
static FString GWaitMap;
static DOUBLE GWaitMapUntil = 0.0;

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

static UBOOL Start()
{
	const char* Env = getenv( "UT2004_AUTOTEST" );
	if( !Env || !Env[0] )
		return 0;
	FString Text;
	if( !appLoadFileToString( Text, appFromAnsi( Env ) ) )
	{
		debugf( TEXT("AUTOTEST off: can't read %s"), appFromAnsi( Env ) );
		return 0;
	}
	TArray<FString> Raw;
	Text.ParseIntoArray( TEXT("\n"), &Raw );
	for( INT i = 0; i < Raw.Num(); i++ )
	{
		FString Line = Raw(i);
		INT Hash = Line.InStr( TEXT("#") );
		if( Hash >= 0 )
			Line = Line.Left( Hash );
		while( Line.Len() && appIsSpace( (*Line)[Line.Len()-1] ) )
			Line = Line.Left( Line.Len() - 1 );
		while( Line.Len() && appIsSpace( (*Line)[0] ) )
			Line = Line.Mid( 1 );
		if( Line.Len() )
			new(GLines) FString( Line );
	}
	GLog->Logf( TEXT("AUTOTEST START %s (%i lines)"), appFromAnsi( Env ), GLines.Num() );
	GLog->Flush();
	return 1;
}

static const TCHAR* MapOf( APlayerController* PC )
{
	ULevel* XLevel = PC ? PC->GetLevel() : NULL;
	return XLevel && XLevel->GetOuter() ? XLevel->GetOuter()->GetName() : TEXT("none");
}

// A /proc/self/status field in KB, or -1.
static INT ProcStatusKB( const char* Field )
{
	FILE* F = fopen( "/proc/self/status", "r" );
	if( !F )
		return -1;
	char Line[256];
	INT Result = -1;
	size_t Len = strlen( Field );
	while( fgets( Line, sizeof(Line), F ) )
		if( !strncmp( Line, Field, Len ) && Line[Len] == ':' )
		{
			Result = atoi( Line + Len + 1 );
			break;
		}
	fclose( F );
	return Result;
}

static UBOOL IsA( UObject* Object, const TCHAR* Name )
{
	for( UClass* Class = Object->GetClass(); Class; Class = Class->GetSuperClass() )
		if( !appStricmp( Class->GetName(), Name ) )
			return 1;
	return 0;
}

static void Mem( const TCHAR* Label )
{
	struct mallinfo2 Info = mallinfo2();
	INT Objects = 0, Textures = 0, StaticMeshes = 0, Sounds = 0, Levels = 0, Actors = 0, Packages = 0, Materials = 0;
	for( FObjectIterator It; It; ++It )
	{
		UObject* Obj = *It;
		Objects++;
		if( Obj->IsA( UTexture::StaticClass() ) )
			Textures++;
		else if( Obj->IsA( UMaterial::StaticClass() ) )
			Materials++;
		else if( Obj->IsA( UStaticMesh::StaticClass() ) )
			StaticMeshes++;
		else if( Obj->IsA( USound::StaticClass() ) )
			Sounds++;
		else if( Obj->IsA( ULevel::StaticClass() ) )
			Levels++;
		else if( Obj->IsA( AActor::StaticClass() ) )
			Actors++;
		else if( Obj->GetClass() == UPackage::StaticClass() )
			Packages++;
	}
	// The name table keeps the slots of deleted names for reuse, so the live ones are counted.
	INT Names = 0;
	for( INT i = 0; i < FName::GetMaxNames(); i++ )
		if( FName::GetEntry( i ) )
			Names++;
	GLog->Logf( TEXT("AUTOTEST MEM %s rss=%i hwm=%i heap=%i mmap=%i objects=%i packages=%i levels=%i actors=%i textures=%i materials=%i staticmeshes=%i sounds=%i names=%i nametable=%i"),
		Label, ProcStatusKB( "VmRSS" ), ProcStatusKB( "VmHWM" ), (INT)(Info.uordblks / 1024), (INT)(Info.hblkhd / 1024),
		Objects, Packages, Levels, Actors, Textures, Materials, StaticMeshes, Sounds, Names, FName::GetMaxNames() );
	GLog->Flush();
}

// Runs one line; 0 if it has to wait for a later frame.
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
	if( ParseCommand( &Str, TEXT("WAITMAP") ) )
	{
		if( !GWaitMap.Len() )
		{
			Say( *Line );
			TCHAR Map[256];
			if( !ParseToken( Str, Map, ARRAY_COUNT(Map), 0 ) )
			{
				Fail( TEXT("waitmap: no map") );
				return 1;
			}
			FLOAT Seconds = *Str ? appAtof( Str ) : 180.f;
			GWaitMap = Map;
			GWaitMapUntil = Now + Seconds;
		}
		if( PC && PC->Level && !appStricmp( MapOf( PC ), *GWaitMap ) )
		{
			GWaitMap = TEXT("");
			return 1;
		}
		if( Now > GWaitMapUntil )
		{
			Fail( *FString::Printf( TEXT("waitmap: %s not running, the level is %s"), *GWaitMap, MapOf( PC ) ) );
			GWaitMap = TEXT("");
			return 1;
		}
		return 0;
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
	else if( ParseCommand( &Str, TEXT("MEM") ) )
		Mem( *Str ? Str : MapOf( PC ) );
	else if( ParseCommand( &Str, TEXT("GC") ) )
	{
		// glibc keeps freed memory mapped; the trim hands it back, so rss after a gc is what is held.
		UObject::CollectGarbage( RF_Native );
		malloc_trim( 0 );
	}
	else if( ParseCommand( &Str, TEXT("STATE") ) )
	{
		INT Players = 0;
		if( PC && PC->Level )
			for( AController* C = PC->Level->ControllerList; C; C = C->nextController )
				if( C->PlayerReplicationInfo )
					Players++;
		GLog->Logf( TEXT("AUTOTEST STATE map=%s pawn=%s players=%i gametime=%.0f realtime=%.0f"), MapOf( PC ), PC && PC->Pawn ? TEXT("yes") : TEXT("no"), Players,
			PC && PC->Level ? PC->Level->TimeSeconds : 0.f, appSeconds() );
		GLog->Flush();
	}
	else if( ParseCommand( &Str, TEXT("QUIT") ) )
	{
		Say( TEXT("DONE") );
		GDone = 1;
		GIsRequestingExit = 1;
	}
	else
		Fail( *FString::Printf( TEXT("unknown command: %s"), *Line ) );
	return 1;
}

// Once a frame, from USDLViewport::UpdateInput.
void LinuxAutoTestFrame( USDLViewport* Viewport )
{
	guard(LinuxAutoTestFrame);
	if( GAutoTest == 0 )
		GAutoTest = Start() ? 2 : 1;
	if( GAutoTest != 2 )
		return;
	DOUBLE Now = appSeconds();

	// The intro skipped to the main menu, once each.
	static APlayerController* Skipped = NULL;
	APlayerController* PC = Viewport->Actor;
	if( PC && PC != Skipped && IsA( PC, TEXT("CinematicPlayer") ) )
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
