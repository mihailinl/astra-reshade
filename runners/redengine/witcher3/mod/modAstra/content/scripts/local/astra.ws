// Astra in The Witcher 3 (astra-reshade, runners/redengine/witcher3): every frame this hands the game's camera and the
// player to AstraW3.addon64, through an array of 64 floats the provider finds in the game's memory by its first four
// values (a marker no game value has). The provider writes back where she stands ([28..30]); the script answers with
// the navmesh height there ([31], [32]). A new file only, no vanilla script overridden: it needs no Script Merger.
//
//  [0..3]   the marker 1234.5, -8765.25, 31337, -2718.75     [4]  the frame's number (first)   [63] the same (last)
//  [5..7]   camera position (world: metres, Z up)           [8..10] its forward   [11..13] its up   [14] GetFov()
//  [15..17] the player's position   [18..20] his forward    [21..23] his velocity (m/s)
//  [24]     flags: 1 paused, 2 loading screen, 4 dialogue or cutscene, 8 free camera, 16 on a horse, 32 in a boat,
//           64 swimming or diving, 128 indoors
//  [25..27] the camera's own projection of (camera + 10 forward + right + up): x, y in -1..1 (y down), 1 if it worked
//  [28..30] where she stands (written by the provider)      [31] the navmesh height there   [32] 1 if found
//  [33]     the game camera's CCameraComponent.nearPlane (the engine's enum, as a number; -1: no component)
//  [34]     its customClippingPlanes.nearPlaneDistance   [35] its fov
//  [36..37] her nominal spot beside Geralt (written by the provider)   the answer: [38..39] the spot it is about,
//  [40]     1 if that spot is free (no fence, wall, tree within 0.35 m), [41..42] the nearest free spot, [43] 1 if found

@addField(CR4Player)
var astraOut : array<float>;

@wrapMethod(CR4Player) function InitTargeting()
{
	wrappedMethod();
	AstraStart();
}

@addMethod(CR4Player) function AstraStart()
{
	var i : int;

	if (astraOut.Size() != 64)
	{
		astraOut.Clear();
		for (i = 0; i < 64; i += 1)
		{
			astraOut.PushBack(0.0);
		}
	}
	astraOut[0] = 1234.5;
	astraOut[1] = -8765.25;
	astraOut[2] = 31337.0;
	astraOut[3] = -2718.75;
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
	var spot, safe : Vector;

	if (astraOut.Size() != 64)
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
			astraOut[31] = z;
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
		if (theGame.GetWorld().NavigationCircleTest(spot, 0.35))
		{
			astraOut[40] = 1.0;
		}
		else
		{
			astraOut[40] = 0.0;
			if (theGame.GetWorld().NavigationFindSafeSpot(spot, 0.35, 3.0, safe))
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
	astraOut[63] = seq;
}
