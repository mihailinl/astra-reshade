// Astra in The Witcher 3 (astra-reshade, runners/redengine/witcher3): every frame this hands the game's camera and the
// player to AstraW3.addon64, through an array of 292 floats the provider finds in the game's memory by its first four
// values (a marker no game value has). The provider writes back where she stands ([28..30]); the script answers with
// the ground's height there ([31], [32]). A new file only, no vanilla script overridden: it needs no Script Merger.
//
//  [0..3]   the marker 1234.5, -8765.25, 31337, -2717.75     [4]  the frame's number (first)   [95] the same (last)
//           (the marker's last value names this layout: the 64-float one before her feet ended it with -2718.75, the one of 128
//           before the kept records with -2718.5, the one of 200 before her size with -2718.25, the one of 201
//           before the lines of her rests with -2718.0)
//  [5..7]   camera position (world: metres, Z up)           [8..10] its forward   [11..13] its up   [14] GetFov()
//  [15..17] the player's position   [18..20] his forward    [21..23] his velocity (m/s)
//  [24]     flags: 1 paused, 2 loading screen, 4 dialogue or cutscene, 8 free camera, 16 on a horse, 32 in a boat,
//           64 swimming or diving, 128 indoors
//  [25..27] the camera's own projection of (camera + 10 forward + right + up): x, y in -1..1 (y down), 1 if it worked
//  [28..30] where she stands (written by the provider)      [31] the ground's height there   [32] 1 if found
//           (the static world's collision - terrain, rocks, floors - by a ray down; else the navmesh's, which floats
//           up to ~0.3 m above the drawn ground: she stood in the air on it, her shadow off her feet)
//  [33]     the game camera's CCameraComponent.nearPlane (the engine's enum, as a number; -1: no component)
//  [34]     its customClippingPlanes.nearPlaneDistance   [35] its fov
//  [36..37] her nominal spot beside Geralt (written by the provider)   the answer: [38..39] the spot it is about,
//  [40]     1 if that spot is free (no fence, wall, tree within 0.35 m, and none between Geralt and it), [41..42] the
//           nearest free spot, [43] 1 if found
//  [44..45] her goal (written by the provider)   [46] 1: she is on her way there (0: she stands)
//  the answer: [47..48] the goal it is about, [49] 0 the straight way is clear, 1 not: [50..51] the next point of a
//           way around (Geralt's trail, a corner), 2 no way found
//  [52]     the game's clock (hours, 0..24)   [53] how clear the sky is (the weather: 1 clear .. 0.1 rain, fog, snow)
//  [54..56] toward the sun or the moon (written by the provider), [57] how high her chest is, 0: there is none   the answer: [58] 1 if nothing
//           stands between her chest and it (a house, a cliff, a tree's trunk), [59] 1 if answered
//  [60]     the navmesh's height where she stands (for the log)   [61] 1 if found
//  [62..63] a place she may gather at, where her star flies (written by the provider), then [91] the question's number
//  the answer: [93] the floor's height there, [94] 0 not free (as [40]) or no floor / 1 free, but a drop beside it / 2 free
//           with ground on every side, then [92] the question's number
//  [64..67] her left foot (written by the provider): x, y, z, 1 if known   [68..71] her right foot
//  the answer, every 3rd frame: [72..78] left: the x, y it is about, the ground's height under it, its up (x, y, z), 1 if
//           found (the static world's collision by a ray down, as her own ground)   [79..85] right
//  Astra Link (what her AI hears), every 3rd frame: [86] Geralt's vitality 0..1   [87] 1 in combat + 2 dead
//  [88]     his region (AstraAreaCode: the journal's area, Velen told apart from Novigrad's No Man's Land)
//  [89]     how many objectives he tracked this script saw done since it started (AstraGoalWatch; a load starts it at 0)
//  [90]     1: [86..89] are written (a script from before Astra Link leaves them 0: no health of 0 is a death then)
//  [96..199] the last four records, 26 floats each, record n in the place n % 4: its number, [5..27], [61], the number again;
//           the newest is the next tick's, written at the end of this frame (AstraEarly)
//  [200]    how much farther off Geralt she stands for the size the player gave her, 1 or more (written by the provider)
//  [201]    how many straight lines the provider asks about (a place for her to sit or lie down), 8 at most, then 7 floats
//           each: 0 her floor, 1 what is in her way, 2 a wall to lean on; its begin x, y, z; its end; then [258] the
//           question's number
//  the answer: [259..290] per line: 1 if it meets something, where (x, y, z); then [291] the question's number

