/*=============================================================================
	SDLTouchIOS.cpp: UT2004's side of the iOS touch controls.

	The overlay (iOS/touch/IOSTouch.m, the owner's DOOM port's, the touch
	controls standard of all their ports) sits on top of SDL's view while a
	match is played and turns touches into the stick, the look, the buttons
	and MENU with its tray. This file tells it each frame what the game is
	doing and what the player carries, and feeds what it read into UT2004:
	  - the stick and the buttons through SDL's virtual gamepad, which UT2004's
	    pad bindings already turn into movement, Fire, Jump and the rest;
	  - the look and tilt aiming as degrees on IK_JoyU / IK_JoySlider2, the
	    axes the pad's gyro uses (Axis aBaseX / aLookUp, Speed=28.44);
	  - NEXT WPN, PREV WPN and the weapon wheel's pick as NextWeapon,
	    PrevWeapon and GetWeapon;
	  - MENU as Escape, the tray's keyboard as the console key, RESUME as Pause.
	DOOM's buttons map onto UT2004's this way (IOSTouch.m's labels match):
	  FIRE: Fire; the secondary button (IOSTOUCH_CROUCH): ALT FIRE; the arc's
	  JUMP: Jump; its other button (IOSTOUCH_USE): CROUCH; MAP's tap
	  (IOSTOUCH_REQ_MAP): USE.
	UT2004's own, shown from the tray: DODGE (the stick tapped twice, as a
	dodge is), TAUNT (a move at random; held or slid, the taunt wheel of moves),
	VOICE (a voice taunt at random; held or slid, the voice wheel, in pages),
	and CHEAT (held: god mode and Loaded; tapped: the cheat menu).
=============================================================================*/

#include "SDLDrv.h"

#if __IOS__

#pragma pack(push,8)
#include "IOSTouch.h"
#include "IOSCamera.h"
#pragma pack(pop)

// The CAMERA's game side (SDLCameraIOS.cpp), once a frame.
extern "C" void IOSCameraFrame( APlayerController* Player, UBOOL Play, INT LevelEpoch );
// Autotest (SDLAutoTestIOS.cpp), at the end of each frame's; off unless asked for.
void IOSAutoTestFrame( USDLViewport* Viewport, UBOOL InMenu );
extern "C" int IOSAutoTestHidesOverlay( void );

// The overlay's look comes in DOOM's mouse counts, 0.17578 degrees each (IOSTouch.m's IOSTOUCH_LOOK_SCALE).
static const FLOAT DegreesPerCount = 0.17578f;

// UT2004 has no levels list: the overlay's LEVEL is hidden, these are only linked.
extern "C" int IOSGame_LevelInfo( int iLevel, char* strName, int ctName, char* strFile, int ctFile ) { return 0; }
extern "C" int IOSGame_CurrentLevel( void ) { return 0; }

// The weapons the overlay last saw, so the wheel's pick finds its class.
static UClass* GWheelClasses[IOSTOUCH_WPN_MAX];

static INT WeaponAmmo( AWeapon* W, INT& Max )
{
	Max = 0;
	UClass* AmmoClass = W->AmmoClass[0];
	if( !AmmoClass )
		return -1;
	AAmmunition* Default = Cast<AAmmunition>( AmmoClass->GetDefaultObject() );
	if( Default )
		Max = Default->MaxAmmo;
	if( W->Ammo[0] )
		return W->Ammo[0]->AmmoAmount;
	return W->AmmoCharge[0];
}

// Slice colours by the weapon's slot (UT2004's InventoryGroup).
static int WeaponColour( BYTE Group )
{
	switch( Group )
	{
		case 2: case 6: return IOSTOUCH_WCOL_BULLETS;		// assault rifle, minigun
		case 3: return IOSTOUCH_WCOL_NAPALM;				// bio rifle
		case 4: case 5: return IOSTOUCH_WCOL_ELECTRICITY;	// shock rifle, link gun
		case 7: return IOSTOUCH_WCOL_SHELLS;				// flak cannon
		case 8: return IOSTOUCH_WCOL_ROCKETS;				// rocket launcher
		case 9: return IOSTOUCH_WCOL_SNIPER;				// lightning gun, sniper rifle
		case 0: case 10: return IOSTOUCH_WCOL_GRENADES;		// super weapons, grenade launchers
		default: return IOSTOUCH_WCOL_NONE;					// shield gun, translocator
	}
}

// What the player carries, in NextWeapon's order (slot, then the order within the slot).
static void ListWeapons( APawn* Pawn, IOSTouchWeapons& L )
{
	appMemzero( &L, sizeof(L) );
	if( !Pawn )
		return;
	L.bValid = 1;
	L.bCanSelect = Pawn->Health > 0;
	L.iWanted = -1;

	AWeapon* Found[IOSTOUCH_WPN_MAX];
	INT Count = 0;
	INT Guard = 0;
	for( AInventory* Inv = Pawn->Inventory; Inv && Guard < 200; Inv = Inv->Inventory, Guard++ )
	{
		AWeapon* W = Cast<AWeapon>( Inv );
		if( !W || Count == IOSTOUCH_WPN_MAX )
			continue;
		INT At = Count++;
		while( At > 0 && (Found[At-1]->InventoryGroup > W->InventoryGroup
			|| (Found[At-1]->InventoryGroup == W->InventoryGroup && Found[At-1]->GroupOffset > W->GroupOffset)) )
		{
			Found[At] = Found[At-1];
			At--;
		}
		Found[At] = W;
	}

	AWeapon* Wanted = Pawn->PendingWeapon ? Pawn->PendingWeapon : Pawn->Weapon;
	DWORD Hash = 2166136261u;
	for( INT i=0; i<Count; i++ )
	{
		AWeapon* W = Found[i];
		GWheelClasses[i] = W->GetClass();
		Hash = (Hash ^ (DWORD)(PTRINT)W->GetClass()) * 16777619u;
		FString Name = W->ItemName.Len() ? W->ItemName : FString(W->GetName());
		strncpy( L.astrName[i], appToAnsi(*Name), IOSTOUCH_WPN_NAME - 1 );
		L.astrName[i][IOSTOUCH_WPN_NAME - 1] = 0;
		L.aiColour[i] = WeaponColour( W->InventoryGroup );
		INT Max;
		L.aiAmmo[i] = WeaponAmmo( W, Max );
		L.aiMaxAmmo[i] = Max;
		L.ulOwned |= 1u << i;
		if( L.aiAmmo[i] != 0 )
			L.ulReady |= 1u << i;
		if( W == Wanted )
			L.iWanted = i;
	}
	L.ctWeapons = Count;
	L.uList = Hash ? Hash : 1;
}

// Whether an object's script is in this state.
static UBOOL InState( UObject* Object, FName State )
{
	FStateFrame* Frame = Object ? Object->GetStateFrame() : NULL;
	return Frame && Frame->StateNode && Frame->StateNode->GetFName() == State;
}

// Frames shown (OpenGLRenderDevice.cpp): the FPS readout counts these, as the input can be read more than once a frame.
extern "C" unsigned int GIOSPresents;

// Fingers lifted off the screen, counted by MouseButtonEvent.
DWORD GIOSScreenTaps = 0;

// Whether an object is of a script class with this name, or one under it.
static UBOOL IsClassNamed( UObject* Object, const TCHAR* Name )
{
	for( UClass* Class = Object ? Object->GetClass() : NULL; Class; Class = Class->GetSuperClass() )
		if( appStricmp( Class->GetName(), Name ) == 0 )
			return 1;
	return 0;
}

// Where the HUD draws (fractions of the screen: x0, y0, x1, y1), UnRender.cpp: the overlay's frame
// (the screen less its rounded corners and the island), a little further in at the sides and the
// bottom, where the HUD's corner boxes still met the rounding, and from below the top row of
// buttons, so the clock and the scores stay clear of NEXT WPN and MENU.
extern "C" void IOSGameHudFrame( float Frame[4] )
{
	IOSTouch_GetHudFrame( Frame );
	IOSTouchHudLayout Layout;
	IOSTouch_GetHudLayout( &Layout );
	if( Layout.fMsgTop > Frame[1] && Layout.fMsgTop < 0.4f )
		Frame[1] = Layout.fMsgTop;
	Frame[0] += 0.01f;
	Frame[2] -= 0.01f;
	Frame[3] = Min( Frame[3], 0.97f );
}

// The menus' margins at the left and right (fractions of the width): the rounded corners cut
// into the buttons along the bottom. UnRender.cpp draws them in between, MouseButtonEvent maps taps.
extern "C" void IOSGameMenuInset( float* Left, float* Right )
{
	float Frame[4];
	IOSTouch_GetHudFrame( Frame );
	*Left = Frame[0] + 0.005f;
	*Right = 1.f - Frame[2] + 0.005f;
}

// An object property's value by name, NULL without it.
static UObject* ObjectProperty( UObject* Object, const TCHAR* Name )
{
	UObjectProperty* Property = Object ? FindField<UObjectProperty>( Object->GetClass(), Name ) : NULL;
	return Property ? *(UObject**)((BYTE*)Object + Property->Offset) : NULL;
}

