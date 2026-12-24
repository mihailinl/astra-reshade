// Astra in The Witcher 3 (astra-reshade, runners/redengine/witcher3): every frame this hands the game's camera and the
// player to AstraW3.addon64, through an array of 96 floats the provider finds in the game's memory by its first four
// values (a marker no game value has). The provider writes back where she stands ([28..30]); the script answers with
// the ground's height there ([31], [32]). A new file only, no vanilla script overridden: it needs no Script Merger.
//
//  [0..3]   the marker 1234.5, -8765.25, 31337, -2718.5      [4]  the frame's number (first)   [95] the same (last)
//           (the marker's last value names this layout: the 64-float one before her feet ended it with -2718.75)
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
//  [54..56] toward the sun or the moon (written by the provider), [57] 1 if it is   the answer: [58] 1 if nothing
//           stands between her chest and it (a house, a cliff, a tree's trunk), [59] 1 if answered
//  [60]     the navmesh's height where she stands (for the log)   [61] 1 if found
//  [64..67] her left foot (written by the provider): x, y, z, 1 if known   [68..71] her right foot
//  the answer, every 3rd frame: [72..78] left: the x, y it is about, the ground's height under it, its up (x, y, z), 1 if
//           found (the static world's collision by a ray down, as her own ground)   [79..85] right
//  Astra Link (what her AI hears), every 3rd frame: [86] Geralt's vitality 0..1   [87] 1 in combat + 2 dead
//  [88]     his region (AstraAreaCode: the journal's area, Velen told apart from Novigrad's No Man's Land)
//  [89]     how many objectives he tracked this script saw done since it started (AstraGoalWatch; a load starts it at 0)
//  [90]     1: [86..89] are written (a script from before Astra Link leaves them 0: no health of 0 is a death then)

@addField(CR4Player)
var astraOut : array<float>;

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

	if (astraOut.Size() != 96)
	{
		astraOut.Clear();
		for (i = 0; i < 96; i += 1)
		{
			astraOut.PushBack(0.0);
		}
	}
	astraOut[0] = 1234.5;
	astraOut[1] = -8765.25;
	astraOut[2] = 31337.0;
	astraOut[3] = -2718.5;
	astraGroundGroups.Clear();
	astraGroundGroups.PushBack('Terrain');
	astraGroundGroups.PushBack('Static');
	RemoveTimer('AstraTick');
	AddTimer('AstraTick', 0.0, true);
}