@addField(CR4Player)
var astraOut : array<float>;

@addField(CR4Player)
var astraClock : float;

// Geralt's trail (a point every 0.7 m, the newest 48): he got through there, so it is a way around a fence for her
@addField(CR4Player)
var astraTrail : array<Vector>;

// the point of her way around she heads for now: kept while she still sees it
@addField(CR4Player)
var astraWay : Vector;

@addField(CR4Player)
var astraHasWay : bool;

// the frames since the last search for a free spot or a way: those run every 3rd frame
@addField(CR4Player)
var astraPlan : int;

// how many ways through water may still be measured this frame (AstraWade: a dozen rays each)
@addField(CR4Player)
var astraWades : int;

// what her ground is: the terrain and the static world (rocks, floors, bridges), never a bush or a body
@addField(CR4Player)
var astraGroundGroups : array<name>;

// goal_reached (AstraGoalWatch): the objective Geralt tracks, the one he tracked before it, whether each was still
// active at the last look, and how many of them went from active to done
@addField(CR4Player)
var astraGoals : int;

@addField(CR4Player)
var astraObj : CJournalQuestObjective;

@addField(CR4Player)
var astraObjActive : bool;

@addField(CR4Player)
var astraPrevObj : CJournalQuestObjective;

@addField(CR4Player)
var astraPrevActive : bool;

@addField(CR4Player)
var astraPrevLooks : int;

@wrapMethod(CR4Player) function InitTargeting()
{
	wrappedMethod();
	AstraStart();
}

@addMethod(CR4Player) function AstraStart()
{
	var i : int;

	if (astraOut.Size() != 292)
	{
		astraOut.Clear();
		for (i = 0; i < 292; i += 1)
		{
			astraOut.PushBack(0.0);
		}
	}
	astraOut[0] = 1234.5;
	astraOut[1] = -8765.25;
	astraOut[2] = 31337.0;
	astraOut[3] = -2717.75;
	astraGroundGroups.Clear();
	astraGroundGroups.PushBack('Terrain');
	astraGroundGroups.PushBack('Static');
	// before the frame's physics: the player and the camera are then both the last frame's. In the timers' own group
	// (TICK_Main) the player has already moved and the camera has not, and whatever follows both was thrown a step back
	// and forth (measured in all six groups; the others agree as well, but with a camera one frame newer)
	RemoveTimer('AstraTick', TICK_PrePhysics);
	AddTimer('AstraTick', 0.0, true, false, TICK_PrePhysics);
	// ...and the same record at the end of its own frame, kept with the three before it: a picture is now and then drawn
	// before its tick, or after the next one
	RemoveTimer('AstraEarly', TICK_PostUpdateTransform);
	AddTimer('AstraEarly', 0.0, true, false, TICK_PostUpdateTransform);
}

// The next tick's camera, player and clock ahead of it, in its place of the four from [96] on.
@addMethod(CR4Player) timer function AstraEarly(dt : float, id : int)
{
	var seq : float;
	var n, at : int;

	if (astraOut.Size() != 292 || !theGame.GetWorld().GetCameraDirector())
	{
		return;
	}
	seq = astraOut[4] + 1.0;
	if (seq > 1000000.0)
	{
		seq = 1.0;
	}
	n = (int)seq;
	at = 96 + 26 * (n % 4);
	astraOut[at] = seq;
	AstraView(at - 4);
	astraOut[at + 24] = astraClock + 2.0;
	astraOut[at + 25] = seq;
}

