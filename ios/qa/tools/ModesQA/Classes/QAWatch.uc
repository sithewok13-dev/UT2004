// QA watcher for the modes-b tours: Onslaught, Assault, Invasion, Mutant.
// Spawned on every map as a server actor ([Engine.GameEngine] ServerActors=ModesQA.QAWatch),
// it only logs "QA:" lines to the game log, and with QAForce / QAVeh set it also drives the
// match forward (objectives, waves, cores) and tests each vehicle. Not shipped in the game.
class QAWatch extends Info config;

var config int QAForce;			// 1: push the match to its end (objectives, nodes, waves)
var config int QAVeh;			// 1: get into, drive, fire and leave every vehicle class
var config float QAStep;		// seconds between forced steps
var config float QAVehDelay;	// seconds after the match starts before the vehicle test

var float StartTime, LastStep, InProgressTime;
var bool bEndLogged, bInProgress;
var array<GameObjective> Objs;
var array<byte> ObjState;
var array<byte> NodeStage;
var int LastWave, LastRound, LastAttackers, BadCount;
var Controller LastMutant;
var string WaveMonsters;

// vehicle test
var array< class<Vehicle> > VClasses;
var array<Vehicle> VExisting;
var int VIdx, VPhase, VSeat;
var float VPhaseTime, VMaxSpeed, VStartZ, VMaxZ;
var vector VStart;
var Vehicle TestV;
var Pawn TestP, SeatP;
var bool bSpawnedV, bVehDone, bVehListed;
var int VPass, VFail;
var float LastStuckCheck;
var array<Vehicle> StuckV;
var array<vector> StuckPos;
var array<byte> StuckDriven, StuckLogged;

function PostBeginPlay()
{
	local int i;
	local GameObjective GO;

	Super.PostBeginPlay();
	if ( Level.Game == None )
		return;
	log("QA: MAPSTART map="$string(Level.Outer.Outer)@"game="$Level.Game.Class@"force="$QAForce@"veh="$QAVeh@"netmode="$Level.NetMode);
	foreach AllActors( class'GameObjective', GO )
	{
		Objs[Objs.Length] = GO;
		ObjState[ObjState.Length] = 0;
		NodeStage[NodeStage.Length] = 255;
	}
	i = Objs.Length;
	log("QA: OBJECTIVES count="$i);
	StartTime = Level.TimeSeconds;
	SetTimer(0.5, true);
}

function bool BadVec( vector V )
{
	return !(V.X == V.X && V.Y == V.Y && V.Z == V.Z) || Abs(V.X) > 1000000 || Abs(V.Y) > 1000000 || Abs(V.Z) > 1000000;
}

function string ObjName( GameObjective GO )
{
	return string(GO.Name)$"("$GO.ObjectiveName$")";
}

function Pawn TeamPawn( int Team, optional Pawn Not )
{
	local Controller C;

	for ( C=Level.ControllerList; C!=None; C=C.NextController )
		if ( Bot(C) != None && C.Pawn != None && C.Pawn != Not && Vehicle(C.Pawn) == None && C.Pawn.Health > 0
			&& C.PlayerReplicationInfo != None && C.PlayerReplicationInfo.Team != None
			&& (Team == 255 || C.PlayerReplicationInfo.Team.TeamIndex == Team) )
			return C.Pawn;
	return None;
}