// The main menu's Exit: an iOS app is closed from the app switcher, not from inside.
static void HideMainMenuExit( UObject* GUIController )
{
	UObject* Page = ObjectProperty( GUIController, TEXT("ActivePage") );
	if( !IsClassNamed( Page, TEXT("UT2k4MainMenu") ) )
		return;
	UObject* Quit = ObjectProperty( Page, TEXT("b_Quit") );
	UBoolProperty* Visible = Quit ? FindField<UBoolProperty>( Quit->GetClass(), TEXT("bVisible") ) : NULL;
	if( Visible )
		*(BITFIELD*)((BYTE*)Quit + Visible->Offset) &= ~Visible->BitMask;
}

/*-----------------------------------------------------------------------------
	Taunts: the taunt wheel lists the player's character's taunt moves (Pawn's
	TauntAnims and their names, as the speech menu's Taunt Anim list), a pick
	plays it with the Taunt command; TAUNT tapped says a voice taunt from the
	character's voice pack (as the speech menu's Taunt list, Speech TAUNT n).
-----------------------------------------------------------------------------*/

static FName GTauntAnims[IOSTOUCH_WPN_MAX];

static void ListTaunts( APawn* Pawn, UBOOL Play, IOSTouchWeapons& L )
{
	appMemzero( &L, sizeof(L) );
	L.iWanted = -1;
	L.bInfiniteAmmo = 1;
	// On foot only: in a vehicle the driver is out of sight.
	if( !Pawn || Pawn->IsA( AVehicle::StaticClass() ) )
		return;
	INT Count = Min( Pawn->TauntAnims.Num(), IOSTOUCH_WPN_MAX );
	DWORD Hash = 2166136261u;
	for( INT i=0; i<Count; i++ )
	{
		GTauntAnims[i] = Pawn->TauntAnims(i);
		const FString& Label = Pawn->TauntAnimNames[Min(i,15)];
		FString Name = Label.Len() ? Label : FString(*GTauntAnims[i]);
		strncpy( L.astrName[i], appToAnsi(*Name), IOSTOUCH_WPN_NAME - 1 );
		L.astrName[i][IOSTOUCH_WPN_NAME - 1] = 0;
		// The first four are orders (point, beckon, halt, cheer), the rest taunts proper.
		L.aiColour[i] = i < 4 ? IOSTOUCH_WCOL_ELECTRICITY : IOSTOUCH_WCOL_NAPALM;
		L.aiAmmo[i] = -1;
		L.ulOwned |= 1u << i;
		L.ulReady |= 1u << i;
		Hash = (Hash ^ (DWORD)GTauntAnims[i].GetIndex()) * 16777619u;
	}
	// Another character with the same moves still needs its own icons.
	Hash = (Hash ^ (DWORD)(PTRINT)Pawn->Mesh) * 16777619u;
	L.ctWeapons = Count;
	L.bValid = Count > 0;
	L.bCanSelect = Play && Count > 0;
	L.uList = (Hash ^ 0x5a5a) ? (Hash ^ 0x5a5a) : 1;
}

// The wheels' icons the overlay asked for (bit i: weapon or taunt i), drawn by
// IOSRenderTauntIcons during the next frame's rendering.
static DWORD GTauntIconsWanted = 0, GWeaponIconsWanted = 0;

// A render target's pixels made into an icon: black goes clear, the clear margins are cut off.
// Returns 0 if nothing was drawn.
static UBOOL CutIcon( TArray<BYTE>& Pixels, INT Width, INT Height, TArray<BYTE>& Cut, INT& W, INT& H )
{
	INT X0 = Width, Y0 = Height, X1 = -1, Y1 = -1;
	for( INT Y=0; Y<Height; Y++ )
		for( INT X=0; X<Width; X++ )
		{
			BYTE* P = &Pixels( (Y * Width + X) * 4 );
			P[3] = (P[0] | P[1] | P[2]) ? 255 : 0;
			if( P[3] )
			{
				X0 = Min( X0, X ); X1 = Max( X1, X );
				Y0 = Min( Y0, Y ); Y1 = Max( Y1, Y );
			}
		}
	if( X1 < X0 )
		return 0;
	W = X1 - X0 + 1;
	H = Y1 - Y0 + 1;
	if( Cut.Num() < W * H * 4 )
		Cut.Add( W * H * 4 - Cut.Num() );
	for( INT Y=0; Y<H; Y++ )
		appMemcpy( &Cut( Y * W * 4 ), &Pixels( ((Y0 + Y) * Width + X0) * 4 ), W * 4 );
	return 1;
}

extern "C" int IOSReadRenderTarget( FRenderInterface* RI, FRenderTarget* Target, BYTE* RGBA );

// A part of a material (Box, in texels) drawn into a render target as big as an icon may be,
// its shape kept, read back and cut. 0 if nothing came out.
static UBOOL RenderTileIcon( FRenderInterface* RI, UMaterial* Material, const FIntBox& Box, TArray<BYTE>& Cut, INT& CW, INT& CH )
{
	INT BoxW = Abs( Box.X2 - Box.X1 ), BoxH = Abs( Box.Y2 - Box.Y1 );
	if( !Material || BoxW <= 0 || BoxH <= 0 )
		return 0;
	FLOAT Scale = Min( (FLOAT)IOSTOUCH_ICON_MAX / BoxW, (FLOAT)IOSTOUCH_ICON_MAX / BoxH );
	INT W = Clamp( appRound( BoxW * Scale ), 1, IOSTOUCH_ICON_MAX ), H = Clamp( appRound( BoxH * Scale ), 1, IOSTOUCH_ICON_MAX );
	FAuxRenderTarget Target( W, H, TEXF_RGBA8 );
	TArray<BYTE> Pixels( W * H * 4 );
	RI->PushState();
	UBOOL Drawn = 0;
	if( RI->SetRenderTarget( &Target ) )
	{
		RI->Clear( 1, FColor(0,0,0,0), 1, 1.0f );
		FCanvasUtil Canvas( &Target, RI );
		Canvas.DrawTile( 0, 0, W, H, Box.X1, Box.Y1, Box.X2, Box.Y2, 0.f, Material, FColor(255,255,255,255) );
		Canvas.Flush();
		Drawn = 1;
	}
	RI->PopState();
	return Drawn && IOSReadRenderTarget( RI, &Target, &Pixels(0) ) && CutIcon( Pixels, W, H, Cut, CW, CH );
}

// The wheels' icons drawn so far: a weapon's by its class's path name (the same in every level,
// unlike the class's address), a taunt's by its character and move. Each drawing reads the
// picture back from the GPU and waits for it, and the overlay asks for every weapon's icon again
// whenever the list changes (a pickup, a throw, a new body), though the pictures are the same as
// before. W 0: nothing came out (the slice shows its name).
struct FIOSIcon
{
	TArray<BYTE> Pixels;
	INT W, H;
};
static TMap<FString,FIOSIcon> GIconCache;

// An icon drawn, kept for the next time it is asked for.
static void CacheIcon( const FString& Key, const BYTE* Pixels, INT W, INT H )
{
	// Bounded (128 x 128 at most an icon): a long session of mods' weapons and characters.
	if( GIconCache.Num() >= 64 )
		GIconCache.Empty();
	FIOSIcon Icon;
	Icon.W = Pixels ? W : 0;
	Icon.H = Pixels ? H : 0;
	if( Pixels )
	{
		Icon.Pixels.Add( W * H * 4 );
		appMemcpy( &Icon.Pixels(0), Pixels, W * H * 4 );
	}
	GIconCache.Set( *Key, Icon );
}

// A cached icon given to the overlay's slot; 0 if there is none for the key.
static UBOOL GiveCachedIcon( INT Slot, const FString& Key )
{
	FIOSIcon* Icon = GIconCache.Find( Key );
	if( !Icon )
		return 0;
	if( Icon->W > 0 && Icon->Pixels.Num() )
		IOSTouch_SetWeaponIcon( Slot, &Icon->Pixels(0), Icon->W, Icon->H );
	else
		IOSTouch_SetWeaponIcon( Slot, NULL, 0, 0 );
	return 1;
}

// The weapon wheel's icons: each weapon's HUD picture (its IconMaterial within IconCoords, the
// weapon bar's art), drawn into a render target so any texture format comes out as RGBA. Ones
// drawn before come from the cache; at most two new ones are drawn a frame, the rest stay wanted
// for the next frames, so a new set of weapons is not a row of GPU waits in one frame.
static void RenderWeaponIcons( FRenderInterface* RI )
{
	DWORD Wanted = GWeaponIconsWanted;
	GWeaponIconsWanted = 0;
	INT Drawn = 0;
	for( INT i=0; i<IOSTOUCH_WPN_MAX; i++ )
	{
		if( !(Wanted & (1u << i)) )
			continue;
		FString Key = GWheelClasses[i] ? FString::Printf( TEXT("W:%s"), GWheelClasses[i]->GetPathName() ) : FString();
		if( Key.Len() && GiveCachedIcon( i, Key ) )
			continue;
		if( Drawn >= 2 )
		{
			GWeaponIconsWanted |= 1u << i;
			continue;
		}
		Drawn++;
		AInventory* Default = GWheelClasses[i] ? Cast<AInventory>( GWheelClasses[i]->GetDefaultObject() ) : NULL;
		UMaterial* Material = Default ? Default->IconMaterial : NULL;
		FIntBox Box = Default ? Default->IconCoords : FIntBox();
		TArray<BYTE> Cut;
		INT CW, CH;
		UBOOL Made = RenderTileIcon( RI, Material, Box, Cut, CW, CH );
		if( Made )
			IOSTouch_SetWeaponIcon( i, &Cut(0), CW, CH );
		else
			IOSTouch_SetWeaponIcon( i, NULL, 0, 0 );
		if( Key.Len() )
			CacheIcon( Key, Made ? &Cut(0) : NULL, CW, CH );
	}
}