// The camera and the player into [5..27], `at` further on.
@addMethod(CR4Player) function AstraView(at : int)
{
	var cam : CCameraDirector;
	var p, f, u, r, v, q : Vector;
	var x, y, flags : float;
	var mac : CMovingAgentComponent;

	cam = theGame.GetWorld().GetCameraDirector();
	p = cam.GetCameraPosition();
	f = cam.GetCameraForward();
	u = cam.GetCameraUp();
	r = cam.GetCameraRight();
	astraOut[at + 5] = p.X;
	astraOut[at + 6] = p.Y;
	astraOut[at + 7] = p.Z;
	astraOut[at + 8] = f.X;
	astraOut[at + 9] = f.Y;
	astraOut[at + 10] = f.Z;
	astraOut[at + 11] = u.X;
	astraOut[at + 12] = u.Y;
	astraOut[at + 13] = u.Z;
	astraOut[at + 14] = cam.GetFov();

	q = p + f * 10.0 + r + u;
	q.W = 1.0;
	x = 0.0;
	y = 0.0;
	if (cam.WorldVectorToViewRatio(q, x, y))
	{
		astraOut[at + 25] = x;
		astraOut[at + 26] = y;
		astraOut[at + 27] = 1.0;
	}
	else
	{
		astraOut[at + 27] = 0.0;
	}

	p = GetWorldPosition();
	f = GetWorldForward();
	astraOut[at + 15] = p.X;
	astraOut[at + 16] = p.Y;
	astraOut[at + 17] = p.Z;
	astraOut[at + 18] = f.X;
	astraOut[at + 19] = f.Y;
	astraOut[at + 20] = f.Z;
	mac = GetMovingAgentComponent();
	if (mac)
	{
		v = mac.GetVelocity();
		astraOut[at + 21] = v.X;
		astraOut[at + 22] = v.Y;
		astraOut[at + 23] = v.Z;
	}

	flags = 0.0;
	if (theGame.IsPaused())
	{
		flags += 1.0;
	}
	if (theGame.IsLoadingScreenVideoPlaying())
	{
		flags += 2.0;
	}
	if (theGame.IsDialogOrCutscenePlaying())
	{
		flags += 4.0;
	}
	if (theGame.IsFreeCameraEnabled())
	{
		flags += 8.0;
	}
	if (IsUsingHorse())
	{
		flags += 16.0;
	}
	if (IsUsingBoat())
	{
		flags += 32.0;
	}
	if (IsSwimming() || IsDiving())
	{
		flags += 64.0;
	}
	if (IsInInterior())
	{
		flags += 128.0;
	}
	astraOut[at + 24] = flags;
}