function Timer()
{
	local int i;
	local GameObjective GO;
	local ONSPowerCore PC;
	local Vehicle V;
	local KActor K;
	local bool bNow;

	if ( Level.Game == None )
		return;

	// A dedicated server with no human waits for one; the QA tours have none, so the match is
	// started as its countdown would start it.
	if ( Level.NetMode == NM_DedicatedServer && Level.Game.IsInState('PendingMatch') && Level.TimeSeconds - StartTime > 8 && Level.Game.NumPlayers == 0 )
	{
		log("QA: STARTMATCH (no human players)");
		Level.Game.StartMatch();
	}
	bNow = Level.Game.IsInState('MatchInProgress');
	if ( bNow && !bInProgress )
	{
		InProgressTime = Level.TimeSeconds;
		LastStep = Level.TimeSeconds;
		log("QA: INPROGRESS t="$int(Level.TimeSeconds - StartTime));
		if ( ONSOnslaughtGame(Level.Game) != None )
			LogLinks();
	}
	bInProgress = bNow;

	// Objectives: order they fall in, and Onslaught's node stages.
	for ( i=0; i<Objs.Length; i++ )
	{
		GO = Objs[i];
		if ( GO == None )
			continue;
		PC = ONSPowerCore(GO);
		if ( PC != None )
		{
			if ( PC.CoreStage != NodeStage[i] )
			{
				log("QA: NODE"@GO.Name@"stage"@NodeStage[i]@"->"@PC.CoreStage@"team="$PC.DefenderTeamIndex@"final="$PC.bFinalCore@"t="$int(Level.TimeSeconds - StartTime));
				NodeStage[i] = PC.CoreStage;
			}
		}
		else if ( byte(GO.bDisabled) != ObjState[i] )
		{
			ObjState[i] = byte(GO.bDisabled);
			log("QA: OBJ"@ObjName(GO)@"disabled="$GO.bDisabled@"prio="$GO.ObjectivePriority@"defprio="$GO.DefensePriority@"opt="$GO.bOptionalObjective@"t="$int(Level.TimeSeconds - StartTime));
		}
	}

	if ( ASGameInfo(Level.Game) != None )
	{
		if ( ASGameInfo(Level.Game).CurrentRound != LastRound || ASGameInfo(Level.Game).CurrentAttackingTeam != LastAttackers )
		{
			LastRound = ASGameInfo(Level.Game).CurrentRound;
			LastAttackers = ASGameInfo(Level.Game).CurrentAttackingTeam;
			log("QA: ROUND"@LastRound@"attackers="$LastAttackers@"t="$int(Level.TimeSeconds - StartTime));
		}
	}
	if ( Invasion(Level.Game) != None )
		WatchInvasion();
	if ( xMutantGame(Level.Game) != None && xMutantGame(Level.Game).CurrentMutant != LastMutant )
	{
		LastMutant = xMutantGame(Level.Game).CurrentMutant;
		if ( LastMutant != None && LastMutant.PlayerReplicationInfo != None )
			log("QA: MUTANT"@LastMutant.PlayerReplicationInfo.PlayerName@"t="$int(Level.TimeSeconds - StartTime));
		else
			log("QA: MUTANT none t="$int(Level.TimeSeconds - StartTime));
	}

	// Physics: NaN or runaway positions and velocities of vehicles and karma actors.
	if ( BadCount < 20 )
	{
		foreach DynamicActors( class'Vehicle', V )
			if ( BadVec(V.Location) || BadVec(V.Velocity) || (V.Physics == PHYS_Karma && VSize(V.Velocity) > 20000) )
			{
				BadCount++;
				log("QA: BADPHYS vehicle"@V.Name@V.Class@"loc="$V.Location@"vel="$V.Velocity@"phys="$V.Physics);
			}
		foreach DynamicActors( class'KActor', K )
			if ( BadVec(K.Location) || BadVec(K.Velocity) )
			{
				BadCount++;
				log("QA: BADPHYS kactor"@K.Name@"loc="$K.Location@"vel="$K.Velocity);
			}
	}

	if ( Level.TimeSeconds - LastStuckCheck > 10 )
	{
		LastStuckCheck = Level.TimeSeconds;
		StuckWatch();
	}

	if ( Level.Game.bGameEnded && !bEndLogged )
	{
		bEndLogged = true;
		log("QA: MATCHEND t="$int(Level.TimeSeconds - StartTime)@"winner="$string(Level.Game.GameReplicationInfo.Winner)@"vehpass="$VPass@"vehfail="$VFail);
	}

	if ( !bInProgress || Level.Game.bGameEnded )
		return;

	if ( QAVeh != 0 && !bVehDone && Level.TimeSeconds - InProgressTime > QAVehDelay )
		VehicleStep();

	if ( QAForce != 0 && (bVehDone || QAVeh == 0) )
	{
		if ( Level.TimeSeconds - LastStep > QAStep )
		{
			LastStep = Level.TimeSeconds;
			ForceStep(true);
		}
		else if ( ONSOnslaughtGame(Level.Game) != None )
			ForceStep(false);
	}
}