// CHEAT's picture: the Double Damage amplifier from the HUD (HudCDeathmatch's UDamageIcon), in
// its purple while the cheat is on; the overlay greys it while off.
static UBOOL GCheatIconWanted = 0;

static void RenderCheatIcon( FRenderInterface* RI )
{
	GCheatIconWanted = 0;
	UMaterial* Material = Cast<UMaterial>( UObject::StaticLoadObject( UMaterial::StaticClass(), NULL, TEXT("HudContent.Generic.HUD"), NULL, LOAD_NoWarn | LOAD_Quiet, NULL ) );
	FIntBox Box;
	Box.X1 = 0; Box.Y1 = 164; Box.X2 = 73; Box.Y2 = 246;
	TArray<BYTE> Cut;
	INT W, H;
	if( RenderTileIcon( RI, Material, Box, Cut, W, H ) )
		IOSTouch_SetCheatIcon( &Cut(0), W, H );
	else
		IOSTouch_SetCheatIcon( NULL, 0, 0 );
}

// The taunt pictures: Subversa (the owner's pick; UT2004's xplayersl2.upl: HumanFemaleA's
// NightFemaleA, PlayerSkins' NightFemaleA body and head B) in each taunt, unlit, seen nearly from
// the front, drawn into a render target as the shadow projectors draw, read back, its empty
// margins cut off. A taunt she hasn't got (another species') is shown by the player's own
// character. Each taunt is drawn at its start and then at TAUNT_FRAMES points through it, one a
// frame (the skinned mesh is posed and cached once a frame), and the one whose silhouette differs
// most from the start's kept: the move at its most exaggerated (the arm furthest out, the body bent
// furthest), not merely the widest figure. Seen three-quarters on, so an arm pointing or beckoning
// toward the camera still shows; the pelvic thrust and the ass smack nearly from the front, which
// shows them best. Anything that fails leaves the slice with its name.
#define TAUNT_FRAMES 12
static const FLOAT TauntFrames[TAUNT_FRAMES + 1] = { 0.f, 0.08f, 0.16f, 0.24f, 0.32f, 0.40f, 0.48f, 0.56f, 0.64f, 0.72f, 0.80f, 0.88f, 0.95f };
static INT TauntNow = -1, TauntStep = 0, TauntBestW = 0, TauntBestH = 0, TauntBestScore = -1;
static TArray<BYTE> TauntBest, TauntRest; // the kept picture; the start's silhouette (a byte a pixel)

extern "C" void IOSRenderTauntIcons( UViewport* Viewport, FRenderInterface* RI )
{
	guard(IOSRenderTauntIcons);
	if( GWeaponIconsWanted )
		RenderWeaponIcons( RI );
	if( GCheatIconWanted )
		RenderCheatIcon( RI );
	if( !GTauntIconsWanted )
	{
		TauntNow = -1;
		return;
	}
	APawn* Pawn = Viewport->Actor ? Viewport->Actor->Pawn : NULL;
	if( !Pawn || Pawn->IsA( AVehicle::StaticClass() ) || !Pawn->Mesh || !Pawn->Mesh->IsA( USkeletalMesh::StaticClass() ) )
		return;
	// The lowest taunt still wanted; a fresh start if it is another than the last frame's.
	INT Taunt = 0;
	while( Taunt < 31 && !(GTauntIconsWanted & (1u << Taunt)) )
		Taunt++;
	// The same character's same move drawn before: from the cache, no frames drawn. (Keyed by the
	// player's mesh and first skin too: a move Subversa hasn't got is drawn with them.) The key is
	// made as a taunt starts and kept for the cache at its end, not printed on each of its frames.
	static FString TauntKey;
	if( Taunt != TauntNow )
		TauntKey = FString::Printf( TEXT("T:%s:%s:%s:%i"), *GTauntAnims[Taunt], Pawn->Mesh->GetPathName(),
			Pawn->Skins.Num() && Pawn->Skins(0) ? Pawn->Skins(0)->GetPathName() : TEXT(""), appRound( Pawn->CollisionHeight ) );
	if( Taunt != TauntNow && GiveCachedIcon( IOSTOUCH_WPN_MAX + Taunt, TauntKey ) )
	{
		GTauntIconsWanted &= ~(1u << Taunt);
		TauntNow = -1;
		return;
	}
	if( Taunt != TauntNow )
	{
		TauntNow = Taunt;
		TauntStep = 0;
		TauntBestScore = -1;
	}

	// Kept for good (in the root set): held here across levels, and a map change's garbage
	// collection freed them otherwise, when nothing in the new level used them -- the next
	// icons drew a freed mesh and the game crashed (the same map started again from the menu).
	static UClass* IconClass = NULL;
	static UMesh* Model = NULL;
	static UMaterial* ModelBody = NULL;
	static UMaterial* ModelFace = NULL;
	static UBOOL Loaded = 0;
	if( !Loaded )
	{
		Loaded = 1;
		IconClass = UObject::StaticLoadClass( AActor::StaticClass(), NULL, TEXT("XInterface.SpinnyWeap"), NULL, LOAD_NoWarn | LOAD_Quiet, NULL );
		Model = Cast<UMesh>( UObject::StaticLoadObject( UMesh::StaticClass(), NULL, TEXT("HumanFemaleA.NightFemaleA"), NULL, LOAD_NoWarn | LOAD_Quiet, NULL ) );
		ModelBody = Cast<UMaterial>( UObject::StaticLoadObject( UMaterial::StaticClass(), NULL, TEXT("PlayerSkins.NightFemaleABodyA"), NULL, LOAD_NoWarn | LOAD_Quiet, NULL ) );
		ModelFace = Cast<UMaterial>( UObject::StaticLoadObject( UMaterial::StaticClass(), NULL, TEXT("PlayerSkins.NightFemaleAHeadB"), NULL, LOAD_NoWarn | LOAD_Quiet, NULL ) );
		UObject* Keep[] = { IconClass, Model, ModelBody, ModelFace };
		for( INT i=0; i<ARRAY_COUNT(Keep); i++ )
			if( Keep[i] )
				Keep[i]->AddToRoot();
	}
	ULevel* Level = Pawn->GetLevel();
	AActor* Icon = IconClass && Level ? Level->SpawnActor( IconClass, NAME_None, Pawn->Location, FRotator(0,0,0), NULL, 1 ) : NULL;
	USkeletalMeshInstance* Instance = NULL;
	FLOAT Frame = TauntFrames[TauntStep];
	if( Icon )
	{
		Icon->SetDrawType( DT_Mesh );
		Icon->DrawScale = Pawn->DrawScale;
		Icon->DrawScale3D = Pawn->DrawScale3D;
		Icon->PrePivot = Pawn->PrePivot;
		Icon->bUnlit = 1;
		Icon->bHidden = 0;
		for( INT Try=0; Try<2 && !Instance; Try++ )
		{
			UBOOL UseModel = Try == 0 && Model && Model->IsA( USkeletalMesh::StaticClass() ) && ModelBody && ModelFace;
			if( Try == 0 && !UseModel )
				continue;
			Icon->Mesh = UseModel ? Model : Pawn->Mesh;
			Icon->Skins.Empty();
			if( UseModel )
			{
				Icon->Skins.AddItem( ModelBody );
				Icon->Skins.AddItem( ModelFace );
			}
			else
				Icon->Skins = Pawn->Skins;
			USkeletalMeshInstance* Candidate = Cast<USkeletalMeshInstance>( Icon->Mesh->MeshGetInstance( Icon ) );
			// A new instance has no animations linked yet: a pose would find its sequence but show the
			// reference pose.
			if( Candidate )
				Candidate->ActualizeAnimLinkups();
			if( Candidate && Candidate->AnimForcePose( GTauntAnims[Taunt], Frame, 0.f, 0 ) )
				Instance = Candidate;
		}
	}

	const INT Size = IOSTOUCH_ICON_MAX;
	TArray<BYTE> Pixels( Size * Size * 4 ), Cut;
	FAuxRenderTarget Target( Size, Size, TEXF_RGBA8 );
	// Nearly from the front, a little from above, the whole body in view (a pawn is about
	// 2 x CollisionHeight tall, and the arms reach out), filling as much of the picture as it can;
	// the picture is cut to the figure after.
	FLOAT Half = Max( Pawn->CollisionHeight, 30.f );
	FString Seq = FString( *GTauntAnims[Taunt] ).Caps();
	const UBOOL bFront = appStrstr( *Seq, TEXT("THRUST") ) || appStrstr( *Seq, TEXT("SMACK") );
	FRotator CameraRotation( -1000, 32768 - (bFront ? 2200 : 5500), 0 );
	FLOAT Distance = Half * 4.3f;
	FVector CameraLocation = Icon ? Icon->Location - CameraRotation.Vector() * Distance : FVector(0,0,0);
	UBOOL Drawn = 0;
	if( Instance )
	{
		Instance->LastGTicks = 0;	// a new pose, not the one cached this tick
		RI->PushState();
		if( RI->SetRenderTarget( &Target ) )
		{
			RI->Clear( 1, FColor(0,0,0,0), 1, 1.0f );
			FActorSceneNode( Viewport, &Target, Icon, Viewport->Actor, CameraLocation, CameraRotation, 30.f ).Render( RI );
			Drawn = 1;
		}
		RI->PopState();
		if( Drawn )
			Drawn = IOSReadRenderTarget( RI, &Target, &Pixels(0) );
	}
	INT W, H;
	// The silhouette before CutIcon moves it: the figure stands in the same place every frame.
	INT Differs = 0;
	if( Drawn )
	{
		if( TauntStep == 0 )
		{
			TauntRest.Empty();
			TauntRest.Add( Size * Size );
		}
		for( INT p=0; p<Size*Size; p++ )
		{
			BYTE In = (Pixels(p*4) | Pixels(p*4+1) | Pixels(p*4+2)) ? 1 : 0;
			if( TauntStep == 0 )
				TauntRest(p) = In;
			else if( TauntRest.Num() == Size*Size && In != TauntRest(p) )
				Differs++;
		}
	}
	if( Drawn && CutIcon( Pixels, Size, Size, Cut, W, H ) )
	{
		// The most changed from the start wins (the start itself only if nothing else draws).
		INT Score = TauntStep == 0 ? 0 : 1 + Differs;
		if( Score > TauntBestScore )
		{
			TauntBestScore = Score;
			TauntBestW = W;
			TauntBestH = H;
			TauntBest = Cut;
		}
	}
	if( Icon )
		Level->DestroyActor( Icon );
	if( ++TauntStep > TAUNT_FRAMES || !Instance )
	{
		if( TauntBestScore >= 0 )
			IOSTouch_SetWeaponIcon( IOSTOUCH_WPN_MAX + Taunt, &TauntBest(0), TauntBestW, TauntBestH );
		else
			IOSTouch_SetWeaponIcon( IOSTOUCH_WPN_MAX + Taunt, NULL, 0, 0 );
		CacheIcon( TauntKey, TauntBestScore >= 0 ? &TauntBest(0) : NULL, TauntBestW, TauntBestH );
		GTauntIconsWanted &= ~(1u << Taunt);
		TauntNow = -1;
	}
	unguard;
}