@addMethod(CR4Player) timer function AstraTick(dt : float, id : int)
{
	var cam : CCameraDirector;
	var p, f, u, r, v, q, her : Vector;
	var x, y, z, seq, flags : float;
	var mac : CMovingAgentComponent;
	var cc : CCameraComponent;
	var spot, safe, goal, way : Vector;
	var plan, onNav : bool;
	var status : int;
	var gt : GameTime;
	var hit, nrm : Vector;

	if (astraOut.Size() != 292)
	{
		return;
	}
	cam = theGame.GetWorld().GetCameraDirector();
	if (!cam)
	{
		return;
	}
	seq = astraOut[4] + 1.0;
	if (seq > 1000000.0)
	{
		seq = 1.0;
	}
	astraOut[4] = seq;
	// the clock of the camera below: the world's steps before this one (the camera is the last frame's), 2 to 66 s, over again
	astraOut[61] = astraClock + 2.0;
	astraClock += dt;
	if (astraClock >= 64.0)
	{
		astraClock -= 64.0;
	}

	AstraView(0);
	p = GetWorldPosition();
	f = GetWorldForward();
	AstraTrailAdd(p);
	gt = theGame.GetGameTime();
	astraOut[52] = (float)GameTimeHours(gt) + (float)GameTimeMinutes(gt) / 60.0 + (float)GameTimeSeconds(gt) / 3600.0;
	astraOut[53] = AstraSkyClear(GetWeatherConditionName());
	astraPlan += 1;
	plan = astraPlan >= 3;
	if (plan)
	{
		astraPlan = 0;
	}

	cc = (CCameraComponent)theGame.GetGameCamera().GetComponentByClassName('CCameraComponent');
	if (cc)
	{
		astraOut[33] = (float)(int)cc.nearPlane;
		astraOut[34] = cc.customClippingPlanes.nearPlaneDistance;
		astraOut[35] = cc.fov;
	}
	else
	{
		astraOut[33] = -1.0;
	}

	if (astraOut[28] != 0.0 || astraOut[29] != 0.0)
	{
		her = Vector(astraOut[28], astraOut[29], astraOut[30] + 1.5, 1.0);
		z = 0.0;
		if (theGame.GetWorld().NavigationComputeZ(her, astraOut[30] - 3.0, astraOut[30] + 1.5, z))
		{
			astraOut[60] = z;
			onNav = true;
		}
		else
		{
			astraOut[60] = -100000.0;
		}
		// the drawn ground is the static world's collision (the navmesh floats over it): a ray down from 1 m over her
		q = Vector(astraOut[28], astraOut[29], astraOut[30] + 1.0, 1.0);
		v = Vector(astraOut[28], astraOut[29], astraOut[30] - 3.0, 1.0);
		if (theGame.GetWorld().StaticTrace(q, v, hit, nrm, astraGroundGroups))
		{
			astraOut[31] = hit.Z;
			astraOut[32] = 1.0;
		}
		else if (onNav)
		{
			astraOut[31] = astraOut[60];
			astraOut[32] = 1.0;
		}
		else
		{
			astraOut[32] = 0.0;
		}
	}
	astraWades = 6;
	if (astraOut[91] != astraOut[92])
	{
		AstraGatherSpot(p);
	}
	if (astraOut[258] != astraOut[291])
	{
		AstraLines();
	}
	if (astraOut[36] != 0.0 || astraOut[37] != 0.0)
	{
		spot = Vector(astraOut[36], astraOut[37], p.Z, 1.0);
		astraOut[38] = spot.X;
		astraOut[39] = spot.Y;
		if (AstraSpotFree(p, spot))
		{
			astraOut[40] = 1.0;
		}
		else
		{
			astraOut[40] = 0.0;
			if (plan)
			{
				if (AstraSpotAround(p, spot, safe))
				{
					astraOut[41] = safe.X;
					astraOut[42] = safe.Y;
					astraOut[43] = 1.0;
				}
				else if (theGame.GetWorld().NavigationFindSafeSpot(spot, 0.35, 3.0, safe) && AstraClear(p, safe))
				{
					astraOut[41] = safe.X;
					astraOut[42] = safe.Y;
					astraOut[43] = 1.0;
				}
				else
				{
					astraOut[43] = 0.0;
				}
			}
		}
	}
	// her in the sun: a ray from her chest toward it, every 3rd frame
	if (plan && astraOut[57] > 0.5 && (astraOut[28] != 0.0 || astraOut[29] != 0.0))
	{
		her = Vector(astraOut[28], astraOut[29], astraOut[30] + astraOut[57], 1.0);
		q = her + Vector(astraOut[54], astraOut[55], astraOut[56], 0.0) * 80.0;
		q.W = 1.0;
		if (theGame.GetWorld().StaticTrace(her, q, hit, nrm))
		{
			astraOut[58] = 0.0;
		}
		else
		{
			astraOut[58] = 1.0;
		}
		astraOut[59] = 1.0;
	}
	if (plan && astraOut[46] > 0.5)
	{
		her = Vector(astraOut[28], astraOut[29], astraOut[30], 1.0);
		goal = Vector(astraOut[44], astraOut[45], p.Z, 1.0);
		astraWades = 6;
		status = AstraWay(her, goal, way);
		astraOut[47] = goal.X;
		astraOut[48] = goal.Y;
		astraOut[49] = (float)status;
		astraOut[50] = way.X;
		astraOut[51] = way.Y;
	}
	// the ground under each of her feet (her legs put them on a step, a kerb, a slope), every 3rd frame
	if (plan)
	{
		AstraFootGround(64, 72);
		AstraFootGround(68, 79);
		AstraLinkFacts();
	}
	astraOut[95] = seq;
}