// Vehicles bots drive (not the one under test) that have been on the throttle for ten seconds
// and not moved: logged once each, with where they are.
function StuckWatch()
{
	local Vehicle V;
	local int i;
	local bool bFound;

	foreach DynamicActors( class'Vehicle', V )
	{
		if ( V == TestV || V.Driver == None || V.Physics != PHYS_Karma || Bot(V.Controller) == None )
			continue;
		bFound = false;
		for ( i=0; i<StuckV.Length; i++ )
			if ( StuckV[i] == V )
			{
				bFound = true;
				if ( StuckDriven[i] != 0 && Abs(V.Throttle) > 0.3 && VSize(V.Location - StuckPos[i]) < 30 && StuckLogged[i] == 0 )
				{
					StuckLogged[i] = 1;
					log("QA: STUCK?"@V.Class.Name@V.Name@"at"@V.Location@"throttle="$V.Throttle@"steering="$V.Steering@"speed="$VSize(V.Velocity));
				}
				StuckPos[i] = V.Location;
				StuckDriven[i] = 1;
			}
		if ( !bFound )
		{
			StuckV[StuckV.Length] = V;
			StuckPos[StuckPos.Length] = V.Location;
			StuckDriven[StuckDriven.Length] = 1;
			StuckLogged[StuckLogged.Length] = 0;
		}
	}
	for ( i=0; i<StuckV.Length; i++ )
		if ( StuckV[i] == None || StuckV[i].Driver == None )
			StuckDriven[i] = 0;
}

function WatchInvasion()
{
	local Invasion Inv;
	local Monster M;
	local string S;

	Inv = Invasion(Level.Game);
	foreach DynamicActors( class'Monster', M )
	{
		S = string(M.Class.Name);
		if ( InStr(WaveMonsters, " "$S$" ") < 0 )
			WaveMonsters = WaveMonsters$S$" ";
		if ( BadVec(M.Location) && BadCount < 20 )
		{
			BadCount++;
			log("QA: BADPHYS monster"@M.Name@"loc="$M.Location);
		}
	}
	if ( Inv.WaveNum != LastWave )
	{
		log("QA: WAVE"@LastWave@"done monsters=["$WaveMonsters$"] t="$int(Level.TimeSeconds - StartTime));
		WaveMonsters = " ";
		LastWave = Inv.WaveNum;
		log("QA: WAVE"@LastWave@"start t="$int(Level.TimeSeconds - StartTime));
	}
}

// One push towards the end of the match (Onslaught: touches every half second, damage each step).
function ForceStep( bool bStep )
{
	local Monster M;
	local Pawn P;
	local ONSPowerCore PC;
	local ONSOnslaughtGame G;
	local int i;

	if ( ASGameInfo(Level.Game) != None )
	{
		ASGameInfo(Level.Game).DisableNextObjective();
		return;
	}
	if ( Invasion(Level.Game) != None )
	{
		P = TeamPawn(255);
		foreach DynamicActors( class'Monster', M )
			if ( M.Health > 0 )
				M.TakeDamage( 100000, P, M.Location, vect(0,0,0), class'DamageType' );
		return;
	}
	G = ONSOnslaughtGame(Level.Game);
	if ( G == None )
		return;
	// Red attacks: a neutral node red is linked to gets a red bot put on it, which starts its
	// construction as touching it does in play; what blue holds that red is linked to is damaged.
	for ( i=0; i<G.PowerCores.Length; i++ )
	{
		PC = G.PowerCores[i];
		if ( PC == None || !PC.PoweredBy(0) )
			continue;
		if ( PC.CoreStage == 4 && ONSPowerNode(PC) != None )
		{
			P = NearestPawn(0, PC.Location);
			if ( P != None && VSize(P.Location - PC.Location) > 300 )
			{
				log("QA: FORCE touch"@PC.Name);
				ClearDefenders( PC, P );
				if ( !P.SetLocation( PC.Location + vect(0,0,120) ) )
					P.SetLocation( PC.Location + vect(0,0,220) );
			}
		}
		else if ( bStep && PC.DefenderTeamIndex == 1 && (PC.CoreStage == 0 || PC.CoreStage == 2 || PC.CoreStage == 5) )
		{
			P = NearestPawn(0, PC.Location);
			if ( P == None )
				return;
			log("QA: FORCE damage"@PC.Name@"stage="$PC.CoreStage@"health="$PC.Health);
			ClearDefenders( PC, P );
			PC.TakeDamage( 2500, P, PC.Location, vect(0,0,0), class'DamTypeONSChainGun' );
			return;
		}
	}
}