// The player's voice pack's taunts (UnrealGame.TeamVoicePack's numTaunts, TauntAbbrev or
// TauntString, MatureTaunt), the mature ones left out when the player asked for no mature
// language: their Speech TAUNT numbers, in order.
static INT VoiceTaunts( APlayerController* PC, INT* Numbers, INT Max, UObject** Pack = NULL )
{
	APlayerReplicationInfo* PRI = PC ? PC->PlayerReplicationInfo : NULL;
	UClass* Voice = PRI ? PRI->VoiceType : NULL;
	UObject* Default = Voice ? Voice->GetDefaultObject() : NULL;
	UIntProperty* Num = Default ? FindField<UIntProperty>( Voice, TEXT("numTaunts") ) : NULL;
	if( Pack )
		*Pack = Default;
	if( !Num )
		return 0;
	INT Count = *(INT*)((BYTE*)Default + Num->Offset);
	UByteProperty* Mature = FindField<UByteProperty>( Voice, TEXT("MatureTaunt") );
	UBoolProperty* NoMature = FindField<UBoolProperty>( PC->GetClass(), TEXT("bNoMatureLanguage") );
	UBOOL Clean = NoMature && (*(BITFIELD*)((BYTE*)PC + NoMature->Offset) & NoMature->BitMask);
	INT Found = 0;
	for( INT i=0; i<Count && Found<Max; i++ )
		if( !(Clean && Mature && i < Mature->ArrayDim && *((BYTE*)Default + Mature->Offset + i)) )
			Numbers[Found++] = i;
	return Found;
}

// A voice taunt's words: its short form, or the whole line.
static FString VoiceLine( UObject* Pack, INT Number )
{
	for( INT Pass=0; Pass<2; Pass++ )
	{
		UStrProperty* P = FindField<UStrProperty>( Pack->GetClass(), Pass ? TEXT("TauntString") : TEXT("TauntAbbrev") );
		if( P && Number < P->ArrayDim )
		{
			const FString& S = *(FString*)((BYTE*)Pack + P->Offset + Number * P->ElementSize);
			if( S.Len() )
				return S;
		}
	}
	return FString::Printf( TEXT("Taunt %i"), Number + 1 );
}

// The voice wheel: a page of the voice taunts (VOICE_PAGE a page); GVoiceNumbers says each
// slice's Speech TAUNT number.
#define VOICE_PAGE 12
static INT GVoiceNumbers[IOSTOUCH_WPN_MAX];

static void ListVoices( APlayerController* PC, UBOOL Play, IOSTouchWeapons& L, INT& Pages )
{
	appMemzero( &L, sizeof(L) );
	L.iWanted = -1;
	L.bInfiniteAmmo = 1;
	Pages = 1;
	INT All[64];
	UObject* Pack = NULL;
	INT Count = PC && PC->Pawn ? VoiceTaunts( PC, All, ARRAY_COUNT(All), &Pack ) : 0;
	if( !Count )
		return;
	Pages = (Count + VOICE_PAGE - 1) / VOICE_PAGE;
	INT Page = Clamp( IOSTouch_VoicePage(), 0, Pages - 1 ), First = Page * VOICE_PAGE;
	INT Here = Min( VOICE_PAGE, Count - First );
	for( INT i=0; i<Here; i++ )
	{
		GVoiceNumbers[i] = All[First + i];
		strncpy( L.astrName[i], appToAnsi( *VoiceLine( Pack, All[First + i] ) ), IOSTOUCH_WPN_NAME - 1 );
		L.astrName[i][IOSTOUCH_WPN_NAME - 1] = 0;
		L.aiColour[i] = (i & 1) ? IOSTOUCH_WCOL_ELECTRICITY : IOSTOUCH_WCOL_SNIPER;
		L.aiAmmo[i] = -1;
		L.ulOwned |= 1u << i;
		L.ulReady |= 1u << i;
	}
	L.ctWeapons = Here;
	L.bValid = Here > 0;
	L.bCanSelect = Play && Here > 0;
	DWORD Hash = ((DWORD)(PTRINT)Pack * 2654435761u) ^ ((DWORD)Page * 40503u) ^ (DWORD)Count;
	L.uList = Hash ? Hash : 1;
}

// A random voice taunt.
static void SayVoiceTaunt( USDLViewport* Viewport, APlayerController* PC )
{
	INT All[64];
	INT Found = VoiceTaunts( PC, All, ARRAY_COUNT(All) );
	if( Found )
		Viewport->Exec( *FString::Printf( TEXT("SPEECH TAUNT %i"), All[appRand() % Found] ), *GLog );
}

/*-----------------------------------------------------------------------------
	Cheats: offline matches outside the single player ladder (where cheating
	would lock the bonus characters). CHEAT held: god mode and every weapon
	with full ammo (Loaded), again for each new body. The cheat menu's rows
	(IOSTouch.m's _astrCheatRows) switch UT2004's own cheats; their state is
	read back from the game each frame.
-----------------------------------------------------------------------------*/

enum { CHEAT_Fly, CHEAT_Ghost, CHEAT_Invisible, CHEAT_SlowMotion, CHEAT_FreezeBots, CHEAT_BigJump, CHEAT_KillBots, CHEAT_WinMatch };

static const TCHAR* CheatRefusal( APlayerController* PC )
{
	if( !PC || !PC->Level || PC->Level->NetMode != NM_Standalone || !PC->Level->Game )
		return TEXT("Cheats only work in offline matches");
	if( PC->Level->Game->CurrentGameProfile )
		return TEXT("No cheats in the ladder: they would lock the bonus characters");
	if( !PC->Pawn )
		return TEXT("Cheats work while you're playing");
	return NULL;
}

static FLOAT DefaultJumpZ( APawn* Pawn )
{
	APawn* Default = Pawn ? Cast<APawn>( Pawn->GetClass()->GetDefaultObject() ) : NULL;
	return Default ? Default->JumpZ : 420.f;
}

static unsigned int CheatSwitches( APlayerController* PC )
{
	unsigned int On = 0;
	APawn* Pawn = PC ? PC->Pawn : NULL;
	if( Pawn && !Pawn->IsA( AVehicle::StaticClass() ) )
	{
		if( !Pawn->bCollideWorld )
			On |= 1u << CHEAT_Ghost;
		else if( Pawn->Physics == PHYS_Flying )
			On |= 1u << CHEAT_Fly;
		if( Pawn->bHidden )
			On |= 1u << CHEAT_Invisible;
		if( Pawn->JumpZ > DefaultJumpZ( Pawn ) * 1.5f )
			On |= 1u << CHEAT_BigJump;
	}
	if( PC && PC->Level )
	{
		if( PC->Level->TimeDilation < 0.9f )
			On |= 1u << CHEAT_SlowMotion;
		if( PC->Level->bPlayersOnly )
			On |= 1u << CHEAT_FreezeBots;
	}
	return On;
}