@addMethod(CR4Player) timer function AstraTick(dt : float, id : int)
{
	var cam : CCameraDirector;
	var p, f, u, r, v, q, her : Vector;
	var x, y, z, seq, flags : float;
	var mac : CMovingAgentComponent;
	var cc : CCameraComponent;
	var spot, safe, goal, way : Vector;
	var plan : bool;
	var status : int;
	var gt : GameTime;
	var hit, nrm : Vector;

	if (astraOut.Size() != 96)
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

	p = cam.GetCameraPosition();
	f = cam.GetCameraForward();
	u = cam.GetCameraUp();
	r = cam.GetCameraRight();
	astraOut[5] = p.X;
	astraOut[6] = p.Y;
	astraOut[7] = p.Z;
	astraOut[8] = f.X;
	astraOut[9] = f.Y;
	astraOut[10] = f.Z;
	astraOut[11] = u.X;
	astraOut[12] = u.Y;
	astraOut[13] = u.Z;
	astraOut[14] = cam.GetFov();

	q = p + f * 10.0 + r + u;
	q.W = 1.0;
	x = 0.0;
	y = 0.0;
	if (cam.WorldVectorToViewRatio(q, x, y))
	{
		astraOut[25] = x;
		astraOut[26] = y;
		astraOut[27] = 1.0;
	}
	else
	{
		astraOut[27] = 0.0;
	}

	p = GetWorldPosition();
	f = GetWorldForward();
	astraOut[15] = p.X;
	astraOut[16] = p.Y;
	astraOut[17] = p.Z;
	astraOut[18] = f.X;
	astraOut[19] = f.Y;
	astraOut[20] = f.Z;
	mac = GetMovingAgentComponent();
	if (mac)
	{
		v = mac.GetVelocity();
		astraOut[21] = v.X;
		astraOut[22] = v.Y;
		astraOut[23] = v.Z;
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
	astraOut[24] = flags;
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
			astraOut[61] = 1.0;
		}
		else
		{
			astraOut[61] = 0.0;
		}
		// the drawn ground is the static world's collision (the navmesh floats over it): a ray down from 1 m over her
		q = Vector(astraOut[28], astraOut[29], astraOut[30] + 1.0, 1.0);
		v = Vector(astraOut[28], astraOut[29], astraOut[30] - 3.0, 1.0);
		if (theGame.GetWorld().StaticTrace(q, v, hit, nrm, astraGroundGroups))
		{
			astraOut[31] = hit.Z;
			astraOut[32] = 1.0;
		}
		else if (astraOut[61] > 0.5)
		{
			astraOut[31] = astraOut[60];
			astraOut[32] = 1.0;
		}
		else
		{
			astraOut[32] = 0.0;
		}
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
		her = Vector(astraOut[28], astraOut[29], astraOut[30] + 1.2, 1.0);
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
		status = AstraWay(her, goal, way);
		astraOut[47] = goal.X;
		astraOut[48] = goal.Y;
		astraOut[49] = (float)status;
		astraOut[50] = way.X;
		astraOut[51] = way.Y;
		if (status == 2)
		{
			AstraProbe(her, goal);
		}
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

// PROBE (not for the repo): why there is no way, as bits in [62]; [63], [91]: the water's level over the goal and over her
@addMethod(CR4Player) function AstraProbe(a : Vector, b : Vector)
{
	var w : CWorld;
	var m, z : float;
	var c, d : Vector;

	w = theGame.GetWorld();
	c = a;
	d = b;
	m = 0.0;
	if (w.NavigationLineTest(a, b, 0.3, false, true)) { m += 1.0; }
	if (w.NavigationLineTest(a, b, 0.15, false, true)) { m += 2.0; }
	if (w.NavigationLineTest(a, b, 0.05, false, true)) { m += 4.0; }
	if (w.NavigationCircleTest(a, 0.3)) { m += 8.0; }
	if (w.NavigationCircleTest(a, 0.05)) { m += 16.0; }
	if (w.NavigationCircleTest(b, 0.3)) { m += 32.0; }
	if (w.NavigationCircleTest(b, 0.05)) { m += 64.0; }
	if (w.NavigationComputeZ(a, a.Z - 3.0, a.Z + 3.0, z)) { m += 128.0; c.Z = z; }
	if (w.NavigationComputeZ(b, b.Z - 3.0, b.Z + 3.0, z)) { m += 256.0; d.Z = z; }
	if (w.NavigationLineTest(c, d, 0.3, false, true)) { m += 512.0; }
	if (w.NavigationLineTest(c, d, 0.05, false, true)) { m += 1024.0; }
	astraOut[62] = m;
	astraOut[63] = w.GetWaterLevel(b, true) - b.Z;
	astraOut[91] = w.GetWaterLevel(a, true) - a.Z;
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

// Out in the water (over 0.3 m of it) the navmesh has holes, while Geralt wades there and she after him: there the way
// from a to b is clear when nothing solid stands between them at her knees and her chest. One end at least is out in
// the water; the other may be its shore, up to 0.5 m over it (never a way down a bank), and neither is deeper than
// 1.1 m, where she would go under.
@addMethod(CR4Player) function AstraWade(a : Vector, b : Vector) : bool
{
	var w : CWorld;
	var level : float;
	var q, v, hit, nrm : Vector;

	w = theGame.GetWorld();
	level = w.GetWaterLevel(a, true);
	if (a.Z - level > 0.5 || level - a.Z > 1.1 || AbsF(w.GetWaterLevel(b, true) - level) > 0.3)
	{
		return false;
	}
	q = Vector(b.X, b.Y, level + 2.0, 1.0);
	v = Vector(b.X, b.Y, level - 1.1, 1.0);
	if (!w.StaticTrace(q, v, hit, nrm, astraGroundGroups) || hit.Z - level > 0.5
		|| (level - a.Z < 0.3 && level - hit.Z < 0.3))
	{
		return false;
	}
	q = Vector(a.X, a.Y, a.Z + 0.5, 1.0);
	v = Vector(b.X, b.Y, hit.Z + 0.5, 1.0);
	if (w.StaticTrace(q, v, hit, nrm))
	{
		return false;
	}
	q.Z += 0.6;
	v.Z += 0.6;
	return !w.StaticTrace(q, v, hit, nrm);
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

// The nearest free spot around Geralt: her offset from him nearer (0.7), then turned by +-30, +-60 ... 180 degrees at
// its own distance, then the same nearer (the provider's follow brain: free_spot_around)
@addMethod(CR4Player) function AstraSpotAround(p : Vector, spot : Vector, out safe : Vector) : bool
{
	var i, k : int;
	var ox, oy, a, sc : float;
	var cand : Vector;

	ox = spot.X - p.X;
	oy = spot.Y - p.Y;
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