// Blue players on foot camping a node red goes for are killed by the red bot, as a fight would.
function ClearDefenders( Actor Target, Pawn Killer )
{
	local Controller C;

	for ( C=Level.ControllerList; C!=None; C=C.NextController )
		if ( C.Pawn != None && Vehicle(C.Pawn) == None && C.Pawn.Health > 0 && C.GetTeamNum() == 1
			&& VSize(C.Pawn.Location - Target.Location) < 1500 )
			C.Pawn.TakeDamage( 1000, Killer, C.Pawn.Location, vect(0,0,0), class'DamTypeONSChainGun' );
}

function Pawn NearestPawn( int Team, vector Spot )
{
	local Controller C;
	local Pawn Best;

	for ( C=Level.ControllerList; C!=None; C=C.NextController )
		if ( Bot(C) != None && C.Pawn != None && Vehicle(C.Pawn) == None && C.Pawn.Health > 0
			&& C.PlayerReplicationInfo != None && C.PlayerReplicationInfo.Team != None
			&& C.PlayerReplicationInfo.Team.TeamIndex == Team
			&& (Best == None || VSize(C.Pawn.Location - Spot) < VSize(Best.Location - Spot)) )
			Best = C.Pawn;
	return Best;
}

// Onslaught: the link setups the map has, the one in use, and that the cores are linked.
function LogLinks()
{
	local ONSOnslaughtGame G;
	local int i, j, Reached, Head;
	local array<ONSPowerCore> Queue;
	local string S;
	local bool bSeen, bOtherCore;

	G = ONSOnslaughtGame(Level.Game);
	for ( i=0; i<G.OfficialPowerLinkSetups.Length; i++ )
		S = S$G.OfficialPowerLinkSetups[i].SetupName$" ";
	log("QA: LINKSETUPS ["$S$"] current="$G.CurrentSetupName@"cores="$G.PowerCores.Length);
	if ( G.PowerCores.Length == 0 )
		return;
	// Breadth first from the red final core over the power links.
	for ( i=0; i<G.PowerCores.Length; i++ )
		if ( G.PowerCores[i].bFinalCore && G.PowerCores[i].DefenderTeamIndex == 0 )
			Queue[0] = G.PowerCores[i];
	if ( Queue.Length == 0 )
	{
		log("QA: LINKS no red final core");
		return;
	}
	while ( Head < Queue.Length )
	{
		for ( i=0; i<Queue[Head].PowerLinks.Length; i++ )
		{
			bSeen = false;
			for ( j=0; j<Queue.Length; j++ )
				if ( Queue[j] == Queue[Head].PowerLinks[i] )
					bSeen = true;
			if ( !bSeen && Queue[Head].PowerLinks[i] != None )
				Queue[Queue.Length] = Queue[Head].PowerLinks[i];
		}
		Head++;
	}
	Reached = Queue.Length;
	for ( j=0; j<Queue.Length; j++ )
		if ( Queue[j].bFinalCore && Queue[j].DefenderTeamIndex == 1 )
			bOtherCore = true;
	log("QA: LINKS reached="$Reached$"/"$G.PowerCores.Length@"bluecore="$bOtherCore);
}

// ---- vehicles ----

function AddClass( class<Vehicle> C )
{
	local int i;

	if ( C == None )
		return;
	for ( i=0; i<VClasses.Length; i++ )
		if ( VClasses[i] == C )
			return;
	VClasses[VClasses.Length] = C;
}