static void SwitchCheat( USDLViewport* Viewport, APlayerController* PC, INT Row, UBOOL On )
{
	APawn* Pawn = PC->Pawn;
	switch( Row )
	{
		case CHEAT_Fly:			Viewport->Exec( On ? TEXT("FLY") : TEXT("WALK"), *GLog ); break;
		case CHEAT_Ghost:		Viewport->Exec( On ? TEXT("GHOST") : TEXT("WALK"), *GLog ); break;
		case CHEAT_Invisible:	Viewport->Exec( On ? TEXT("INVISIBLE 1") : TEXT("INVISIBLE 0"), *GLog ); break;
		case CHEAT_SlowMotion:	Viewport->Exec( On ? TEXT("SLOMO 0.5") : TEXT("SLOMO 1"), *GLog ); break;
		// PlayersOnly switches.
		case CHEAT_FreezeBots:	if( PC->Level && (PC->Level->bPlayersOnly != 0) != (On != 0) ) Viewport->Exec( TEXT("PLAYERSONLY"), *GLog ); break;
		case CHEAT_BigJump:		if( Pawn ) Viewport->Exec( *FString::Printf( TEXT("SETJUMPZ %f"), DefaultJumpZ( Pawn ) * (On ? 3.f : 1.f) ), *GLog ); break;
		case CHEAT_KillBots:	if( On ) Viewport->Exec( TEXT("KILLPAWNS"), *GLog ); break;
		case CHEAT_WinMatch:	if( On ) Viewport->Exec( TEXT("WINMATCH"), *GLog ); break;
	}
}

// Every switch of the menu off (CHEAT hidden).
static void AllCheatsOff( USDLViewport* Viewport, APlayerController* PC )
{
	unsigned int On = CheatSwitches( PC );
	for( INT Row=0; Row<IOSTOUCH_CHEAT_ROWS; Row++ )
		if( On & (1u << Row) )
			SwitchCheat( Viewport, PC, Row, 0 );
}

// The main cheat for the player's current body: god mode on or off, and everything given.
// A player character (UnrealGame.UnrealPawn and below): not a vehicle, and not the Redeemer's
// guided warhead, a Pawn the player steers.
static UBOOL IsCharacter( APawn* Pawn )
{
	static const FName UnrealPawn( TEXT("UnrealPawn") );
	for( UClass* C = Pawn ? Pawn->GetClass() : NULL; C; C = C->GetSuperClass() )
		if( C->GetFName() == UnrealPawn )
			return 1;
	return 0;
}

static void ApplyMainCheat( USDLViewport* Viewport, APlayerController* PC, UBOOL On )
{
	if( (PC->bGodMode != 0) != (On != 0) )
		Viewport->Exec( TEXT("GOD"), *GLog );
	// Weapons for characters only: given to the warhead, its HUD drew a Redeemer in its hand
	// under the guidance scope.
	if( On && IsCharacter( PC->Pawn ) )
		Viewport->Exec( TEXT("LOADED"), *GLog );
}

// A key pressed and let go, as a bound key would be.
static void TapKey( USDLViewport* Viewport, EInputKey Key )
{
	Viewport->CauseInputEvent( Key, IST_Press );
	Viewport->CauseInputEvent( Key, IST_Release );
}

/*-----------------------------------------------------------------------------
	PERF (the tray's switch; the renderer does its part in OpenGLRenderDevice.cpp):
	draw less. Things the level gives a cull distance are drawn to 65% of it, and
	terrain decorations (grass, plants) fade out as much sooner and are thinned to
	half (UnRenderVisibility.cpp, UnTerrain.cpp); characters' shadows are simple
	blobs (no picture of each character drawn for its shadow every frame); the
	level's detail mode is Low (fewer particles in effects). All put back when it
	goes off.
-----------------------------------------------------------------------------*/

// Which level the game is in, as a count bumped on each change. A map change's garbage collection
// frees the old level's actors (its LevelInfo, PlayerController, pawns, HUD) and the new level's
// can come back at the same addresses (the same map started again), so a pointer alone does not
// tell a new level from the old one. A level's TimeSeconds only grows: going back is a new level.
static INT GLevelEpoch = 0;

static void UpdateLevelEpoch( APlayerController* PC )
{
	static ALevelInfo* Seen = NULL;
	static FLOAT SeenTime = 0.f;
	ALevelInfo* Level = PC ? PC->Level : NULL;
	FLOAT Time = Level ? Level->TimeSeconds : 0.f;
	if( Level != Seen || Time < SeenTime )
		GLevelEpoch++;
	Seen = Level;
	SeenTime = Time;
}

// A shadow projector's (ShadowProjector, a script class) shadow material and whether the
// projector itself wants a blob (what InitShadow gives the material each time it takes one from
// the level's pool); NULL for any other actor.
static UShadowBitmapMaterial* ProjectorShadow( AActor* Actor, UBOOL* WantsBlob )
{
	static UClass* Projector = NULL;
	static UObjectProperty* Texture = NULL;
	static UBoolProperty* Blob = NULL;
	static UBOOL Looked = 0;
	if( !Looked )
	{
		Looked = 1;
		Projector = FindObject<UClass>( ANY_PACKAGE, TEXT("ShadowProjector") );
		Texture = Projector ? FindField<UObjectProperty>( Projector, TEXT("ShadowTexture") ) : NULL;
		Blob = Projector ? FindField<UBoolProperty>( Projector, TEXT("bBlobShadow") ) : NULL;
	}
	if( !Texture || !Blob || !Actor || Actor->bDeleteMe || !Actor->IsA( Projector ) )
		return NULL;
	*WantsBlob = (*(BITFIELD*)((BYTE*)Actor + Blob->Offset) & Blob->BitMask) != 0;
	return Cast<UShadowBitmapMaterial>( *(UObject**)((BYTE*)Actor + Texture->Offset) );
}

extern "C" { extern FLOAT GIOSDrawDistanceScale; extern INT GIOSDecoThin; }
static UBOOL GPerfShadows = 0;		// PERF made shadows blobs (in this level)
static INT GPerfDetailEpoch = -1;	// the level whose detail mode PERF lowered (GLevelEpoch)
static BYTE GPerfSavedDetail = 0;

static void ApplyPerf( APlayerController* PC )
{
	// The level (IOSTouch.m): 1 blobs and Low detail; 2 also 65% of the draw distance and half the
	// grass; 3 also half the draw distance and no grass (the renderer does the rest of 3).
	const INT PerfLevel = IOSTouch_PerfMode();
	const UBOOL On = PerfLevel > 0;
	GIOSDrawDistanceScale = PerfLevel >= 3 ? 0.5f : PerfLevel == 2 ? 0.65f : 1.f;
	GIOSDecoThin = PerfLevel >= 3 ? 2 : PerfLevel == 2 ? 1 : 0;

	// Shadows: the level's shadow projectors looked through each frame, so a new body's shadow (a
	// new projector, or a pooled material InitShadow has just set back to the projector's own
	// choice) is a blob from its first frame or so. The level's actors only: a walk of every object
	// once a second was a spike on the frame, and left new shadows whole for up to the second. The
	// walk is every fourth frame (and the frame PERF comes on), so it isn't a cost on each frame of
	// the setting meant to save frame time; a new shadow is whole for three frames at most.
	ULevel* XLevel = PC ? PC->GetLevel() : NULL;
	static INT PerfScanFrame = 0;
	PerfScanFrame = (PerfScanFrame + 1) & 3;
	if( On && XLevel )
	{
		for( INT i=0; (PerfScanFrame == 0 || !GPerfShadows) && i<XLevel->Actors.Num(); i++ )
		{
			UBOOL WantsBlob = 0;
			UShadowBitmapMaterial* Shadow = ProjectorShadow( XLevel->Actors(i), &WantsBlob );
			if( Shadow && !Shadow->bBlobShadow && !Shadow->Invalid )
			{
				Shadow->bBlobShadow = 1;
				Shadow->Dirty = 1;
			}
		}
		GPerfShadows = 1;
	}
	else if( !On && GPerfShadows )
	{
		// Each live projector's material back to what the projector itself wants (nothing else
		// sets a shadow material's bBlobShadow); no pointers kept, the next level's pool is new.
		for( INT i=0; XLevel && i<XLevel->Actors.Num(); i++ )
		{
			UBOOL WantsBlob = 0;
			UShadowBitmapMaterial* Shadow = ProjectorShadow( XLevel->Actors(i), &WantsBlob );
			if( Shadow && !Shadow->Invalid && (Shadow->bBlobShadow != 0) != (WantsBlob != 0) )
			{
				Shadow->bBlobShadow = WantsBlob;
				Shadow->Dirty = 1;
			}
		}
		GPerfShadows = 0;
	}

	// Detail mode (0: Low). A new level starts from the player's own setting.
	ALevelInfo* Level = PC ? PC->Level : NULL;
	if( On && Level )
	{
		if( GPerfDetailEpoch != GLevelEpoch )
		{
			GPerfDetailEpoch = GLevelEpoch;
			GPerfSavedDetail = Level->DetailMode;
		}
		Level->DetailMode = 0;
	}
	else if( !On && GPerfDetailEpoch != -1 )
	{
		if( GPerfDetailEpoch == GLevelEpoch && Level )
			Level->DetailMode = GPerfSavedDetail;
		GPerfDetailEpoch = -1;
	}
}

// Whether a class is (or is below) the named one, by name: for script classes with no C++ side.
static UBOOL IsA_Named( UObject* Obj, const FName& Name )
{
	for( UClass* C = Obj ? Obj->GetClass() : NULL; C; C = C->GetSuperClass() )
		if( C->GetFName() == Name )
			return 1;
	return 0;
}