// What Astra's AI hears through Astra Link (AstraW3.addon64 hands it to the add-on): [86..89], every 3rd frame.
@addMethod(CR4Player) function AstraLinkFacts()
{
	var f : float;

	astraOut[86] = GetStatPercents(BCS_Vitality);
	f = 0.0;
	if (IsInCombat())
	{
		f += 1.0;
	}
	if (!IsAlive())
	{
		f += 2.0;
	}
	astraOut[87] = f;
	astraOut[88] = AstraAreaCode(theGame.GetCommonMapManager().GetCurrentJournalAreaByPosition(GetWorldPosition()));
	AstraGoalWatch();
	astraOut[89] = (float)astraGoals;
	astraOut[90] = 1.0;
}

// The journal's area as a number (common/link_facts.hpp witcher3_region: 1 white_orchard .. 9 toussaint; 0 none).
@addMethod(CR4Player) function AstraAreaCode(area : name) : float
{
	switch (area)
	{
		case 'AN_Prologue_Village':
		case 'AN_Prologue_Village_Winter':
			return 1.0;
		case 'AN_Velen':
			return 2.0;
		case 'AN_NMLandNovigrad':
			return 3.0;
		case 'AN_Skellige_ArdSkellig':
			return 4.0;
		case 'AN_Kaer_Morhen':
			return 5.0;
		case 'AN_Wyzima':
			return 6.0;
		case 'AN_Island_of_Myst':
			return 7.0;
		case 'AN_Spiral':
			return 8.0;
		case 'AN_Bob':
		case 'AN_Dlc_Bob':
			return 9.0;
	}
	return 0.0;
}

// An objective Geralt tracks (the journal's highlighted one) that goes from active to done is a goal reached. The one he
// tracked before stays watched for 300 looks (~15 s at 60 fps): the game may mark it done after it highlights the next.
@addMethod(CR4Player) function AstraGoalWatch()
{
	var jm : CWitcherJournalManager;
	var cur : CJournalQuestObjective;
	var st : EJournalStatus;

	jm = theGame.GetJournalManager();
	if (!jm)
	{
		return;
	}
	cur = jm.GetHighlightedObjective();
	if (cur != astraObj)
	{
		astraPrevObj = astraObj;
		astraPrevActive = astraObjActive;
		astraPrevLooks = 0;
		astraObj = cur;
		astraObjActive = false;
		if (cur)
		{
			astraObjActive = jm.GetEntryStatus(cur) == JS_Active;
		}
	}
	else if (astraObj)
	{
		st = jm.GetEntryStatus(astraObj);
		if (astraObjActive && st == JS_Success)
		{
			astraGoals += 1;
		}
		astraObjActive = st == JS_Active;
	}
	if (astraPrevObj && astraPrevLooks < 300)
	{
		astraPrevLooks += 1;
		st = jm.GetEntryStatus(astraPrevObj);
		if (astraPrevActive && st == JS_Success)
		{
			astraGoals += 1;
			astraPrevActive = false;
		}
		else if (st != JS_Active)
		{
			astraPrevActive = false;
		}
	}
}

// A place she may gather at: free as her spots are, the floor within 1.5 m of Geralt's height, and ground half a metre off
// on every side no more than 0.6 m lower or higher (a roof's edge, a pier). One question a tick, seven rays at most.
@addMethod(CR4Player) function AstraGatherSpot(p : Vector)
{
	var w : CWorld;
	var spot, at, q, v, hit, nrm : Vector;
	var i : int;
	var n, said : float;

	n = astraOut[91];
	said = 0.0;
	w = theGame.GetWorld();
	spot = Vector(astraOut[62], astraOut[63], p.Z, 1.0);
	if (AstraSpotFree(p, spot))
	{
		q = Vector(spot.X, spot.Y, p.Z + 1.5, 1.0);
		v = Vector(spot.X, spot.Y, p.Z - 1.5, 1.0);
		if (w.StaticTrace(q, v, at, nrm, astraGroundGroups))
		{
			astraOut[93] = at.Z;
			said = 2.0;
			for (i = 0; i < 4 && said > 1.5; i += 1)
			{
				q = Vector(at.X, at.Y, at.Z + 0.6, 1.0);
				if (i == 0)
				{
					q.X += 0.5;
				}
				else if (i == 1)
				{
					q.X -= 0.5;
				}
				else if (i == 2)
				{
					q.Y += 0.5;
				}
				else
				{
					q.Y -= 0.5;
				}
				v = q;
				v.Z = at.Z - 0.6;
				if (!w.StaticTrace(q, v, hit, nrm, astraGroundGroups))
				{
					said = 1.0;
				}
			}
		}
	}
	astraOut[94] = said;
	astraOut[92] = n;
}