function ListVehicles()
{
	local SVehicleFactory F;
	local Vehicle V;
	local int i;
	local string S;
	local array<string> Std;

	foreach AllActors( class'SVehicleFactory', F )
		AddClass( F.VehicleClass );
	// Onslaught's vehicles, the bonus pack's included, are tried on every Onslaught map.
	if ( ONSOnslaughtGame(Level.Game) != None )
	{
		Std[0] = "Onslaught.ONSRV";
		Std[1] = "Onslaught.ONSPRV";
		Std[2] = "Onslaught.ONSHoverBike";
		Std[3] = "Onslaught.ONSHoverTank";
		Std[4] = "Onslaught.ONSAttackCraft";
		Std[5] = "Onslaught.ONSMobileAssaultStation";
		Std[6] = "OnslaughtBP.ONSArtillery";
		Std[7] = "OnslaughtBP.ONSDualAttackCraft";
		Std[8] = "OnslaughtBP.ONSShockTank";
		for ( i=0; i<Std.Length; i++ )
			AddClass( class<Vehicle>(DynamicLoadObject(Std[i], class'Class')) );
	}
	// Vehicles standing in the map on their own (turrets), tried where they stand.
	foreach DynamicActors( class'Vehicle', V )
		if ( V.Driver == None && V.Health > 0 && ONSWeaponPawn(V) == None )
		{
			if ( ONSStationaryWeaponPawn(V) != None || V.IsA('ASTurret') || V.IsA('ASVehicle') )
				VExisting[VExisting.Length] = V;
		}
	foreach DynamicActors( class'Vehicle', V )
		if ( ONSStationaryWeaponPawn(V) != None && V.Driver == None )
		{
			for ( i=0; i<VExisting.Length; i++ )
				if ( VExisting[i] == V )
					break;
			if ( i == VExisting.Length )
				VExisting[VExisting.Length] = V;
		}
	for ( i=0; i<VClasses.Length; i++ )
		S = S$VClasses[i].Name$" ";
	log("QA: VEHLIST classes=["$S$"] standing="$VExisting.Length);
	bVehListed = true;
}

function Vehicle SpawnTestVehicle( class<Vehicle> C )
{
	local NavigationPoint N;
	local Vehicle V;
	local int Tries;
	local vector Spot;

	// Outdoors spots first: path nodes with room above, far from the others.
	for ( N=Level.NavigationPointList; N!=None && Tries < 400; N=N.NextNavigationPoint )
	{
		if ( PathNode(N) == None && PlayerStart(N) == None )
			continue;
		Tries++;
		if ( FRand() < 0.6 )
			continue;
		Spot = N.Location + vect(0,0,200);
		if ( !FastTrace( Spot + vect(0,0,400), Spot ) )
			continue;
		V = Spawn( C,,, Spot );
		if ( V != None )
			return V;
	}
	return None;
}

function VFinish( string Result )
{
	if ( InStr(Result, "FAIL") >= 0 )
		VFail++;
	else
		VPass++;
	log("QA: VEH"@VName()@Result);
	if ( TestV != None && TestV.Driver != None )
		TestV.KDriverLeave(true);
	if ( bSpawnedV && TestV != None )
		TestV.Destroy();
	TestV = None;
	TestP = None;
	SeatP = None;
	VPhase = 0;
	VIdx++;
}

function string VName()
{
	if ( TestV != None )
		return string(TestV.Class.Name)$"/"$TestV.Name;
	if ( VIdx < VClasses.Length )
		return string(VClasses[VIdx].Name);
	return "?";
}

function bool PutNear( Pawn P, Vehicle V, optional Vehicle Seat )
{
	local vector Spot;

	if ( Seat == None )
		Seat = V;
	Spot = Seat.Location + (Seat.EntryPosition >> V.Rotation);
	if ( P.SetLocation(Spot) || P.SetLocation(Spot + vect(0,0,80)) || P.SetLocation(V.Location + vect(0,0,250)) )
		return true;
	return false;
}

function bool TryFire( Vehicle V, out string Info )
{
	local ONSVehicle OV;
	local ONSWeaponPawn WP;
	local int i;
	local byte Old;
	local bool bAny;

	OV = ONSVehicle(V);
	WP = ONSWeaponPawn(V);
	if ( OV != None )
	{
		for ( i=0; i<OV.Weapons.Length; i++ )
		{
			Old = OV.Weapons[i].FlashCount;
			OV.Weapons[i].FireCountdown = 0;
			if ( OV.Weapons[i].AttemptFire(V.Controller, false) || OV.Weapons[i].FlashCount != Old )
				bAny = true;
			Info = Info$OV.Weapons[i].Class.Name$":"$(OV.Weapons[i].FlashCount != Old)$" ";
			OV.Weapons[i].FireCountdown = 0;
			if ( OV.Weapons[i].AttemptFire(V.Controller, true) )
				bAny = true;
		}
		if ( OV.Weapons.Length == 0 )
		{
			Info = "noweapons ";
			return true;
		}
		return bAny;
	}
	if ( WP != None && WP.Gun != None )
	{
		Old = WP.Gun.FlashCount;
		WP.Gun.FireCountdown = 0;
		bAny = WP.Gun.AttemptFire(V.Controller, false) || WP.Gun.FlashCount != Old;
		Info = Info$WP.Gun.Class.Name$":"$(WP.Gun.FlashCount != Old)$" ";
		return bAny;
	}
	// Assault's turrets and vehicles fire their inventory weapon.
	if ( V.Weapon != None )
	{
		V.Fire(0);
		Info = Info$V.Weapon.Class.Name$" ";
		return true;
	}
	Info = "noweapon ";
	return true;
}