// Whether the player stands where a seat is got into from: Vehicle.FindEntryVehicle's
// Location + (EntryPosition >> Rotation), within EntryRadius. Onslaught's weapon seats turn
// their offset with the vehicle they are on (its Rotation).
static UBOOL InEntrySpot( APawn* P, AVehicle* Seat, const FRotator& Rotation )
{
	FVector Spot = Seat->Location + Seat->EntryPosition.TransformVectorBy( GMath.UnitCoords * Rotation );
	return (P->Location - Spot).SizeSquared() < Seat->EntryRadius * Seat->EntryRadius;
}

// What USE would do (IOSTouchHud.iUseKind): 2 leave the vehicle the player drives; 3 use, in
// Assault, offline or online (its objectives are used), or standing in a UseTrigger; 1 get into a
// vehicle (looked for four times a second); 0 nothing.
static INT UseKind( APlayerController* PC )
{
	APawn* P = PC->Pawn;
	if( P->IsA( AVehicle::StaticClass() ) )
		return 2;
	static const FName AssaultGame( TEXT("ASGameInfo") ), AssaultGRI( TEXT("ASGameReplicationInfo") ), UseTriggerClass( TEXT("UseTrigger") );
	// (Online the game itself is the server's: Level->Game is NULL here, the game's replication
	// info says it is Assault.)
	if( IsA_Named( PC->Level->Game, AssaultGame ) || IsA_Named( PC->GameReplicationInfo, AssaultGRI ) )
		return 3;
	for( INT i=0; i<P->Touching.Num(); i++ )
		if( IsA_Named( P->Touching(i), UseTriggerClass ) )
			return 3;
	static DOUBLE Next = 0.0;
	static UBOOL Near = 0;
	if( appSeconds() >= Next || appSeconds() < Next - 1.0 )
	{
		Next = appSeconds() + 0.25;
		Near = 0;
		// As the game's USE decides it (PlayerController.ServerUse: FindEntryVehicle, then
		// TryToDrive), so ENTER only shows where USE gets in. TryToDrive refuses a crouching player.
		ULevel* L = P->bIsCrouched ? NULL : P->GetLevel();
		static const FName WeaponPawnClass( TEXT("ONSWeaponPawn") );
		APlayerReplicationInfo* PRI = PC->PlayerReplicationInfo;
		const INT Team = PRI && PRI->Team ? PRI->Team->TeamIndex : 255;
		// The vehicles, and apart from them Onslaught's weapon seats, each found on its vehicle by
		// VehicleBase (the vehicle's WeaponPawns list isn't replicated, so online it is empty). A
		// weapon pawn with no VehicleBase is a turret standing on its own (ONSStationaryWeaponPawn,
		// the power core's and node's ONSManualGunPawn), got into like a vehicle.
		TArray<AVehicle*> Vehicles, Seats;
		for( INT i=0; L && i<L->Actors.Num(); i++ )
		{
			AVehicle* V = Cast<AVehicle>( L->Actors(i) );
			if( !V || V->bDeleteMe )
				continue;
			if( IsA_Named( V, WeaponPawnClass ) && V->GetVehicleBase() )
				Seats.AddItem( V );
			else if( V->Health > 0 && !V->bNonHumanControl )
				Vehicles.AddItem( V );
		}
		for( INT v=0; v<Vehicles.Num() && !Near; v++ )
		{
			AVehicle* V = Vehicles(v);
			// Onslaught's vehicles are got into from the driver's spot or any weapon seat's.
			UBOOL InReach = InEntrySpot( P, V, V->Rotation ), SeatTaken = 0, SeatFree = 0;
			for( INT s=0; s<Seats.Num(); s++ )
			{
				AVehicle* Seat = Seats(s);
				if( Seat->GetVehicleBase() != V )
					continue;
				if( InEntrySpot( P, Seat, V->Rotation ) )
					InReach = 1;
				if( Seat->Driver )
					SeatTaken = 1;
				else if( !Seat->bNonHumanControl && Seat->Team == Team )
					SeatFree = 1;
			}
			if( !InReach )
				continue;
			if( !V->Driver )
				// Not one locked to another team, nor (ONSVehicle.TryToDrive) another team's with
				// someone in a turret.
				Near = !(V->Team != Team && (V->bTeamLocked || SeatTaken));
			else
				// Driven: a free weapon seat of the player's team (ONSWeaponPawn.TryToDrive); any
				// other vehicle with a driver can't be got into.
				Near = SeatFree;
		}
	}
	return Near ? 1 : 0;
}