// What each line meets first: the terrain and the static world for her floor and for a wall, anything solid for what is in
// her way. A floor under water is none: nobody sits down in it.
@addMethod(CR4Player) function AstraLines()
{
	var w : CWorld;
	var q, v, hit, nrm : Vector;
	var i, n, at, to : int;
	var number : float;
	var met : bool;

	number = astraOut[258];
	w = theGame.GetWorld();
	n = Min((int)astraOut[201], 8);
	for (i = 0; i < n; i += 1)
	{
		at = 202 + 7 * i;
		to = 259 + 4 * i;
		q = Vector(astraOut[at + 1], astraOut[at + 2], astraOut[at + 3], 1.0);
		v = Vector(astraOut[at + 4], astraOut[at + 5], astraOut[at + 6], 1.0);
		if (astraOut[at] == 1.0)
		{
			met = w.StaticTrace(q, v, hit, nrm);
		}
		else
		{
			met = w.StaticTrace(q, v, hit, nrm, astraGroundGroups);
		}
		if (met && astraOut[at] == 0.0 && w.GetWaterLevel(hit, true) > hit.Z + 0.05)
		{
			met = false;
		}
		if (met)
		{
			astraOut[to] = 1.0;
			astraOut[to + 1] = hit.X;
			astraOut[to + 2] = hit.Y;
			astraOut[to + 3] = hit.Z;
		}
		else
		{
			astraOut[to] = 0.0;
		}
	}
	astraOut[291] = number;
}

// The ground under one of her feet: the provider wrote the foot at [f..f+2], [f+3] 1 if it knows it. The answer at [a..]:
// the x, y it is about, the static world's height under it (terrain, rocks, floors: a ray down from half a metre over the
// foot to most of a metre under it, as her own ground), its up, 1 if found.
@addMethod(CR4Player) function AstraFootGround(f : int, a : int)
{
	var q, v, hit, nrm : Vector;

	astraOut[a] = astraOut[f];
	astraOut[a + 1] = astraOut[f + 1];
	if (astraOut[f + 3] < 0.5)
	{
		astraOut[a + 6] = 0.0;
		return;
	}
	q = Vector(astraOut[f], astraOut[f + 1], astraOut[f + 2] + 0.5, 1.0);
	v = Vector(astraOut[f], astraOut[f + 1], astraOut[f + 2] - 0.8, 1.0);
	if (theGame.GetWorld().StaticTrace(q, v, hit, nrm, astraGroundGroups))
	{
		astraOut[a + 2] = hit.Z;
		astraOut[a + 3] = nrm.X;
		astraOut[a + 4] = nrm.Y;
		astraOut[a + 5] = nrm.Z;
		astraOut[a + 6] = 1.0;
	}
	else
	{
		astraOut[a + 6] = 0.0;
	}
}

// How clear the sky is in this weather: 1 wherever the game's sun still shines through, 0.1 in rain, fog or snow (her
// shadow's strength and her sun's follow it)
@addMethod(CR4Player) function AstraSkyClear(w : name) : float
{
	var s : string;
	// the game's sun is never DIMMED by its clouds, only covered by them from time to time: Geralt's shadow was as
	// sharp and dark as on a clear day at 18:07 (grey sky) and 13:00 (heavy clouds), and gone a few seconds later under
	// a passing cloud (2026-12-07). A weaker shadow of hers matched neither: at 0.7 it was half as dark as his. So every
	// weather the sun shows in casts her shadow in full; only rain, fog and snow, where the game's own shadows go, put
	// it out - by name, so a region's own weathers (Skellige's, Toussaint's) are caught by the same words.
	if (w == 'WT_Mid_Clouds_Fog' || w == 'WT_Sun_Shower')
	{
		return 1.0;
	}
	if (w == 'WT_Wild_Hunt' || w == 'WT_Battle' || w == 'WT_Battle_Forest')
	{
		return 0.1;
	}
	s = StrLower(NameToString(w));
	if (StrFindFirst(s, "rain") >= 0 || StrFindFirst(s, "storm") >= 0 || StrFindFirst(s, "fog") >= 0 ||
		StrFindFirst(s, "snow") >= 0 || StrFindFirst(s, "blizzard") >= 0)
	{
		return 0.1;
	}
	return 1.0;
}