function VehicleStep()
{
	local ONSVehicle OV;
	local string Info;
	local float Dist;
	local Pawn P;
	local bool bRet;

	if ( !bVehListed )
		ListVehicles();
	if ( VIdx >= VClasses.Length + VExisting.Length )
	{
		if ( !bVehDone )
			log("QA: VEHDONE pass="$VPass@"fail="$VFail);
		bVehDone = true;
		return;
	}
	if ( VPhase > 0 && TestV == None )
	{
		VFinish("FAIL destroyed during test phase="$VPhase);
		return;
	}
	switch ( VPhase )
	{
	case 0:
		if ( VIdx < VClasses.Length )
		{
			bSpawnedV = true;
			TestV = SpawnTestVehicle( VClasses[VIdx] );
			if ( TestV == None )
			{
				VFinish("FAIL nospawn");
				return;
			}
		}
		else
		{
			bSpawnedV = false;
			TestV = VExisting[VIdx - VClasses.Length];
			if ( TestV == None || TestV.Driver != None || TestV.Health <= 0 )
			{
				TestV = None;
				VFinish("skip (gone or taken)");
				return;
			}
			if ( TestV.bNonHumanControl )
			{
				VFinish("skip (AI only, bNonHumanControl)");
				return;
			}
		}
		VPhase = 1;
		VPhaseTime = Level.TimeSeconds;
		break;
	case 1:
		// Let it settle, then a bot of the vehicle's team (red if none) gets in the way USE does.
		if ( Level.TimeSeconds - VPhaseTime < 2 )
			return;
		if ( BadVec(TestV.Location) )
		{
			VFinish("FAIL nan after spawn");
			return;
		}
		if ( TestV.Team < 2 )
			P = TeamPawn( TestV.Team );
		if ( P == None )
			P = TeamPawn(255);
		if ( P == None )
			return;
		if ( bSpawnedV )
			TestV.SetTeamNum( P.GetTeamNum() );
		PutNear( P, TestV );
		if ( TestV.FindEntryVehicle(P) == None )
			log("QA: VEH"@VName()@"note: not at the entry spot (bot route rule)");
		bRet = TestV.TryToDrive(P);
		if ( !bRet || TestV.Driver != P )
		{
			log("QA: VEH"@VName()@"TryToDrive returned"@bRet@"driver="$TestV.Driver@"controller="$TestV.Controller@"pawn's vehicle="$P.DrivenVehicle);
			// ONS vehicles upside down get flipped by the first USE.
			if ( TestV.NeedsFlip() )
			{
				VPhaseTime = Level.TimeSeconds;
				log("QA: VEH"@VName()@"flipped first");
				return;
			}
			VFinish("FAIL enter team="$TestV.Team@"pawnteam="$P.GetTeamNum()@"locked="$TestV.bTeamLocked@"nonhuman="$TestV.bNonHumanControl@"health="$TestV.Health@"driver="$TestV.Driver@"flip="$TestV.NeedsFlip()@"canenter="$Level.Game.CanEnterVehicle(TestV, P)@"entry="$(TestV.FindEntryVehicle(P) != None));
			return;
		}
		TestP = P;
		// The bot's own AI steers the vehicle it drives (AVehicle::moveToward / rotateToward set the
		// throttle), so it is parked: no state code, no goals, looking straight ahead.
		if ( AIController(TestV.Controller) != None )
		{
			TestV.Controller.GotoState('');
			TestV.Controller.MoveTarget = None;
			TestV.Controller.RouteGoal = None;
			TestV.Controller.Focus = None;
			TestV.Controller.FocalPoint = TestV.Location + 100000 * vector(TestV.Rotation);
		}
		VStart = TestV.Location;
		VStartZ = TestV.Location.Z;
		VMaxZ = VStartZ;
		VMaxSpeed = 0;
		VPhase = 2;
		VPhaseTime = Level.TimeSeconds;
		break;
	case 2:
		// Driving: Tick holds the throttle for 6 seconds.
		VMaxSpeed = FMax( VMaxSpeed, VSize(TestV.Velocity) );
		VMaxZ = FMax( VMaxZ, TestV.Location.Z );
		if ( BadVec(TestV.Location) || BadVec(TestV.Velocity) )
		{
			VFinish("FAIL nan while driving");
			return;
		}
		if ( Level.TimeSeconds - VPhaseTime < 6 )
			return;
		VPhase = 3;
		break;
	case 3:
		if ( !TryFire( TestV, Info ) )
			log("QA: VEH"@VName()@"fire: none fired ["$Info$"]");
		else
			log("QA: VEH"@VName()@"fire ok ["$Info$"]");
		VPhase = 4;
		VSeat = 0;
		VPhaseTime = Level.TimeSeconds;
		break;
	case 4:
		// Every weapon seat: a second bot gets in, fires, gets out.
		OV = ONSVehicle(TestV);
		if ( OV == None || VSeat >= OV.WeaponPawns.Length )
		{
			VPhase = 5;
			return;
		}
		if ( SeatP == None )
		{
			SeatP = TeamPawn( TestP.GetTeamNum(), TestP );
			if ( SeatP == None )
			{
				log("QA: VEH"@VName()@"seat"@VSeat@"no second bot");
				VPhase = 5;
				return;
			}
			PutNear( SeatP, TestV, OV.WeaponPawns[VSeat] );
			if ( !OV.WeaponPawns[VSeat].TryToDrive(SeatP) || OV.WeaponPawns[VSeat].Driver != SeatP )
			{
				log("QA: VEH"@VName()@"seat"@VSeat@OV.WeaponPawns[VSeat].Class.Name@"FAIL enter");
				VFail++;
				SeatP = None;
				VSeat++;
			}
			return;
		}
		Info = "";
		TryFire( OV.WeaponPawns[VSeat], Info );
		if ( OV.WeaponPawns[VSeat].KDriverLeave(false) || OV.WeaponPawns[VSeat].KDriverLeave(true) )
			log("QA: VEH"@VName()@"seat"@VSeat@OV.WeaponPawns[VSeat].Class.Name@"ok fire=["$Info$"]"@"out="$(SeatP.DrivenVehicle == None));
		else
		{
			log("QA: VEH"@VName()@"seat"@VSeat@"FAIL leave");
			VFail++;
		}
		SeatP = None;
		VSeat++;
		break;
	case 5:
		Dist = VSize(TestV.Location - VStart);
		Info = "moved="$int(Dist)@"maxspeed="$int(VMaxSpeed)@"rise="$int(VMaxZ - VStartZ);
		if ( TestV.Driver == None )
		{
			// Bots leave vehicles and turrets on their own (their AI), which is a clean exit too.
			if ( TestP != None && !TestP.bDeleteMe && TestP.Health > 0 && TestP.DrivenVehicle == None )
				VFinish("ok (bot got out by itself) "$Info);
			else
				VFinish("FAIL driver gone before leaving "$Info);
			return;
		}
		if ( !TestV.KDriverLeave(false) )
		{
			if ( !TestV.KDriverLeave(true) )
			{
				VFinish("FAIL leave "$Info);
				return;
			}
			Info = Info@"(leave needed force: no room)";
		}
		if ( TestP.DrivenVehicle != None || TestV.Driver != None || TestP.bDeleteMe )
		{
			VFinish("FAIL still inside "$Info);
			return;
		}
		if ( Dist < 100 && !TestV.IsA('ONSStationaryWeaponPawn') && !TestV.IsA('ASTurret') && ONSWeaponPawn(TestV) == None && !TestV.IsA('ASVehicle') )
			VFinish("FAIL stuck "$Info);
		else
			VFinish("ok "$Info);
		break;
	}
}

function Tick( float DeltaTime )
{
	if ( VPhase == 2 && TestV != None && TestV.Driver != None )
	{
		TestV.Throttle = 1.0;
		TestV.Steering = 0.3;
		TestV.Rise = 1.0;
		// The parked bot's native rotateToward zeroes Throttle unless the vehicle counts as moving.
		TestV.VehicleMovingTime = Level.TimeSeconds + 1;
	}
}

defaultproperties
{
	QAStep=20
	QAVehDelay=5
	LastWave=-1
	LastRound=255
	LastAttackers=255
	WaveMonsters=" "
}