void USDLViewport::IOSTouchFrame( UBOOL InMenu )
{
	guard(USDLViewport::IOSTouchFrame);
	USDLClient* Client = GetOuterUSDLClient();
	static UBOOL PadGyroOff = 0;
	static UBOOL WasNext = 0, WasPrev = 0;
	static INT LastPick = -1, UseFrames = 0;

	// A new level: the icons wanted were for the old level's weapons (their classes may be gone).
	static INT IconsEpoch = -1;
	UpdateLevelEpoch( Actor );
	if( IconsEpoch != GLevelEpoch )
	{
		IconsEpoch = GLevelEpoch;
		GWeaponIconsWanted = GTauntIconsWanted = 0;
		TauntNow = -1;
	}

	ApplyPerf( Actor );

	// The HUD's opacity: the slider in the tray HUD's panel (the overlay keeps it) sets the game
	// HUD's own HudOpacity (0..255, what Settings > HUD sets), only when the player moves it. The
	// game's setting is the one kept (User.ini's [Engine.HUD], every HUD class's default, so the
	// next level's HUD has it too); the overlay's value as the game started is only noted, so a
	// value chosen in Settings > HUD stays until the slider is moved again.
	{
		static FLOAT OpacitySeen = -1.f;
		static UBOOL OpacityToKeep = 0;
		static DOUBLE OpacityChanged = 0.0;
		IOSTouchHudLayout HudLook;
		IOSTouch_GetHudLayout( &HudLook );
		static INT ResetsSeen = -1;
		FLOAT Want = Clamp( HudLook.fAlpha, 0.f, 1.f ) * 255.f;
		if( OpacitySeen < 0.f )
		{
			// The first HUD: the slider starts from the game's own value, so the two agree.
			if( Actor && Actor->myHUD )
			{
				IOSTouch_SetHudOpacityFromGame( Clamp( Actor->myHUD->HudOpacity / 255.f, 0.f, 1.f ) );
				IOSTouch_GetHudLayout( &HudLook );
				Want = Clamp( HudLook.fAlpha, 0.f, 1.f ) * 255.f;
				OpacitySeen = Want;
				ResetsSeen = HudLook.ctResets;
			}
		}
		else if( Want != OpacitySeen || HudLook.ctResets != ResetsSeen )
		{
			// Moved, or reset (a reset to the value the slider already had must still reach the HUD).
			OpacitySeen = Want;
			ResetsSeen = HudLook.ctResets;
			OpacityToKeep = 1;
			OpacityChanged = appSeconds();
			if( Actor && Actor->myHUD )
				Actor->myHUD->HudOpacity = Want;
		}
		// Kept once the slider has rested a moment (a drag changes it every frame, and this
		// looks through every class).
		if( OpacityToKeep && appSeconds() - OpacityChanged > 0.5 )
		{
			OpacityToKeep = 0;
			GConfig->SetFloat( TEXT("Engine.HUD"), TEXT("HudOpacity"), Want, TEXT("User") );
			for( TObjectIterator<UClass> It; It; ++It )
				if( It->IsChildOf( AHUD::StaticClass() ) )
					((AHUD*)It->GetDefaultObject())->HudOpacity = Want;
			if( Actor && Actor->myHUD )
				Actor->myHUD->HudOpacity = Want;
		}
	}

	// Tilt aiming is the overlay's GYRO (off by default), not the pad's.
	if( !PadGyroOff )
	{
		// The weapon bar along the bottom is off at first: the weapon wheel and NEXT/PREV WPN pick
		// weapons. Once only, so the HUD settings can bring it back.
		UBOOL Defaulted = 0;
		GConfig->GetBool( TEXT("IOS"), TEXT("HudDefaults"), Defaulted, TEXT("User") );
		if( !Defaulted )
		{
			GConfig->SetBool( TEXT("IOS"), TEXT("HudDefaults"), 1, TEXT("User") );
			GConfig->SetBool( TEXT("Engine.HUD"), TEXT("bShowWeaponBar"), 0, TEXT("User") );
			// HUD classes loaded already copied the setting into their defaults.
			for( TObjectIterator<UClass> It; It; ++It )
				if( It->IsChildOf( AHUD::StaticClass() ) )
					((AHUD*)It->GetDefaultObject())->bShowWeaponBar = 0;
			if( Actor && Actor->myHUD )
				Actor->myHUD->bShowWeaponBar = 0;
		}
		// The kill messages and chat two font sizes larger (ConsoleFontSize 5 is meant for a
		// monitor). Once only too, the HUD settings can change it.
		UBOOL FontDefaulted = 0;
		GConfig->GetBool( TEXT("IOS"), TEXT("HudFont"), FontDefaulted, TEXT("User") );
		if( !FontDefaulted )
		{
			GConfig->SetBool( TEXT("IOS"), TEXT("HudFont"), 1, TEXT("User") );
			GConfig->SetInt( TEXT("Engine.HUD"), TEXT("ConsoleFontSize"), 3, TEXT("User") );
			for( TObjectIterator<UClass> It; It; ++It )
				if( It->IsChildOf( AHUD::StaticClass() ) )
					((AHUD*)It->GetDefaultObject())->ConsoleFontSize = 3;
		}
		PadGyroOff = 1;
		Client->PadGyro = 0;
		Client->EnableGyro();
	}

	if( InMenu )
		HideMainMenuExit( GUIController );

	APlayerController* PC = Actor;
	APawn* Pawn = PC ? PC->Pawn : NULL;

	// The messages along the top ("You killed ...", sprees, combos, the countdown: a LocalMessage's
	// PosY under 0.3) a little lower, under the touch controls' top row; their classes load as
	// they are needed, so each level is looked through once (GLevelEpoch: a new level can reuse the
	// old one's address).
	static INT MessagesShiftedFor = -1;
	static TArray<UClass*> MessagesShifted;
	if( PC && GLevelEpoch != MessagesShiftedFor )
	{
		MessagesShiftedFor = GLevelEpoch;
		static UClass* LocalMessage = FindObject<UClass>( ANY_PACKAGE, TEXT("LocalMessage") );
		UFloatProperty* PosY = LocalMessage ? FindField<UFloatProperty>( LocalMessage, TEXT("PosY") ) : NULL;
		if( PosY )
			for( TObjectIterator<UClass> It; It; ++It )
				if( It->IsChildOf( LocalMessage ) && MessagesShifted.FindItemIndex( *It ) == INDEX_NONE )
				{
					MessagesShifted.AddItem( *It );
					FLOAT* Y = (FLOAT*)((BYTE*)It->GetDefaultObject() + PosY->Offset);
					if( *Y < 0.3f )
						*Y += 0.07f;
				}
	}

	// Downloads and connecting ("Receiving ... (F10 Cancels)") use the HUD's progress font,
	// Eurostile 12, meant for a monitor: 24 on a phone.
	static const TCHAR* ProgressFont = TEXT("UT2003Fonts.FontEurostile24");
	if( PC && PC->myHUD && appStricmp( *PC->myHUD->ProgressFontName, ProgressFont ) )
	{
		PC->myHUD->ProgressFontName = ProgressFont;
		PC->myHUD->ProgressFontFont = NULL;
	}
	// The console typing, or ExtendedConsole's full console (as UpdateTextInput tells them).
	static FName NAME_ConsoleVisible( TEXT("ConsoleVisible") );
	FStateFrame* ConsoleState = Console ? Console->GetStateFrame() : NULL;
	UBOOL ConsoleOpen = Console && Console->IsA(UConsole::StaticClass())
		&& (((UConsole*)Console)->bTyping || (ConsoleState && ConsoleState->StateNode && ConsoleState->StateNode->GetFName() == NAME_ConsoleVisible));
	// The intros (CinematicPlayer): no controls, and a tap skips to the menu as a click would.
	static DWORD TapsSeen = 0;
	UBOOL Intro = PC && IsClassNamed( PC, TEXT("CinematicPlayer") );
	if( Intro && !InMenu && GIOSScreenTaps != TapsSeen )
		Exec( TEXT("SHOWMENU"), *GLog );
	TapsSeen = GIOSScreenTaps;
	// A real controller in use (its first press closes the virtual pad, SDLViewport's
	// GamepadEvent): no touch controls. A finger on the screen brings them back.
	UBOOL Controller = !USDLClient::VirtualPad;
	int Mode = IOSTOUCH_HIDDEN;
	if( !InMenu && !Intro && !Controller && PC && Client->Window )
	{
		static FName Dead( TEXT("Dead") ), Waiting( TEXT("PlayerWaiting") ), Spectating( TEXT("Spectating") ), WaitingForPawn( TEXT("WaitingForPawn") );
		UBOOL Playing = Pawn || InState(PC, Dead) || InState(PC, Waiting) || InState(PC, Spectating) || InState(PC, WaitingForPawn);
		UGameEngine* GameEngine = Cast<UGameEngine>( Client->Engine );
		// The map loaded, its textures and shaders still to be readied (the next frame's precache,
		// with the loading screen still showing), and the few frames until the game's own picture
		// is on the screen: the buttons came up over the loading screen for that moment.
		static INT FramesSincePrecache = 0;
		if( RenDev && RenDev->PrecacheOnFlip )
			FramesSincePrecache = 0;
		else if( FramesSincePrecache < 100 )
			FramesSincePrecache++;
		if( PC->Level && PC->Level->LevelAction != LEVACT_None )
			;	// loading, precaching, connecting: the loading screen, no controls
		else if( FramesSincePrecache < 4 )
			;	// (see above)
		else if( GameEngine && (GameEngine->GPendingLevel || PC->GetLevel() == GameEngine->GEntry) )
			;	// between the menu and the map's loading screen: still the entry level
		else if( IOSCamera_Stage() )
			Mode = IOSTOUCH_GAMEPLAY;	// the CAMERA holds the game (its Pauser): its buttons hide themselves
		else if( ConsoleOpen )
			Mode = IOSTOUCH_CONSOLE;
		else if( PC->Level && PC->Level->Pauser )
			Mode = IOSTOUCH_PAUSED;
		else if( Playing )
			Mode = IOSTOUCH_GAMEPLAY;
	}

	IOSTouchWeapons Weapons;
	ListWeapons( Mode == IOSTOUCH_GAMEPLAY ? Pawn : NULL, Weapons );
	IOSTouch_SetWeapons( &Weapons );
	// The icons are drawn during rendering (IOSRenderTauntIcons).
	if( IOSTouch_WantsCheatIcon() )
		GCheatIconWanted = 1;
	for( unsigned int Wanted = IOSTouch_WantedIcons(), i = 0; Wanted; Wanted >>= 1, i++ )
		if( Wanted & 1 )
		{
			if( i < IOSTOUCH_WPN_MAX )
				GWeaponIconsWanted |= 1u << i;
			else
				GTauntIconsWanted |= 1u << (i - IOSTOUCH_WPN_MAX);
		}

	IOSTouchHud Hud;
	appMemzero( &Hud, sizeof(Hud) );
	Hud.bValid = 1;
	Hud.bCanJump = 1;
	Hud.bCanCrouch = 1;
	Hud.bNoSaves = 1;
	Hud.bRunOn = 1;		// UT2004 always runs: no run marker
	Hud.uWorld = (unsigned int)(PTRINT)(PC ? PC->Level : NULL);
	static char CheatRefusalText[128];
	const TCHAR* Refusal = Mode == IOSTOUCH_GAMEPLAY ? CheatRefusal( PC ) : TEXT("Cheats work while you're playing");
	Hud.bCheatAllowed = Refusal == NULL;
	if( Refusal )
	{
		strncpy( CheatRefusalText, appToAnsi( Refusal ), sizeof(CheatRefusalText) - 1 );
		Hud.strCheatRefusal = CheatRefusalText;
	}
	Hud.uCheatSwitches = CheatSwitches( PC );
	// CAMERA: any offline match being played (it holds the game with the Pause key's Pauser).
	Hud.bCameraAllowed = Mode == IOSTOUCH_GAMEPLAY && PC && PC->Pawn && PC->Level && PC->Level->NetMode == NM_Standalone;
	// USE: what it would do now (IOSTouch.m shows it above JUMP when AUTO and there is something).
	Hud.iUseKind = Mode == IOSTOUCH_GAMEPLAY && PC && PC->Pawn && PC->Level ? UseKind( PC ) : 0;

	IOSTouchWeapons Taunts, Voices;
	ListTaunts( Mode == IOSTOUCH_GAMEPLAY ? Pawn : NULL, Mode == IOSTOUCH_GAMEPLAY, Taunts );
	IOSTouch_SetTaunts( &Taunts );
	INT VoicePages;
	ListVoices( Mode == IOSTOUCH_GAMEPLAY ? PC : NULL, Mode == IOSTOUCH_GAMEPLAY, Voices, VoicePages );
	IOSTouch_SetVoices( &Voices, VoicePages );

	int Requests = IOSTouch_Update( Client->Window, IOSAutoTestHidesOverlay() ? IOSTOUCH_HIDDEN : Mode, &Hud, GIOSPresents );
	IOSCameraFrame( PC, Mode == IOSTOUCH_GAMEPLAY, GLevelEpoch );

	// The main cheat: on with each new body, off when switched off; the menu's rows as tapped.
	// A new body: another pawn, or the same address in a new level (GLevelEpoch); CheatPawn is
	// cleared while the player has no body (dead, between levels), so the next body is new too.
	static APawn* CheatPawn = NULL;
	static INT CheatEpoch = -1;
	if( PC && Hud.bCheatAllowed )
	{
		if( Requests & (IOSTOUCH_REQ_CHEATON | IOSTOUCH_REQ_CHEATOFF) )
			ApplyMainCheat( this, PC, (Requests & IOSTOUCH_REQ_CHEATON) != 0 );
		// On, with the announcer's "Godlike!" (the reward announcer's own voice); off is silent.
		if( (Requests & IOSTOUCH_REQ_CHEATON) && Client->Engine && Client->Engine->Audio )
		{
			USound* Godlike = Cast<USound>( UObject::StaticLoadObject( USound::StaticClass(), NULL, TEXT("AnnouncerMale2K4.GodLike"), NULL, LOAD_NoWarn | LOAD_Quiet, NULL ) );
			if( Godlike )
				Client->Engine->Audio->PlaySound( PC, PC->GetIndex() * 16 + SLOT_Talk * 2, Godlike, PC->Location, 1.f, 100000.f, 1.f, SF_No3D, 0.f );
		}
		else if( IOSTouch_CheatOn() && PC->Pawn && (PC->Pawn != CheatPawn || CheatEpoch != GLevelEpoch) )
			ApplyMainCheat( this, PC, 1 );
		// Ammo kept full: AllAmmo tops most weapons up to 999 but skips the Redeemer (its
		// SuperMaxOutAmmo does nothing), and what is fired runs down.
		if( IOSTouch_CheatOn() && IsCharacter( PC->Pawn ) )
			for( AInventory* Inv = PC->Pawn->Inventory; Inv; Inv = Inv->Inventory )
				if( AWeapon* W = Cast<AWeapon>( Inv ) )
					for( INT m=0; m<2; m++ )
					{
						AAmmunition* AmmoDefault = W->AmmoClass[m] ? Cast<AAmmunition>( W->AmmoClass[m]->GetDefaultObject() ) : NULL;
						INT Full = AmmoDefault ? AmmoDefault->MaxAmmo : 0;
						if( W->Ammo[m] )
							W->Ammo[m]->AmmoAmount = Max( W->Ammo[m]->AmmoAmount, W->Ammo[m]->MaxAmmo );
						else if( W->AmmoClass[m] && W->AmmoCharge[m] < Full )
							W->AmmoCharge[m] = Full;
					}
		if( Requests & IOSTOUCH_REQ_CHEATALLOFF )
			AllCheatsOff( this, PC );
		if( Requests & IOSTOUCH_REQ_CHEATROW )
		{
			unsigned int Rows = IOSTouch_TakeCheatRows(), On = CheatSwitches( PC );
			for( INT Row=0; Row<IOSTOUCH_CHEAT_ROWS; Row++ )
				if( Rows & (1u << Row) )
					SwitchCheat( this, PC, Row, !(On & (1u << Row)) );
		}
	}
	else if( Requests & IOSTOUCH_REQ_CHEATROW )
		IOSTouch_TakeCheatRows();
	// Kept while the game is only paused or in a menu (the cheat isn't allowed then, but the body is
	// the same, so coming back mustn't hand out LOADED again); dropped once the body is gone or the
	// cheat is off. CheatEpoch is the level CheatPawn was noted in, so a body at the same address in
	// a new level is still new.
	if( !PC || !PC->Pawn || !IOSTouch_CheatOn() )
		CheatPawn = NULL;
	else if( Hud.bCheatAllowed )
	{
		CheatPawn = PC->Pawn;
		CheatEpoch = GLevelEpoch;
	}

	if( Requests & IOSTOUCH_REQ_MENU )
		TapKey( this, IK_Escape );
	if( Requests & IOSTOUCH_REQ_CONSOLE )
		TapKey( this, IK_Tilde );
	if( (Requests & IOSTOUCH_REQ_RESUME) && PC )
		Exec( TEXT("PAUSE"), *GLog );
	if( Requests & IOSTOUCH_REQ_MAP )
		UseFrames = 2;

	IOSTouchInput In;
	IOSTouch_ReadInput( &In );
	SDL_Joystick* Joystick = USDLClient::VirtualPad ? SDL_GetGamepadJoystick( USDLClient::Gamepad ) : NULL;
	UBOOL Play = Mode == IOSTOUCH_GAMEPLAY;
	// DODGE: UT2004 dodges on a movement key tapped twice quickly (PlayerInput's
	// CheckForDoubleClickMove, from the axes' edges each tick), so the stick taps twice the way
	// it points, or back when it is in the middle: off, on, off, on, a frame each.
	static INT DodgeFrames = 0;
	static FLOAT DodgeX = 0.f, DodgeY = 0.f;
	static UBOOL WasDodge = 0;
	UBOOL Dodge = Play && (In.ulButtons & IOSTOUCH_DODGE);
	if( Dodge && !WasDodge && DodgeFrames == 0 )
	{
		FLOAT SX = In.fMoveX, SY = In.fMoveY;
		DodgeX = DodgeY = 0.f;
		if( Abs(SX) < 0.25f && Abs(SY) < 0.25f )
			DodgeY = -1.f;
		else if( Abs(SY) >= Abs(SX) )
			DodgeY = SY > 0.f ? 1.f : -1.f;
		else
			DodgeX = SX > 0.f ? 1.f : -1.f;
		DodgeFrames = 4;
	}
	WasDodge = Dodge;
	if( !Play )
		DodgeFrames = 0;

	if( Joystick )
	{
		FLOAT MoveX = Play ? Clamp( In.fMoveX, -1.f, 1.f ) : 0.f, MoveY = Play ? Clamp( In.fMoveY, -1.f, 1.f ) : 0.f;
		if( DodgeFrames > 0 )
		{
			UBOOL Pushed = (DodgeFrames & 1) != 0;
			MoveX = Pushed ? DodgeX : 0.f;
			MoveY = Pushed ? DodgeY : 0.f;
			DodgeFrames--;
		}
		SDL_SetJoystickVirtualAxis( Joystick, SDL_GAMEPAD_AXIS_LEFTX, (Sint16)(MoveX * 32767.f) );
		// The pad's stick is down for +, the overlay's forward is +.
		SDL_SetJoystickVirtualAxis( Joystick, SDL_GAMEPAD_AXIS_LEFTY, (Sint16)(-MoveY * 32767.f) );
		UBOOL Fire = Play && (In.ulButtons & IOSTOUCH_FIRE), AltFire = Play && (In.ulButtons & IOSTOUCH_CROUCH);
		SDL_SetJoystickVirtualAxis( Joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, Fire ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN );
		SDL_SetJoystickVirtualAxis( Joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, AltFire ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN );
		// The pad's buttons: 0 Jump, 1 Duck, 2 Use (Joy1..3 in User.ini).
		SDL_SetJoystickVirtualButton( Joystick, 0, Play && (In.ulButtons & IOSTOUCH_JUMP) );
		SDL_SetJoystickVirtualButton( Joystick, 1, Play && (In.ulButtons & IOSTOUCH_USE) );
		SDL_SetJoystickVirtualButton( Joystick, 2, Play && UseFrames > 0 );
	}
	if( UseFrames > 0 )
		UseFrames--;

	if( Play )
	{
		// A tap is reported for two reads, so only its start steps once.
		UBOOL Next = (In.ulButtons & IOSTOUCH_NEXTWEAPON) != 0, Prev = (In.ulButtons & IOSTOUCH_PREVWEAPON) != 0;
		if( Next && !WasNext )
			Exec( TEXT("NEXTWEAPON"), *GLog );
		if( Prev && !WasPrev )
			Exec( TEXT("PREVWEAPON"), *GLog );
		WasNext = Next;
		WasPrev = Prev;

		// TAUNT tapped: a taunt move at random; VOICE tapped: a voice taunt at random; the wheels'
		// picks: that move, that line.
		static UBOOL WasTaunt = 0, WasVoice = 0;
		UBOOL TauntTap = (In.ulButtons & IOSTOUCH_TAUNT) != 0, VoiceTap = (In.ulButtons & IOSTOUCH_VOICE) != 0;
		if( TauntTap && !WasTaunt && Taunts.ctWeapons > 0 )
			Exec( *FString::Printf( TEXT("TAUNT %s"), *GTauntAnims[appRand() % Taunts.ctWeapons] ), *GLog );
		if( VoiceTap && !WasVoice )
			SayVoiceTaunt( this, PC );
		WasTaunt = TauntTap;
		WasVoice = VoiceTap;
		if( In.iTaunt >= 0 && In.iTaunt < Taunts.ctWeapons )
			Exec( *FString::Printf( TEXT("TAUNT %s"), *GTauntAnims[In.iTaunt] ), *GLog );
		if( In.iVoice >= 0 && In.iVoice < Voices.ctWeapons )
			Exec( *FString::Printf( TEXT("SPEECH TAUNT %i"), GVoiceNumbers[In.iVoice] ), *GLog );

		if( In.iSelectWeapon >= 0 && In.iSelectWeapon < Weapons.ctWeapons && In.iSelectWeapon != LastPick && GWheelClasses[In.iSelectWeapon] )
			Exec( *FString::Printf( TEXT("GETWEAPON %s"), GWheelClasses[In.iSelectWeapon]->GetPathName() ), *GLog );
		LastPick = In.iSelectWeapon;

		// The look and tilt aiming in degrees: + turns right and looks up.
		FLOAT DX = 0.f, DY = 0.f, Yaw = 0.f, Pitch = 0.f;
		IOSTouch_TakeLook( &DX, &DY );
		IOSTouch_TakeGyro( &Yaw, &Pitch );
		FLOAT Turn = DX * DegreesPerCount - Yaw, LookUp = -DY * DegreesPerCount + Pitch;
		if( Turn )
			CauseInputEvent( IK_JoyU, IST_Axis, Turn );
		if( LookUp )
			CauseInputEvent( IK_JoySlider2, IST_Axis, LookUp );
	}
	else
	{
		WasNext = WasPrev = 0;
		LastPick = -1;
	}

	// Autotest's line for this frame (last: a command may change the level).
	IOSAutoTestFrame( this, InMenu );
	unguard;
}

#endif