// Is the straight way from a to b clear on the navmesh for her (0.3 m wide)? The end points' heights are ours, not the
// navmesh's: they are not checked.
@addMethod(CR4Player) function AstraClear(a : Vector, b : Vector) : bool
{
	return theGame.GetWorld().NavigationLineTest(a, b, 0.3, false, true) || AstraWade(a, b);
}

// In the water the navmesh has holes, while Geralt wades there and she after him: over them the way from a to b is clear
// when it is 8 m at most, its bottom lies nowhere deeper than 1.1 m (measured every metre: past that she would go under),
// and nothing solid stands in it at her knees and her chest, 0.3 m to either side of her. One end at least is out in the
// water; the other may be its shore, up to 0.5 m over it - never a way down a bank.
@addMethod(CR4Player) function AstraWade(a : Vector, b : Vector) : bool
{
	var w : CWorld;
	var level, d, low, k, h : float;
	var i, n : int;
	var q, v, side, hit, nrm : Vector;

	d = VecDistance2D(a, b);
	if (astraWades <= 0 || d > 8.0 || d < 0.05)
	{
		return false;
	}
	w = theGame.GetWorld();
	level = w.GetWaterLevel(a, true);
	if (a.Z - level > 0.5 || level - a.Z > 1.1 || AbsF(w.GetWaterLevel(b, true) - level) > 0.3)
	{
		return false;
	}
	astraWades -= 1;
	n = CeilF(d);
	low = level;
	for (i = 1; i <= n; i += 1)
	{
		k = (float)i / (float)n;
		q = Vector(a.X + (b.X - a.X) * k, a.Y + (b.Y - a.Y) * k, level + 2.0, 1.0);
		v = q;
		v.Z = level - 1.1;
		if (!w.StaticTrace(q, v, hit, nrm, astraGroundGroups) || hit.Z - level > 0.5)
		{
			return false;
		}
		low = hit.Z;
	}
	if (level - a.Z < 0.3 && level - low < 0.3)
	{
		return false;
	}
	side = Vector((a.Y - b.Y) / d * 0.3, (b.X - a.X) / d * 0.3, 0.0, 0.0);
	for (i = 0; i < 4; i += 1)
	{
		if (i < 2)
		{
			q = a + side;
			v = b + side;
		}
		else
		{
			q = a - side;
			v = b - side;
		}
		h = 0.5;
		if (i == 1 || i == 3)
		{
			h = 1.1;
		}
		q.Z = a.Z + h;
		v.Z = low + h;
		q.W = 1.0;
		v.W = 1.0;
		if (w.StaticTrace(q, v, hit, nrm))
		{
			return false;
		}
	}
	return true;
}

// Her spot is free: no fence, wall or tree within 0.35 m of it, and none between Geralt and it (a spot behind a fence
// is not hers: she would stand on its other side)
@addMethod(CR4Player) function AstraSpotFree(p : Vector, spot : Vector) : bool
{
	return (theGame.GetWorld().NavigationCircleTest(spot, 0.35) && AstraClear(p, spot)) || AstraWade(p, spot);
}

@addMethod(CR4Player) function AstraTrailAdd(p : Vector)
{
	var n : int;
	var d : float;

	n = astraTrail.Size();
	if (n > 0)
	{
		d = VecDistance2D(astraTrail[n - 1], p);
		if (d < 0.7)
		{
			return;
		}
		if (d > 10.0)
		{
			// a fast travel, a load: an old trail leads nowhere
			astraTrail.Clear();
			astraHasWay = false;
		}
	}
	astraTrail.PushBack(p);
	if (astraTrail.Size() > 48)
	{
		astraTrail.Erase(0);
	}
}

// The nearest free spot around Geralt: a big Astra's first at the distance she has at her usual size ([200]); her offset from him nearer (0.7), then turned by +-30, +-60 ... 180 degrees at
// its own distance, then the same nearer (the provider's follow brain: free_spot_around)
@addMethod(CR4Player) function AstraSpotAround(p : Vector, spot : Vector, out safe : Vector) : bool
{
	var i, k : int;
	var ox, oy, a, sc : float;
	var cand : Vector;

	ox = spot.X - p.X;
	oy = spot.Y - p.Y;
	if (astraOut[200] > 1.0)
	{
		cand = Vector(p.X + ox / astraOut[200], p.Y + oy / astraOut[200], p.Z, 1.0);
		if (AstraSpotFree(p, cand))
		{
			safe = cand;
			return true;
		}
	}
	for (i = 0; i < 25; i += 1)
	{
		if (i == 0)
		{
			a = 0.0;
			sc = 0.7;
		}
		else
		{
			k = i;
			sc = 1.0;
			if (k > 12)
			{
				k -= 12;
				sc = 0.7;
			}
			a = Deg2Rad(30.0 * (float)((k + 1) / 2));
			if ((k / 2) * 2 == k)
			{
				a = -a;
			}
		}
		cand = Vector(p.X + (ox * CosF(a) - oy * SinF(a)) * sc, p.Y + (ox * SinF(a) + oy * CosF(a)) * sc, p.Z, 1.0);
		if (AstraSpotFree(p, cand))
		{
			safe = cand;
			return true;
		}
	}
	return false;
}

// Her way from where she stands to her goal (the provider's follow brain: find_way): 0 the straight way is clear; 1 it
// is not, `way` is the next point - the one she heads for now while she still sees it, else the newest point of
// Geralt's trail she sees, else a corner 2 or 4 m off the straight way that sees both her and the goal; 2 none found.
// At most 15 line tests.
@addMethod(CR4Player) function AstraWay(her : Vector, goal : Vector, out way : Vector) : int
{
	var i, k, budget : int;
	var t, c : Vector;
	var dx, dy, d, a, r : float;

	if (AstraClear(her, goal))
	{
		astraHasWay = false;
		return 0;
	}
	budget = 14;
	if (astraHasWay && VecDistance2D(astraWay, her) > 0.4)
	{
		budget -= 1;
		if (AstraClear(her, astraWay))
		{
			way = astraWay;
			return 1;
		}
	}
	for (i = astraTrail.Size() - 1; i >= 0 && budget > 0; i -= 2)
	{
		t = astraTrail[i];
		if (VecDistance2D(t, her) >= 0.6)
		{
			budget -= 1;
			if (AstraClear(her, t))
			{
				astraWay = t;
				astraHasWay = true;
				way = t;
				return 1;
			}
		}
	}
	dx = goal.X - her.X;
	dy = goal.Y - her.Y;
	d = SqrtF(dx * dx + dy * dy);
	if (d < 0.001)
	{
		astraHasWay = false;
		return 2;
	}
	for (k = 0; k < 12 && budget >= 2; k += 1)
	{
		r = 2.0;
		i = k;
		if (k >= 6)
		{
			r = 4.0;
			i = k - 6;
		}
		a = Deg2Rad(45.0 * (float)(i / 2 + 1));
		if ((i / 2) * 2 != i)
		{
			a = -a;
		}
		c = Vector(her.X + (dx * CosF(a) - dy * SinF(a)) / d * r, her.Y + (dx * SinF(a) + dy * CosF(a)) / d * r, her.Z, 1.0);
		budget -= 2;
		if (AstraClear(her, c) && AstraClear(c, goal))
		{
			astraWay = c;
			astraHasWay = true;
			way = c;
			return 1;
		}
	}
	astraHasWay = false;
	return 2;
}
