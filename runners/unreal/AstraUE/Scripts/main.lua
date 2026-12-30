-- AstraUE: Astra (the Astra companion's avatar) in any Unreal Engine game - the game's half.
--
-- Every frame, on the game thread (UE4SS's engine-tick loop), this reads what EVERY UE game has:
--   * the local PlayerController's PlayerCameraManager - its final view (GetCameraLocation/Rotation, GetFOVAngle:
--     the camera cache the game renders with, whatever camera logic the game's subclass runs);
--   * the possessed Pawn - where it stands, its velocity, whether it is falling;
-- walks Astra with the player (Astra's companion brain, the same in every game: runners/redengine/common/follow.hpp,
-- the Unity foundation's Follower.cs - beside him when he walks, a stroll now and then while he stands, a puff of smoke
-- when she is put near him), and hands camera + her placement + her puff cues to the astra-reshade add-on (ReShade,
-- same process) over its named pipe, one text line each (include/astra_provider.h, PIPE PROTOCOL). The add-on does the
-- rest: her engine, her picture, compositing with the game's depth.
--
-- Coordinates sent: glTF (right-handed, +Y up, metres) = (x, z, y) * 0.01 of UE's (x forward, y right, z up) cm.
-- Her height is the ground under HER: a line trace straight down where she stands (KismetSystemLibrary's
-- LineTraceSingle, the Visibility channel), a few times a second and whenever she moved - so she stands on slopes and
-- stairs. A trace that misses (or a game where tracing fails) leaves her on the player's ground.
-- The game's sun: its main DirectionalLightComponent (found again every few seconds: the brightest one that lights
-- the world, the atmosphere's sun first), its direction, colour and temperature, and whether it reaches her (a trace
-- from her chest toward it) - sent as the provider API's light, so her engine lights her with it and casts her shadow.

local M = {}

M.PIPE = [[\\.\pipe\astra-provider]]
M.RESTS_PIPE = M.PIPE .. "-rests"
M.WAVES_PIPE = M.PIPE .. "-player-back"
M.SIZE_RECORD = 32              -- bytes: the one record of the file the add-on writes the player's size of her into (the Z line)
M.GATHER_RECORD = 96            -- bytes: the one record of the file the add-on writes her star's place into (the S line)
M.INTEGRATION = "astra.unreal"

-- the follow brain (UE centimetres, seconds): Astra's companion brain, the same in every game - the Unity foundation's
-- FollowBrain (astra-bepinex Follower.cs) as runners/redengine/common/follow.hpp
-- has it, its metres times 100:
--   - while he stands, she stays where she is however he looks round, and every few seconds strolls to a spot near
--     him (more often one he looks at), looks around, and turns back to him;
--   - when he walks off, she comes along BESIDE him on the side she is on, sometimes a little ahead, sometimes a little
--     behind - never in his back, where a first-person player cannot see her; she paces him, not a point;
--   - she never comes closer than KEEP on her own (round him, not through him);
--   - far, a floor apart or stuck, she is put near him IN A PUFF OF SMOKE;
--   - he flies (a landing pod, a rocket, a long fall): she flies beside him, and is put near him once he has landed.
-- Why: her following in every game is this brain, not AstraUE's old one - a spot 1.4 m behind
-- and 0.9 m right of him that turned with his body, where she ran whenever he moved, always pressed close to him
-- (REDengine had ported it). The distances are tuned for M.REF_HALF_HEIGHT's capsule;
-- M.follow scales them by the real pawn's own half_height (Poppy Playtime's ~138 cm eye height vs a standard
-- ~160-165 cm Mannequin keeps her proportionally nearer). Speeds are not scaled: his pace sets hers.
-- Her size as the player set it in Astra changes the numbers below too: "her size as the player set it", M.fit_size.
M.REF_HALF_HEIGHT = 88.0        -- a standard UE ThirdPersonCharacter capsule half-height (cm): the distances are for this
M.KEEP = 160.0                  -- her personal space: she never comes closer to him on her own
M.FOLLOW_START = 350.0          -- how far he may walk off before she comes along
M.ROAM_RADIUS = 500.0           -- how far from him she strolls on her own while he stands (0: she stays put)
M.JOG = 400.0                    -- cm/s times her size: beside him, he going at no more than JOG_TO, she goes no faster
                                 -- (GaitLaw.RunTop of astra-bepinex)...
M.JOG_TO, M.JOG_NEAR = 350.0, 1000.0 -- ...since that is still a little over his pace; past it, or this far from him, she runs
M.RUN_TOP = 520.0                -- cm/s times her size: the pace her run is made for. Past it her stride is stretched, her feet
                                 -- dragged behind her: she never goes faster, falls behind a faster run and is put near him
                                 -- once she is far (FAR_WALKING; Astroneer, 2.26: 11.8 m/s behind his 13.3). At 400 behind
                                 -- a 6 m/s run, the common one in these games, that was 4 times a minute
M.STROLL_SLOWEST, M.STROLL_FASTEST = 90.0, 110.0 -- cm/s, times her size: a slow walk about a person who stands, of her own
                                 -- metres the same in every game, drawn anew for each stroll (StandLaw of astra-bepinex)
M.STROLL_CLEAR = 20.0            -- a stroll's way keeps this far outside his personal space: through it, what her steps
                                 -- took toward him was taken off each frame, and she slid round him sideways
M.STAND_MIN, M.STAND_MAX = 10.0, 20.0 -- s: she stands this long between two strolls (one a wall ended too), and once she has
                                 -- come to stand beside him: at 3 to 8 she walked about half of the time
M.LOOK_BEFORE_STROLL = 1.2       -- s: just turned to him, she looks at him this long before she strolls off (a stroll due
                                 -- the moment after went on round the same way: one turn of 200-310 degrees)
M.TELEPORT = 3000.0             -- further than this from him: she is put near him, in a puff (times his size, never
                                 -- less: beside a big player 30 m was 13 m of a person's - Astroneer, 2.26 - and the
                                 -- Unity games' own 20-60 m are a person's metres)
M.FAR_SECONDS, M.FAR_CLOSING = 5.0, 30.0 -- ...so too while he walks, once she has been FAR_WALKING of the teleport's
M.FAR_WALKING = 0.75             -- distance (M.TELEPORT times his size) from her place for 5 s and is all but not closing
                                 -- in (30 cm/s, eased over a second: her own speeding up at the start does not count).
                                 -- Only a pace she cannot match, or something in her way: at 6 m and 100 cm/s she was
                                 -- put near him while she visibly ran after him, and a put is her engine's flight as a
                                 -- streak of light; at 27 m beside a 2.26 player she was put near him
                                 -- 35 m behind his run, too near for a player who let her fall behind (Astroneer)
M.FLOOR_APART = 300.0           -- ...or a floor apart: the ground under her this far off her own feet (not how high he is).
                                 -- She goes to her ground smoothly, whatever is between: farther, she would be seen going
                                 -- through a floor
M.APPEAR_AHEAD, M.APPEAR_SIDE = 290.0, 164.0 -- where she is put: in front of him at a side (the side she was on),
                                 -- 29.5 degrees off where he looks, 3.3 m (put behind him, a first-person player never
                                 -- saw her arrive - PEAK; at Unity's 40 degrees she and her puff appeared
                                 -- half off a first-person view - Cyberpunk); her side no nearer his line
                                 -- than KEEP: walking on, he passes her outside his personal space
M.NEAR_PLAYER = 90.0            -- a placement nearer him than this is no good one (sweep_place's ok); her slides
                                 -- keep out of KEEP instead (M.walk_collide's veto, see try_move)
M.WALKING = 80.0                -- he counts as going somewhere above this pace (cm/s)...
M.WALKING_FOR = 0.35            -- ...held this long (a step aside or a turn on the spot is not a walk)
M.CAMERA_WALKING = 120.0        -- the same edge for a pace read off the CAMERA's motion (p.from_camera, no actor): a
                                 -- 300 cm boom turning 20 deg/s moves the camera 105 cm/s with him standing still
M.SAMPLE_EVERY = 0.15           -- his pace from where he was at least this long ago, never frame to frame
M.PACE_TAU = 0.35               -- s: his pace as she paces him - the SAMPLE_EVERY steps eased in (a step every 0.15 s
                                 -- made her speed and heading twitch as she ran beside him)
M.SEE_TAU = 0.2                 -- s: his position as she walks with him - led by his eased pace, a game's centimetre
                                 -- jitter of his body eased out
M.RUN_OFF = 250.0               -- cm/s: he runs off - she comes along at once, not only once he is FOLLOW_START away
-- Her GAIT: how a person speeds up, slows down and turns - the same in every game. Left behind, she
-- gathers speed smoothly: no dash to catch him up as soon as she can. AstraUE's old ramp (700 cm/s^2 up to a 950 cm/s catch-up)
-- and Unity's old law (his velocity + 1.2 x the gap at 10 m/s^2) both sprinted her off from a stand.
M.ACCEL, M.ACCEL_PER, M.ACCEL_TOP = 150.0, 0.22, 300.0 -- cm/s^2: her speeding up at most - 150 + 0.22 per cm/s of the
                                 -- speed she is after, 300 at most: a walk picks up gently, a sprint after a runner
                                 -- harder (at 200 a sprinting V was 17 m off before she matched him)...
M.BRAKE = 450.0                 -- cm/s^2: ...and slowing down (a person stops quicker than she sets off: a jog to a
                                 -- stand in about a second - at 300 she ran 2.4 m on past him when he stopped)
M.HARD_BRAKE = 900.0            -- cm/s^2: ...at most, and only to stand short of him (M.halt_short)
M.SPACE_GIVE = 40.0             -- cm: a halt may carry her this far into his personal space; a step nearer than that is
                                 -- taken off her
M.JERK_UP, M.JERK_DOWN = 800.0, 1500.0 -- cm/s^3: how fast that change comes in - gently as she sets off (no jolt),
                                 -- quicker into a stop
M.SPEED_TAU = 0.6               -- s: the speed she wants is closed over about this long
M.SET_OFF = 5.0                 -- cm/s: wanting to go this fast she means to go - standing, she turns the way she will
                                 -- go first (her heading was taken from her facing again every frame she meant to go,
                                 -- and a stroll behind her never started: 7 of 60)
M.STOP_SNAP = 2.0               -- cm/s: wanting to stand and slower than this, she stands - the ramp's tail toward 0 is
                                 -- exponential and never lands (0.65 cm/s 4 s after a stop from 400: a creep of mm for
                                 -- seconds, her walk never ending; AstraUE's own addition to follow.hpp's gait)
M.LATERAL = 400.0               -- cm/s^2: a turn at speed is an arc - her heading turns at most LATERAL / speed...
M.TURN_MAX = 4.0                -- rad/s: ...and at most this (from a stand, she turns on the spot)
M.CATCH_UP = 0.5                -- 1/s: behind her place beside him she goes this much faster per cm...
M.CATCH_UP_BASE, M.CATCH_UP_PER_PACE, M.CATCH_UP_PER_M, M.CATCH_UP_TOP = 60.0, 0.25, 0.06, 200.0
                                 -- ...by at most 60 cm/s + 25 % of his pace + 0.06 per cm past 3 m (200 at most): a
                                 -- brisk walk after a walker, a jog after a runner - never a sprint to his heels
M.WALK_UP, M.WALK_UP_PER_M, M.WALK_UP_FROM, M.WALK_UP_TOP = 55.0, 0.35, 45.0, 170.0 -- he stopped: she walks up at 55 cm/s,
                                 -- a little faster the further she is (0.35 per cm past 45 cm), 170 at most; all but the
                                 -- 0.35 times her size (StandLaw.WalkUp)
M.WALK_UP_FAR, M.WALK_UP_FAR_TOP = 600.0, 380.0 -- further than this to go she comes faster again, 0.35 per cm past it, a
                                 -- jog at most: at a walk the whole way 15 m were 9 s of waiting. Times her size too
M.ARRIVE = 150.0                -- cm/s^2: she slows into where she stops, gently, from this far ahead
M.VANISH = 0.12                 -- s: a teleport's first puff covers her this long before she is put (the dress smoke's
                                 -- own swap lead, astra-companion app/dress.rs): a burst of smoke where she
                                 -- vanishes and another where she appears
M.FLY_SPEED = 2500.0            -- cm/s: he goes up or down faster than this, for FLY_FOR seconds, with no ground under her:
M.FLY_FOR = 0.5                 -- he flies (a landing pod, a rocket, a long fall), and she flies beside him - her engine
                                 -- makes her a star. No jump or short fall gets there: a free fall takes 2.5 s to. A pod has
                                 -- no CharacterMovement, so it never counts as falling: she was put near it for every 3 m
                                 -- of its way down, 66 puffs in one landing (Astroneer, up to 580 m/s)
M.FLY_SAMPLE = 0.1              -- s: his speed as he flies, from where he was at least this long ago
M.FLY_TAU = 0.4                 -- s: she comes in to her place beside him from where the flight found her
M.FLY_LANDED, M.FLY_LANDED_FOR = 500.0, 0.25 -- he landed: ground under her and he goes up or down slower than this...
M.FLY_STILL = 100.0             -- ...or no ground found, and he is slower than this altogether (cm/s)
M.PUFF_DONE = 1.0               -- s: after her second puff, its effect is let go (teleport_done)
M.GATHER_SIDES = { 0, 20, -20, 40, -40, 60, -60 } -- where her star comes back to a body she stands on its side of him, or this
                                 -- many degrees round from it, the nearest first
M.GATHER_ROUND = { 90, -90, 120, -120, 150, -150, 180 } -- ...and with no room on that side, all the way round him
M.GATHER_LEVEL = 30.0           -- cm (these five times his size): a floor within this of his feet is level with him...
M.GATHER_OFF = 100.0            -- ...and one this far off them is none for her
M.EDGE_ROOM, M.EDGE_STEP = 50.0, 60.0 -- the edge of a drop: no ground this far from the spot on one of its four sides, or this much
                                 -- lower or higher there (a slope of 50 degrees)
M.GATHER_HOLD = 3.0             -- s: she stays where she was put this long at most, should her engine never say she is whole
-- his velocity as M.real_velocity measures it for the glue (the brain samples his position itself, as follow.hpp does)
M.GO_START = 15.0               -- a displacement this much (cm/s) past 1.5x the game's report: the report is wrong (a
                                 -- pawn moved without a movement component reports ~0 while it walks)
M.GO_STOP = 8.0                 -- below this (cm/s) his measured speed is a body's millimetre jitter: he stands

-- the ground under her (UE centimetres, seconds)
M.TRACE_MIN, M.TRACE_MAX = 0.05, 0.25 -- never more often than this; at least this often
M.TRACE_MOVE = 15.0             -- sooner than TRACE_MAX once she moved this far
M.TRACE_UP, M.TRACE_DOWN = 100.0, 300.0 -- from this far above the higher of her and the player's feet, to this far below the lower
                                 -- (both times his size, when he is bigger than a standard character)
M.LOOK_UP = 300.0               -- cm (times his size): nothing in that window, she looks from this much higher - on a
                                 -- hillside her spot can be above it all (put at his height ahead of him on a slope she
                                 -- stood inside the hill and sank to her neck as she strolled up it, Astroneer)...
M.SAME_SURFACE = 5.0            -- cm: ...and takes what it finds only if a ray up from her feet meets nothing below it,
                                 -- or that same surface from inside: an upper floor over her is a ceiling to her...
M.RISE_SHARE = 0.25             -- ...and only if the ground between them rises toward it - halfway it reads at least
                                 -- this share of the rise below it (a hillside reads about half; an upper floor seen
                                 -- from above alone, over a pit beside him, reads flat)
M.STEP_UP = 50.0                -- ground higher than this above her feet is hers only with no ceiling between (a ledge,
                                 -- not a balcony) - and (fix #2, M.SWEEP_RADIUS below) the swept capsule's own step
                                 -- allowance: a stair/kerb no taller than this never blocks her sweep either, the
                                 -- same number Unreal's own CharacterMovement sweeps a MaxStepHeight allowance with
M.OBJECT_BAND = M.STEP_UP       -- ...and even then, only if the PLAYER's own feet are within this of it too - the
                                 -- discriminator between a ledge/balcony he actually climbed (his feet are up
                                 -- there) and an isolated prop near him he is not standing on or near the height
                                 -- of (a crate, a table, a railing): she must not end up standing ON the latter
                                 -- (she sometimes stayed on them). Checked on BOTH the
                                 -- walking path and a forced teleport - a teleport landing over furniture was
                                 -- accepted completely unconditionally before this (UNVERIFIED tuning: reusing
                                 -- STEP_UP's number for symmetry, not measured against real game furniture).
M.OBJECT_CONTINUITY = 25.0      -- a ray alone cannot tell a continuous slope/balcony (keep the surface it
                                 -- found) from an isolated object over a void (a crate at a pit's edge, him
                                 -- down in the pit - the SAME "nothing lower" reading, for the opposite
                                 -- reason - review finding): CONSERVATIVE (round 3) - discard z only when the
                                 -- player is not falling AND the ground at the MIDPOINT between her and him
                                 -- actually finds a surface AND that surface reads within this of HIS OWN
                                 -- height (p.z, not the average of theirs) - clear evidence of a floor at his
                                 -- level right beside her raised one. Every other case (the midpoint finds
                                 -- nothing - a balcony off the straight-line stairs; him airborne/on a ladder;
                                 -- anything else) keeps z (M.update_ground's own continuity check)
M.GROUND_KEEP = 1.0             -- a trace that misses keeps the last ground this long, then the player's
M.TRACE_CHANNEL = 0             -- ETraceTypeQuery: 0 = TraceTypeQuery1, the Visibility channel in every UE game

-- her body against the world (UE centimetres, seconds, degrees) - collision-aware walking. ALL of this is
-- reached only through the optional `sweep` function M.follow's 6th argument: nil (a game where the capsule
-- sweep call threw once and it was withdrawn for the session - see the glue's `sweep_broken` latch) takes the
-- plain straight step her gait gives, byte for byte the same as with no sweep argument at all. Ported in spirit
-- from the Death Stranding follower's try_step/slide/stuck (astra-in-death-stranding/src/astra.cpp:111-149,
-- 580-607, 494-516),
-- adapted to AstraUE's one-call-per-engine-frame model (no DS-style fixed substep loop is needed for tunnelling
-- - a SWEEP, not a point sample, cannot miss a thin wall at any speed - COLLIDE_SUBSTEP exists only to bound
-- how far she commits before re-aiming near a corner, i.e. cost, not correctness).
M.SWEEP_RADIUS = 34.0           -- her capsule radius (cm): close to UE's default ThirdPersonCharacter (34) so a
                                 -- sweep against the SAME collision the player's own capsule would hit reads as
                                 -- "her body", not a point
M.SWEEP_BODY_HEIGHT = 150.0     -- her body height (cm) for the sweep's own half-height (fix #2, below), scaled by
                                 -- dscale like every other distance in M.follow - NOT the fixed ThirdPersonCharacter
                                 -- half-height (her VRM body isn't that pawn's capsule): max(M.SWEEP_RADIUS,
                                 -- (M.SWEEP_BODY_HEIGHT * dscale - M.STEP_UP) / 2), so the capsule's bottom can sit
                                 -- M.STEP_UP above her feet without shrinking to nothing on a short/tall pawn
-- Her sweep reads the SAME trace channel as the ground ray (M.TRACE_CHANNEL, Visibility) - never an
-- object-type query (EObjectTypeQuery, a TArray<TEnumAsByte<EObjectTypeQuery>> UE4SS marshals as a Lua table):
-- that TArray can arrive silently empty under some UE4SS versions (RE-UE4SS#378, a dropped sweep that never
-- blocks), and an object-type query hits Trigger volumes - their object type is WorldDynamic, same as a solid
-- prop's, so she would bump into something invisible. A channel trace instead asks each primitive's own
-- per-channel response, and a Trigger's default response block list ignores Visibility the same way it
-- ignores the ground ray already - no extra filter code needed, and never hers to push through either.
M.COLLIDE_SUBSTEP = 120.0       -- longest move committed before re-checking (cm); not a tunnelling guard (see
                                 -- above) - only how often a blocked frame re-aims
M.COLLIDE_MAX_SUBSTEPS = 6      -- a hard cap on sweeps/frame: bounds worst-case cost (see notes/engine-rules
                                 -- budget note at the call site)
M.SLIDE_ANGLES = { 0.6, -0.6, 1.2, -1.2, 1.6, -1.6 } -- radians, ported verbatim from astra.cpp:590 (the 1.6 rad
                                 -- member is just past perpendicular on purpose: pressed flush against a wall,
                                 -- every angle under 90 degrees still drifts INTO it over any nonzero slide
                                 -- length - astra-in-death-stranding's own report on this port)
M.SLIDE_FACTOR = 0.7            -- ported from astra.cpp:594
-- (her walk direction is her gait's heading - turned at most LATERAL / speed, never the raw bearing to her goal
-- recomputed fresh every frame, which oscillates against a wall: the stable heading M.walk_collide's doc asks for)
M.STUCK_SECONDS, M.STUCK_DISTANCE = 2.0, 300.0 -- (2 s as in every game) ported (m -> cm) from astra.cpp kStuckSeconds/
                                 -- kStuckDistance (astra.cpp:32), the CONSERVATIVE DS rule (round-2 review
                                 -- finding: a sole "any block this frame" gate fired on a slow creep sliding
                                 -- cleanly around a small obstacle): while she comes along with him, no progress
                                 -- toward her goal for this long, while still this far from it (within
                                 -- STUCK_DISTANCE she is never put anywhere for being stuck), AND a sweep actually
                                 -- reported a block at some point during the SAME no-progress stretch
                                 -- (s.stuck_blocked_seen - never raw distance alone: an open-field sprint at her top
                                 -- speed plateaus the gap the SAME WAY a genuine wedge does, and sweep == nil never
                                 -- reads as stuck at all): she is put near him in her puff (follow.hpp's way_stuck)
M.HEADWAY_SHARE = 0.25          -- ...unless her steps get her at least this share of the way she means them to
M.STUCK_IMPROVE = 30.0          -- "progress" (astra.cpp:495): the distance to her goal must shrink by more than
                                 -- this to count - a noise floor, not a literal zero
M.STUCK_GIVEUP = 1.5            -- a stroll, or a walk up to where he stands that a wall keeps her from, just ENDS
                                 -- after this long stuck - she stands where she is, not put anywhere for it
                                 -- (follow.hpp: "a stroll just ends"; astra.cpp's own aim/stay distinction)
M.NAV_EVERY = 0.5               -- seconds between navmesh path queries (optional, best-effort - never per frame;
                                 -- a synchronous query is comparatively expensive and only needs to be roughly
                                 -- right). A level with no baked NavMesh (plausible for a scripted first-person
                                 -- game with no AI) answers invalid/empty every time - unchanged, see M.nav_goal
M.NAV_LOOKAHEAD = 150.0         -- cm: a path point this near her is skipped for the next one - she steers at the
                                 -- next useful bend, not every polyline vertex
M.NAV_QUERY = false             -- ask the game's navmesh for a path at all. Off: the query is synchronous on the game
                                 -- thread, and in Satisfactory it never came back even with her 3 m from him (the game
                                 -- stopped answering, its memory grew ~130 MB/s); no game has shown the hint helping.
                                 -- Off, she walks the straight line to her spot, round what blocks it (M.follow's sweep)
M.NAV_MAX = 3000.0              -- cm: no path is asked for while she is further than this from him (M.TELEPORT: she is
                                 -- put near him then anyway). The query is synchronous on the game thread, and one
                                 -- across a big world never came back: Satisfactory, on its world's first frame, from
                                 -- her spot in the menu scene to him 4 km away - the game stopped answering, its memory
                                 -- grew ~130 MB/s, with UE4SS alone it loaded fine

-- his trail (UE centimetres, seconds): where a wall stands between them, she goes the way HE went. No map of the
-- game's is needed for it - where he walked there is a way - so it works in every game her sweep works in.
M.TRAIL = true
M.TRAIL_STEP = 60.0             -- a crumb every this far he walks (times his size)
M.TRAIL_MAX = 80                -- crumbs kept: about 48 m of his way
M.TRAIL_EVERY = 0.25            -- seconds between looks for the furthest crumb she can walk straight to
M.TRAIL_LOOKS = 9               -- sweeps a look at most (one a look while the straight way is clear)
M.TRAIL_BODY = 0.8              -- her body for those looks, as a share of SWEEP_RADIUS: he brushed the corners he
                                 -- went round, and a body as wide as his reads each of those crumbs as blocked
M.TRAIL_THERE = 40.0            -- a crumb is reached this near: she looks for the next one at once

-- while he is away from the keyboard (he stands and his view does not move): she sits down, by a wall when one is
-- near, or does something of her own: she comes up to his lens (rest_camera), or warms up where she stands (rest_play).
-- What a rest LOOKS like is her animation set's (the tokens rest_floor, rest_lie, rest_wall, rest_lean, rest_camera,
-- rest_play, rest_end). One that does not know them, or was told she may not, is not asked (M.engine_rests): she strolls
-- as ever. What she seldom does is what is worth seeing: more often it soon grates.
M.REST = true
M.AFK_AFTER = 45.0              -- seconds he stood without moving his view
M.AFK_TURN = 5.0                -- degrees: his view moved
M.AFK_STEP = 15.0               -- cm of a person's size: he moved from where he stood, too slowly for a walk by its pace
M.REST_CHANCE = 0.21            -- each time a stroll is due: she sits down instead...
M.OWN_CHANCE = 0.55             -- ...or does something of her own
                                -- (both go with STAND_MIN and STAND_MAX: a longer pause is fewer throws)
M.REST_EVERY = 240.0            -- seconds from one rest's beginning to the next at least
M.OWN_AFTER = 60.0              -- something of her own: not before he has been away this long (early: a game's own
                                -- character soon takes something out or turns the view)...
M.OWN_EVERY = 600.0             -- ...and this long from one to the next, whether he was back meanwhile or not
M.CAMERA_CHANCE = 0.6           -- it is a visit to his lens this often...
M.VISIT_WAITS = 120.0           -- ...no place before it, or no way there: she strolls on and tries again from elsewhere,
                                -- for this long, before she warms up instead
M.REST_MIN, M.REST_MAX = 45.0, 130.0 -- how long a rest lasts
M.PLAY_SECONDS = 20.5           -- how long she stands for the warm-up
M.VISIT_SECONDS = 12.0          -- how long she stands before his lens
M.WAVE_SECONDS = 4.8            -- he is back while she is there: she waves (an engine that knows player_back), and stands so long
M.LIE_CHANCE = 0.15             -- on open floor she lies down rather than sits, this often, where there is room...
M.LIE_ROOM = 75.0               -- ...so far to each side of her feet
M.LENS_OFF, M.LENS_STEP, M.LENS_FAR = 40.0, 5.0, 75.0 -- before his lens she stands this far from it, at the glass, her knuckles
                                -- on it; or, where she does not fit there, a step farther, up to so far; and so too where a lens
M.CROWN, M.LENS_SEES = 130.0, 27.0  -- over her would see nothing of her: her feet stay on the ground, so the top of her head,
                                -- so high, is no lower than so many degrees under the middle of its picture...
M.LENS_TILT = 35.0              -- ...one tilted more than this (degrees) has no place before it...
M.LENS_LOW = 110.0              -- ...nor one that looks lower than her chest
M.LENS_FACE, M.LENS_EYES, M.EYES_IN = 110.0, 120.0, 1.0 -- where his picture is known, her face is in it from so high over her ground up; or at
M.SHOULDER, M.KNOCKS = 107.0, 120.0 -- least her eyes, so many degrees inside its lower edge, where her face takes her farther
                                -- than she knocks: her engine lifts her hand to a lens this near her shoulder...
M.LENS_PART = 0.9               -- ...the part of the picture's half that counts: along its edge a game draws its bars
M.REST_STILL = 0.5              -- she has stood this long before she sits: told so while she still walks up to her spot,
                                -- her set would not take it (its rests begin from standing)
M.REST_UP = 2.2                 -- she gets up before she walks (he runs off: at once)...
M.REST_UP_FROM = { rest_lie = 3.7, rest_camera = 0.6 } -- ...from these in another time
M.WALL_LOOK = 900.0             -- a wall this near her is one to rest at
M.WALL_CHANCE = 0.65            -- by a wall rather than out on the floor, this often, when there is room for both
M.REST_FAR = 1000.0             -- the farthest from him she sits down
M.SEARCH_TRACES = 16            -- a place for it is looked for with so many traces a frame: in a cramped spot it takes hundreds
M.FLOOR_LOOKS = 16              -- so many spots near him are looked at for one with room to sit
M.WALL_BACK = 36.0              -- where she stands from it: her set's wall poses have her back this far behind her feet
M.SIT_FLOOR = { { 0, -30 }, { 0, 30 }, { 40, -30 }, { 40, 0 }, { 40, 30 }, { 75, 0 } } -- the floor under a seated body
                                -- is felt here (cm ahead of her feet, to her side)
M.WALL_BALL = 5.0               -- the ball the wall is felt with
M.WALL_FLAT = 6.0               -- cm: a wall no flatter than this over her back is none (a shelf, a railing, a trunk)

-- the game's sun
M.SUN_FIND_EVERY = 5.0          -- seconds before searching again when no sun was found, doubling while none is (a level
M.SUN_FIND_MAX = 60.0           -- with no directional light), up to this; a new level starts over. A sun found is kept
M.SUN_EVERY = 0.2               -- seconds between light lines (the add-on sends ~10 a second to her engine)
M.SUN_LUX = nil                 -- a game's daylight in lux, if its lights use physical units: intensity = lux / SUN_LUX
                                -- (nil: every sun is a daylight sun, 1 - her engine bounds her level, the game's exposure ours)
M.SUN_RAYS = 8                  -- how much of her the sun reaches: rays toward it from this many points up her body on
                                -- both her sides (as the REDengine runner's sun::Reach: one ray from her chest said all
                                -- or nothing, and at a shade's edge her light and her shadow came and went)
M.SUN_RAYS_AT_ONCE = 2          -- so many of them with each light line: the answer takes SUN_RAYS / this lines to change
M.SUN_JUMP = 200.0              -- put this far (cm) from where the last ones were traced: what they said is of another place
M.SUN_REACH = 20000.0           -- how far toward the sun a blocker counts (cm)

---------------------------------------------------------------------------------------------------- maths

function M.to_gl(x, y, z)
    return x * 0.01, z * 0.01, y * 0.01
end

function M.dir_to_gl(x, y, z)
    return x, z, y
end

--- An FRotator's forward and up (UE axes), as FRotationMatrix's X and Z axes.
function M.rotator_axes(pitch, yaw, roll)
    local p, y, r = math.rad(pitch), math.rad(yaw), math.rad(roll)
    local SP, CP, SY, CY, SR, CR = math.sin(p), math.cos(p), math.sin(y), math.cos(y), math.sin(r), math.cos(r)
    return CP * CY, CP * SY, SP, -(CR * SP * CY + SR * SY), CY * SR - CR * SP * SY, CR * CP
end

local function fmt(v)
    return string.format("%.5f", v)
end

--- The projection the game really draws with, measured instead of read from its settings: GetFOVAngle's number is
--- vertical or horizontal depending on an aspect-axis setting that Unreal versions keep moving (the local player's,
--- a camera's own override, a project default), and a misread draws her ~0.56x too small or 1.8x too big at 16:9
--- (Mecha Chameleon drew her far too small: UE 5.6, logged "fov 90.0v"). So: where does the
--- game put a point PROBE_D ahead on the view axis, and one PROBE_H above it? The first lands on the view's centre
--- (cx, cy: half its size in pixels), the second dy pixels higher, and tan(half the vertical fov) = (H/D) * cy / dy -
--- exact for a pinhole, whatever the pixel scale, roll or aspect; and the same across. project(x, y, z) -> screen x, y (pixels, the
--- player's own view) or nil. Returns tan(half vfov), or nil when the answer is no use (an off-screen or degenerate
--- projection, a fov outside 1..170 degrees).
M.PROBE_D, M.PROBE_H = 1000.0, 100.0 -- UE cm: 10 m ahead, 1 m above the axis (about 6 degrees: on screen in any game)
function M.projected_tan_v(project, x, y, z, fx, fy, fz, ux, uy, uz)
    local ax, ay, az = x + fx * M.PROBE_D, y + fy * M.PROBE_D, z + fz * M.PROBE_D
    local cx, cy = project(ax, ay, az)
    if cx == nil or cy == nil then return nil end
    local _, ty = project(ax + ux * M.PROBE_H, ay + uy * M.PROBE_H, az + uz * M.PROBE_H)
    if ty == nil then return nil end
    local dy = cy - ty -- screen y grows downward: the point above the axis is drawn higher
    -- `not (a >= b)` rather than `a < b`: a NaN answer (a degenerate view, review r2) fails every comparison
    if not (cy >= 2 and dy >= 0.25) then return nil end
    local t = (M.PROBE_H / M.PROBE_D) * cy / dy
    if not (t >= 0.0087 and t <= 11.43) then return nil end -- 1..170 degrees
    return t, cx > 0 and t * cx / cy or nil -- (its middle is where the axis meets it: half as wide as cx, as high as cy)
end

--- The camera line: C <frame> <pos gl m> <fwd gl> <up gl> <fov> <h|v> <aspect> <near m>; F: her frame (nil, the
--- world's axes), the camera given in it as she is; clock: the game's own at this camera, real seconds (nil: not known)
function M.camera_line(frame, loc, rot, fov, horizontal, aspect, near_cm, F, clock)
    local px, py, pz = M.to_gl(M.to_local(F, loc.X, loc.Y, loc.Z))
    local fx, fy, fz, ux, uy, uz = M.rotator_axes(rot.Pitch, rot.Yaw, rot.Roll)
    fx, fy, fz = M.dir_to_local(F, fx, fy, fz)
    ux, uy, uz = M.dir_to_local(F, ux, uy, uz)
    fx, fy, fz = M.dir_to_gl(fx, fy, fz)
    ux, uy, uz = M.dir_to_gl(ux, uy, uz)
    return string.format("C %d %.4f %.4f %.4f %s %s %s %s %s %s %.4f %s %.5f %.4f%s\n", frame, px, py, pz, fmt(fx), fmt(fy), fmt(fz), fmt(ux),
        fmt(uy), fmt(uz), fov, horizontal and "h" or "v", aspect or 0, (near_cm or 0) * 0.01, clock and string.format(" 0 %.5f", clock) or "")
end

--- Her size against the player's. A game whose person is far from a human's size (Astroneer's astronauts dwarf
--- her) gets her scaled by his height against a standard UE character's (2 * M.REF_HALF_HEIGHT), so she stands
--- beside him as she would beside a person; a capsule within SIZE_BAND of the reference (Poppy Playtime's smaller one
--- included) keeps her own size. His height is his capsule's, or his mesh's when that is taller (`tall`, his
--- skeletal mesh's local bounds): at x1.70 by Astroneer's 150 cm capsule she still stood well below the astronaut's
--- shoulder - his suit, helmet and pack stand far above his capsule. A mesh more than SIZE_MESH_MAX times his capsule
--- is not believed (a weapon, a cape in its bounds). No capsule read: her own size.
M.SIZE_BAND = { 0.7, 1.4 }
M.SIZE_LIMITS = { 0.3, 3.0 }
M.SIZE_MESH_MAX = 1.6
--- How tall he is in cm by that rule (a capsule within SIZE_BAND: the capsule's height), and whether it is a human's.
function M.player_tall(half_height, tall)
    if type(half_height) ~= "number" or not (half_height > 0) then return nil, true end
    local r, his = half_height / M.REF_HALF_HEIGHT, 2 * half_height
    if r >= M.SIZE_BAND[1] and r <= M.SIZE_BAND[2] then return his, true end
    if type(tall) == "number" and tall > his and tall <= his * M.SIZE_MESH_MAX then his = tall end
    return his, false
end
function M.size_for(half_height, tall)
    local his, human = M.player_tall(half_height, tall)
    if human then return 1 end
    return math.max(M.SIZE_LIMITS[1], math.min(M.SIZE_LIMITS[2], his / (2 * M.REF_HALF_HEIGHT)))
end

--- His capsule's half height as he STANDS: what her size and her distances go by. A Character's crouch, slide or crawl
--- shrinks the capsule itself (88 cm to 40 by default), and by that reading she halved beside every player who crouched.
--- So: the tallest the capsule of this pawn has been, times the scale it has now - a pawn scaled down does shrink, another
--- pawn starts over. One first seen crouched is taken for the last one's height, else a standard character's, until he
--- stands; no capsule (a vehicle): the last one's still. w: the memory (any table); half: the capsule's now, scaled;
--- scale: its component's; crouched: ACharacter's bIsCrouched. nil: no capsule was ever read.
function M.standing(w, pawn, half, scale, crouched)
    if type(half) ~= "number" or not (half > 0) then return w.half end
    if type(scale) ~= "number" or not (scale > 1e-3) then scale = 1 end
    if pawn ~= w.pawn then w.pawn, w.tallest = pawn, nil end
    if crouched and w.tallest == nil then
        w.half = w.half or M.REF_HALF_HEIGHT * scale
        return w.half
    end
    local own = half / scale
    if w.tallest == nil or own > w.tallest + 0.5 then w.tallest = own end
    w.half = w.tallest * scale
    return w.half
end

--- Her size, a frame on: the first known one at once; a new one only once it has held for SIZE_HOLD, then smoothly
--- (as the Unity runner sizes her), or at once while she is out of sight in her puff. wanted nil: not known, she keeps hers.
M.SIZE_HOLD = 1.0 -- s
M.SIZE_TAU = 0.35 -- s
function M.size_step(s, wanted, dt, hidden)
    if wanted == nil then
        s.scale = s.scale or 1
        return
    end
    if s.size_to == nil or hidden then
        s.scale, s.size_to, s.size_next, s.size_held = wanted, wanted, wanted, 0
        return
    end
    if math.abs(wanted - s.size_next) > 0.03 * s.size_next then
        s.size_next, s.size_held = wanted, 0
    elseif s.size_next ~= s.size_to then
        s.size_held = s.size_held + dt
        if s.size_held >= M.SIZE_HOLD then s.size_to = s.size_next end
    end
    if s.scale ~= s.size_to then
        s.scale = s.size_to + (s.scale - s.size_to) * math.exp(-dt / M.SIZE_TAU)
        if math.abs(s.scale - s.size_to) < 0.002 then s.scale = s.size_to end
    end
end

--- His head, for her to look at and for her engine to know where he is (the add-on's astra_provider_look): EYES of his
--- height over his feet, in her frame - or nil, the camera: no actor or no capsule to read it from, or the camera is
--- his own eyes (first person: within EYES_NEAR of his head; once it counts as his eyes, until past EYES_FAR, so a camera
--- resting at the edge does not flick her gaze). Without it her engine guesses his place along the camera's view at a
--- distance learnt from the camera's turns, wrong whenever a third-person camera zooms (Astroneer: 20 m off, taken as 12).
--- (cx, cy, cz): the camera in her frame; was: whether she looked at his head a frame ago.
M.EYES = 0.93
M.EYES_NEAR = 60 -- cm, times his height against a standard character's
M.EYES_FAR = 90
function M.head_of(p, cx, cy, cz, was)
    if p.from_camera then return nil end
    local his = M.player_tall(p.half_height, p.tall)
    if his == nil then return nil end
    -- along his own up (p.up, in her frame), not along her frame's: that one is set again only every UP_REANCHOR
    -- degrees, and a head 4 m over his feet jumped 20 cm sideways at each (Astroneer's landing, four times a second:
    -- her star beside him twitched with it)
    local ux, uy, uz = 0, 0, 1
    if p.up then ux, uy, uz = p.up[1], p.up[2], p.up[3] end
    local over = his * M.EYES
    local x, y, z = p.x + ux * over, p.y + uy * over, p.z + uz * over
    local dx, dy, dz = cx - x, cy - y, cz - z
    local near = (was and M.EYES_NEAR or M.EYES_FAR) * his / (2 * M.REF_HALF_HEIGHT)
    if dx * dx + dy * dy + dz * dz < near * near then return nil end
    return x, y, z
end

--- Its line: G <head gl m>, or G alone (none).
function M.look_line(x, y, z)
    if x == nil then return "G\n" end
    return string.format("G %.4f %.4f %.4f\n", M.to_gl(x, y, z))
end

--- His mesh's height in cm (unscaled; the caller multiplies by its component scale) and where it was read, else nil
--- and why: a static mesh's local bounds (GetLocalBounds is a UStaticMeshComponent function only), else his skeletal
--- mesh asset's imported bounds (Astroneer's astronaut is a skeletal mesh: GetLocalBounds failed on it and her size
--- stayed the capsule's) - the function, else the extended bounds, else the property itself - the asset named
--- SkeletalMesh (UE4), SkeletalMeshAsset or SkinnedAsset (UE5). Every step guarded: a missing one is only skipped.
local function box_height(b)
    if b == nil then return nil end
    local ok, z = pcall(function() return b.BoxExtent.Z end)
    if ok and type(z) == "number" and z > 0 then return 2 * z end
    return nil
end
function M.mesh_tall(mesh)
    if mesh == nil then return nil, "no mesh" end
    local lo, hi = {}, {} -- out parameters: UE4SS fills the tables passed for them
    local ok = pcall(function() mesh:GetLocalBounds(lo, hi) end)
    if ok and type(lo.Z) == "number" and type(hi.Z) == "number" and hi.Z > lo.Z then return hi.Z - lo.Z, "its static mesh's bounds" end
    for _, name in ipairs({ "SkeletalMesh", "SkeletalMeshAsset", "SkinnedAsset" }) do
        local okA, asset = pcall(function() return mesh[name] end)
        if okA and asset ~= nil then
            local valid = true
            pcall(function() if asset.IsValid ~= nil then valid = asset:IsValid() end end)
            if valid then
                for _, how in ipairs({ "GetImportedBounds", "GetBounds" }) do
                    local okF, bounds = pcall(function() return asset[how](asset) end)
                    local t = okF and box_height(bounds) or nil
                    if t then return t, "its skeletal mesh's " .. how end
                end
                local okP, bounds = pcall(function() return asset.ImportedBounds end)
                local t = okP and box_height(bounds) or nil
                if t then return t, "its skeletal mesh's ImportedBounds" end
            end
        end
    end
    return nil, "no bounds readable"
end

--- His mesh component's height scale in the world (its bounds are its asset's, unscaled) and what it was read by:
--- `K2_GetComponentScale` is the reflected one in UE4 and UE5 (`GetComponentScale` is C++ only, so calling it alone
--- read nothing and left Astroneer's astronaut at his asset's 460 cm), then `RelativeScale3D`. 1 when none reads.
function M.mesh_scale(comp)
    if comp == nil then return 1, "none" end
    for _, fn in ipairs({ "K2_GetComponentScale", "GetComponentScale" }) do
        local ok, z = pcall(function() return comp[fn](comp).Z end)
        if ok and type(z) == "number" and z ~= 0 then return math.abs(z), fn end
    end
    local ok, z = pcall(function() return comp.RelativeScale3D.Z end)
    if ok and type(z) == "number" and z ~= 0 then return math.abs(z), "RelativeScale3D" end
    return 1, "none"
end

--- His skeleton's height in its own (upright) space: the highest bone over the lowest, unscaled, and the highest's name.
--- An asset's bounds can hold far more than he shows (Astroneer's: 460 cm over a body about 340 cm tall); his bones
--- are where he is drawn. nil when he has no bones to read (a static mesh).
function M.skeleton_tall(mesh)
    if mesh == nil then return nil end
    local okN, n = pcall(function() return mesh:GetNumBones() end)
    if not okN or type(n) ~= "number" or n < 2 then return nil, "no bone count" end
    local function bone_z(name)
        local ok, z = pcall(function() return mesh:GetBoneLocation(name, 1).Z end) -- EBoneSpaces::ComponentSpace
        if ok and type(z) == "number" then return z end
        ok, z = pcall(function() return mesh:GetSocketTransform(name, 2).Translation.Z end) -- RTS_Component
        if ok and type(z) == "number" then return z end
        return nil
    end
    local lo, hi, top = nil, nil, nil
    for i = 0, math.min(n, 512) - 1 do
        pcall(function()
            local name = mesh:GetBoneName(i)
            local z = bone_z(name)
            if type(z) ~= "number" then return end
            if lo == nil or z < lo then lo = z end
            if hi == nil or z > hi then
                hi = z
                local okS, s = pcall(function() return type(name) == "string" and name or name:ToString() end)
                top = okS and s or "?"
            end
        end)
    end
    if lo == nil or hi == nil or hi <= lo then return nil, "no bone readable of " .. n end
    return hi - lo, top, n
end

--- His height from what was read of his mesh: his highest bone sits inside his head (a floor) and his asset's box
--- holds what he never shows (a ceiling: Astroneer's astronaut 289 cm by bones, 506 cm by the box, about 400 seen),
--- so with both his height is midway; with one, that one. nil with neither.
function M.his_height(box, bones)
    if type(box) == "number" and type(bones) == "number" then
        if box > bones then return (box + bones) / 2 end
        return bones
    end
    if type(box) == "number" then return box end
    if type(bones) == "number" then return bones end
    return nil
end

--- His mesh component and what it was found as: his `Mesh` (an ACharacter's), else the first component of each class
--- in `classes` (UClass objects: a skeletal mesh component's, then a static one's) - Astroneer's player pawn has a
--- capsule but no `Mesh` ("no mesh": her size stayed the capsule's). nil when none is valid.
local function live(o)
    if o == nil then return false end
    local ok, v = pcall(function() return o:IsValid() end)
    return ok and v == true
end
function M.player_mesh(pawn, classes)
    if pawn == nil then return nil, "no pawn" end
    local ok, m = pcall(function() return pawn.Mesh end)
    if ok and live(m) then return m, "Mesh" end
    for _, cls in ipairs(classes or {}) do
        local okC, comp = pcall(function() return pawn:GetComponentByClass(cls) end)
        if okC and live(comp) then
            local name = "a component"
            pcall(function() name = comp:GetFName():ToString() end)
            return comp, name
        end
    end
    return nil, "no mesh"
end

--- Her line: A <feet gl m> <fwd gl> <up gl> <vel gl m/s> <speed m/s> <airborne> <scale>
function M.avatar_line(s)
    local px, py, pz = M.to_gl(s.x, s.y, s.z)
    local yr = math.rad(s.yaw)
    local fx, fy, fz = M.dir_to_gl(math.cos(yr), math.sin(yr), 0)
    local vx, vy, vz = M.dir_to_gl(s.vx * 0.01, s.vy * 0.01, 0)
    return string.format("A %.4f %.4f %.4f %s %s %s 0 1 0 %.3f %.3f %.3f %.3f %d %s\n", px, py, pz, fmt(fx), fmt(fy), fmt(fz), vx, vy, vz,
        s.speed, s.airborne and 1 or 0, M.body(s) ~= 1 and string.format("%.3f", M.body(s)) or "1")
end

--- Her size against the player's of a person, as she is drawn: the game's (s.scale) times what the player set (s.set).
function M.body(s) return (s.scale or 1) * (s.set or 1) end

--- Turns `from` toward `to` (degrees) by at most `step` degrees.
function M.turn(from, to, step)
    local d = (to - from + 540) % 360 - 180
    if d > step then d = step elseif d < -step then d = -step end
    return (from + d + 540) % 360 - 180
end

---------------------------------------------------------------------------------------------------- her frame: his own up

--- Everything she does assumes UE's +Z is up: she walks in the XY plane, traces the ground straight down along -Z. A
--- game whose player stands on a planet (Astroneer: small round planets, gravity toward each one's centre) breaks
--- that - off the planet's pole his up is tilted, her ground rays miss every time (73 of 73 in Astroneer's menu)
--- and she stands at his height in the world's XY plane: in the air or inside the planet, never beside
--- him. So her own frame follows HIS up (the actor's up vector): an origin and three axes, ez his up, in which all of
--- her maths runs unchanged; her pipe lines, the camera's and the sun's are given in it too, so what the add-on draws
--- is the same picture (one rigid change of axes for everything it is told). M.frame nil is the world's own axes:
--- every game whose player's up stays within UP_ENGAGE of +Z never leaves it, so nothing changes there. Once his up
--- leaves it, the frame is set at his feet; it stays put (a moving origin would read his walk as standing still) and
--- is set again at his feet when his up has turned UP_REANCHOR away from its ez (about 150 m of walking on a 3 km
--- planet), her state re-expressed in the new one exactly (M.reframe) - no jump. While in her own frame the capsule
--- sweep (always upright in the world) and the navmesh hint (world points) are off: the straight step, as without them.
M.UP_ENGAGE = 2.0   -- degrees between his up and the world's +Z before her frame leaves the world's axes
M.UP_REANCHOR = 3.0 -- degrees his up may turn from her frame's before the frame is set again at his feet

local function dot3(ax, ay, az, bx, by, bz) return ax * bx + ay * by + az * bz end

--- The angle between two unit vectors, in degrees.
function M.angle_deg(ax, ay, az, bx, by, bz)
    return math.deg(math.acos(math.max(-1, math.min(1, dot3(ax, ay, az, bx, by, bz)))))
end

--- A frame at (ox, oy, oz) whose ez is (ux, uy, uz) (normalised here) and whose ex is (fx, fy, fz) laid flat on the
--- plane across ez (the world's X, else Y, when that is nearly along ez); ey = ez x ex, UE's own handedness (the world's
--- axes give back X, Y, Z). nil when the up has no length.
function M.make_frame(ox, oy, oz, ux, uy, uz, fx, fy, fz)
    local n = math.sqrt(dot3(ux, uy, uz, ux, uy, uz))
    if not (n > 1e-6) then return nil end
    ux, uy, uz = ux / n, uy / n, uz / n
    local function flat(x, y, z)
        local d = dot3(x, y, z, ux, uy, uz)
        x, y, z = x - d * ux, y - d * uy, z - d * uz
        local m = math.sqrt(dot3(x, y, z, x, y, z))
        if m < 1e-3 then return nil end
        return x / m, y / m, z / m
    end
    local ex, ey, ez = flat(fx or 1, fy or 0, fz or 0)
    if ex == nil then ex, ey, ez = flat(1, 0, 0) end
    if ex == nil then ex, ey, ez = flat(0, 1, 0) end
    return {
        ox = ox, oy = oy, oz = oz,
        ex = { ex, ey, ez },
        ey = { uy * ez - uz * ey, uz * ex - ux * ez, ux * ey - uy * ex },
        ez = { ux, uy, uz },
    }
end

--- A world point (UE cm) in frame F, and back; F nil: the world's axes, unchanged.
function M.to_local(F, x, y, z)
    if F == nil then return x, y, z end
    local dx, dy, dz = x - F.ox, y - F.oy, z - F.oz
    return dot3(dx, dy, dz, F.ex[1], F.ex[2], F.ex[3]), dot3(dx, dy, dz, F.ey[1], F.ey[2], F.ey[3]),
        dot3(dx, dy, dz, F.ez[1], F.ez[2], F.ez[3])
end

function M.to_world(F, x, y, z)
    if F == nil then return x, y, z end
    return F.ox + x * F.ex[1] + y * F.ey[1] + z * F.ez[1], F.oy + x * F.ex[2] + y * F.ey[2] + z * F.ez[2],
        F.oz + x * F.ex[3] + y * F.ey[3] + z * F.ez[3]
end

--- A direction in frame F, and back (no origin).
function M.dir_to_local(F, x, y, z)
    if F == nil then return x, y, z end
    return dot3(x, y, z, F.ex[1], F.ex[2], F.ex[3]), dot3(x, y, z, F.ey[1], F.ey[2], F.ey[3]), dot3(x, y, z, F.ez[1], F.ez[2], F.ez[3])
end

function M.dir_to_world(F, x, y, z)
    if F == nil then return x, y, z end
    return x * F.ex[1] + y * F.ey[1] + z * F.ez[1], x * F.ex[2] + y * F.ey[2] + z * F.ez[2], x * F.ex[3] + y * F.ey[3] + z * F.ez[3]
end

--- The frame she uses now, given the one she used (F, nil: the world's), his feet (ox, oy, oz) and his up:
--- F itself while his up stays within UP_ENGAGE of the world's +Z (never left) or within UP_REANCHOR of F's ez,
--- else a new frame at his feet whose ex is F's laid flat on it (the world's X when leaving the world's axes): the
--- least turn about his up, so a new frame tilts by about UP_REANCHOR and never swings round. Everything her engine is
--- told is in her frame, and an ex taken from his forward swung the frame up to 180 degrees about his up at each
--- re-anchor: her engine read her facing as turned by that much and turned her back over a second, while she ran
--- after him (Astroneer). An up that cannot be read (nil, no length) keeps F.
function M.next_frame(F, ox, oy, oz, ux, uy, uz)
    if ux == nil then return F end
    local n = math.sqrt(dot3(ux, uy, uz, ux, uy, uz))
    if not (n > 1e-6) then return F end
    ux, uy, uz = ux / n, uy / n, uz / n
    if F == nil then
        if M.angle_deg(ux, uy, uz, 0, 0, 1) <= M.UP_ENGAGE then return nil end
    elseif M.angle_deg(ux, uy, uz, F.ez[1], F.ez[2], F.ez[3]) <= M.UP_REANCHOR then
        return F
    end
    local fx, fy, fz = 1, 0, 0
    if F ~= nil then fx, fy, fz = F.ex[1], F.ex[2], F.ex[3] end
    return M.make_frame(ox, oy, oz, ux, uy, uz, fx, fy, fz) or F
end

--- The turn from frame A to frame B (either nil: the world's axes) as her engine takes it on a rebase: the unit
--- quaternion x, y, z, w in glTF axes (the A line's) taking a direction given in A to the same direction given in B; nil
--- when the axes are the same (only the origin moved). Her engine turns what it keeps about her by it: without it a
--- streak of her light 3-16 m from her body jumped 0.3-0.85 m at every new frame (its 2-3 degree tilt, Astroneer).
function M.frame_turn(A, B)
    local function axes(F)
        if F == nil then return { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } end
        return F.ex, F.ey, F.ez
    end
    local a, b = { axes(A) }, { axes(B) }
    -- m[i][j]: B's axis i along A's axis j (UE), so a direction's B coordinates are m times its A ones; then the same in
    -- glTF's axis order (x, z, y): a reflection on both sides, so still a turn
    local g = { 1, 3, 2 }
    local m = {}
    for i = 1, 3 do
        m[i] = {}
        for j = 1, 3 do
            local bi, aj = b[g[i]], a[g[j]]
            m[i][j] = bi[1] * aj[1] + bi[2] * aj[2] + bi[3] * aj[3]
        end
    end
    local x, y, z, w
    local tr = m[1][1] + m[2][2] + m[3][3]
    if tr > 0 then
        local s = 0.5 / math.sqrt(tr + 1)
        w, x, y, z = 0.25 / s, (m[3][2] - m[2][3]) * s, (m[1][3] - m[3][1]) * s, (m[2][1] - m[1][2]) * s
    elseif m[1][1] > m[2][2] and m[1][1] > m[3][3] then
        local s = 2 * math.sqrt(1 + m[1][1] - m[2][2] - m[3][3])
        w, x, y, z = (m[3][2] - m[2][3]) / s, 0.25 * s, (m[1][2] + m[2][1]) / s, (m[1][3] + m[3][1]) / s
    elseif m[2][2] > m[3][3] then
        local s = 2 * math.sqrt(1 + m[2][2] - m[1][1] - m[3][3])
        w, x, y, z = (m[1][3] - m[3][1]) / s, (m[1][2] + m[2][1]) / s, 0.25 * s, (m[2][3] + m[3][2]) / s
    else
        local s = 2 * math.sqrt(1 + m[3][3] - m[1][1] - m[2][2])
        w, x, y, z = (m[2][1] - m[1][2]) / s, (m[1][3] + m[3][1]) / s, (m[2][3] + m[3][2]) / s, 0.25 * s
    end
    local n = math.sqrt(x * x + y * y + z * z + w * w)
    if w < 0 then n = -n end
    x, y, z, w = x / n, y / n, z / n, w / n
    if w > 0.9999999 then return nil end
    return x, y, z, w
end

--- The rebase line for a change from frame A to frame B: "F\n" when the axes stayed, else "F <qx> <qy> <qz> <qw>\n".
function M.rebase_line(A, B)
    local x, y, z, w = M.frame_turn(A, B)
    if x == nil then return "F\n" end
    return string.format("F %.7f %.7f %.7f %.7f\n", x, y, z, w)
end

-- Her state, as M.follow keeps it: places (an x and a y at her height), directions in her plane, angles.
-- (his trail is not among them: it is only walked by with a sweep, and in her own frame there is none)
local REFRAME_POINTS = { { "x", "y" }, { "goal_x", "goal_y" }, { "hx", "hy" }, { "look_x", "look_y" }, { "roam_x", "roam_y" },
    { "sample_x", "sample_y" } }
local REFRAME_POINTS_3 = { { "fly_sx", "fly_sy", "fly_sz" }, { "fly_px", "fly_py", "fly_pz" } } -- places with a height of their own
local REFRAME_DIRS = { { "vx", "vy" }, { "pvx", "pvy" }, { "rvx", "rvy" }, { "slide_dir_x", "slide_dir_y" } }

--- Re-expresses her state s, kept in frame A, in frame B (either nil: the world's axes): the same places and headings
--- in the world, so a change of frame never moves her. Her height and ground go with her own place; a place she only
--- keeps an x and y of is taken at her height. The ground trace's memory is re-expressed too (its last hit is still
--- good for GROUND_KEEP).
function M.reframe(s, A, B)
    s.trail, s.trail_to, s.rest_to, s.search = nil, nil, nil, nil -- places of the old frame
    local hz = s.z or 0
    local function point(x, y, z)
        return M.to_local(B, M.to_world(A, x, y, z))
    end
    local function dir(x, y)
        local wx, wy, wz = M.dir_to_world(A, x, y, 0)
        local lx, ly = M.dir_to_local(B, wx, wy, wz)
        return lx, ly
    end
    if type(s.ground) == "number" and type(s.x) == "number" and type(s.y) == "number" then
        local _, _, gz = point(s.x, s.y, s.ground)
        s.ground = gz
    end
    for _, k in ipairs(REFRAME_POINTS) do
        local x, y = s[k[1]], s[k[2]]
        if type(x) == "number" and type(y) == "number" then
            local lx, ly, lz = point(x, y, hz)
            s[k[1]], s[k[2]] = lx, ly
            if k[1] == "x" then s.z = lz end
        end
    end
    for _, k in ipairs(REFRAME_POINTS_3) do
        if type(s[k[1]]) == "number" then s[k[1]], s[k[2]], s[k[3]] = point(s[k[1]], s[k[2]], s[k[3]]) end
    end
    if type(s.fly_vx) == "number" then
        s.fly_vx, s.fly_vy, s.fly_vz = M.dir_to_local(B, M.dir_to_world(A, s.fly_vx, s.fly_vy, s.fly_vz))
    end
    for _, k in ipairs(REFRAME_DIRS) do
        local x, y = s[k[1]], s[k[2]]
        if type(x) == "number" and type(y) == "number" then s[k[1]], s[k[2]] = dir(x, y) end
    end
    if type(s.yaw) == "number" then
        local x, y = dir(math.cos(math.rad(s.yaw)), math.sin(math.rad(s.yaw)))
        s.yaw = math.deg(math.atan(y, x))
    end
    if type(s.heading) == "number" then
        local x, y = dir(math.cos(s.heading), math.sin(s.heading))
        s.heading = math.atan(y, x)
    end
    local g = s.trace
    if g ~= nil and type(g.x) == "number" and type(g.y) == "number" then
        local gz = type(g.z) == "number" and g.z or hz
        local lx, ly, lz = point(g.x, g.y, gz)
        g.x, g.y = lx, ly
        if type(g.z) == "number" then g.z = lz end
    end
end

---------------------------------------------------------------------------------------------------- the sun

--- An sRGB 8-bit channel (an FColor's) to linear.
function M.srgb_to_linear(c)
    c = c / 255
    if c <= 0.04045 then return c / 12.92 end
    return ((c + 0.055) / 1.055) ^ 2.4
end

--- A black body's colour at `kelvin` (linear RGB, max 1): Tanner Helland's fit, the curve Unreal's light temperature follows.
function M.temperature_rgb(kelvin)
    local t = math.max(1000, math.min(kelvin, 40000)) / 100
    local r, g, b
    if t <= 66 then
        r = 255
        g = 99.4708025861 * math.log(t) - 161.1195681661
        b = t <= 19 and 0 or 138.5177312231 * math.log(t - 10) - 305.0447927307
    else
        r = 329.698727446 * (t - 60) ^ -0.1332047592
        g = 288.1221695283 * (t - 60) ^ -0.0755148492
        b = 255
    end
    local function c(v) return M.srgb_to_linear(math.max(0, math.min(255, v))) end
    r, g, b = c(r), c(g), c(b)
    local m = math.max(r, g, b, 1e-6)
    return r / m, g / m, b / m
end

--- Of the directional lights (each {intensity, affects, visible, atmosphere, name}), the sun: lights the world,
--- shown, the atmosphere's sun first, then the brightest. Returns its index or nil.
function M.pick_sun(lights)
    local best, best_score = nil, -1
    for i, l in ipairs(lights) do
        if l.affects ~= false and l.visible ~= false and (l.intensity or 0) > 0 and not (l.name or ""):find("Default__", 1, true) then
            local score = (l.atmosphere and 1e9 or 0) + l.intensity
            if score > best_score then best, best_score = i, score end
        end
    end
    return best
end

--- Where the i-th (0-based) of the rays toward the sun starts, from her feet (cm at her natural size): up her body, 20 cm
--- to one side or the other, the four heights turning a quarter about her.
function M.sun_ray_from(i)
    local side = i % 2 == 0 and 20.0 or -20.0
    local row = i // 2
    if row % 2 == 0 then return side, 0.0, 15.0 + 45.0 * row end
    return 0.0, side, 15.0 + 45.0 * row
end

--- How much of her the sun reaches, 0..1: `reach` keeps the rays' answers (lit[i], next), `trace(ox, oy, oz)` answers one
--- from that point about her feet (true: nothing in the way; nil: no answer). All of them the first time and where she was
--- put somewhere else, else the next few in turn. nil while no ray has answered.
function M.sun_reach(reach, x, y, z, scale, trace)
    local moved = reach.x == nil or math.abs(x - reach.x) + math.abs(y - reach.y) + math.abs(z - reach.z) > M.SUN_JUMP
    reach.x, reach.y, reach.z = x, y, z
    if moved then reach.lit, reach.next = {}, 0 end
    for _ = 1, #reach.lit < M.SUN_RAYS and M.SUN_RAYS or M.SUN_RAYS_AT_ONCE do
        local ox, oy, oz = M.sun_ray_from(reach.next)
        local open = trace(ox * scale, oy * scale, oz * scale)
        if open == nil then break end
        reach.lit[reach.next + 1] = open and 1 or 0
        reach.next = (reach.next + 1) % M.SUN_RAYS
    end
    local sum = 0
    for _, l in ipairs(reach.lit) do sum = sum + l end
    return #reach.lit > 0 and sum / #reach.lit or nil
end

--- The light line: L <toward the sun, glTF> <linear colour> <intensity> <visible>. rot: the light component's rotation
--- (it shines along its forward axis); color: its FColor; temperature: kelvin or nil; lux: its Intensity; F: her frame
--- (nil, the world's axes), the direction given in it.
function M.light_line(rot, color, temperature, lux, visible, F)
    local fx, fy, fz = M.rotator_axes(rot.Pitch, rot.Yaw, rot.Roll)
    local tx, ty, tz = M.dir_to_gl(M.dir_to_local(F, -fx, -fy, -fz))
    local r, g, b = M.srgb_to_linear(color.R or 255), M.srgb_to_linear(color.G or 255), M.srgb_to_linear(color.B or 255)
    if temperature then
        local kr, kg, kb = M.temperature_rgb(temperature)
        r, g, b = r * kr, g * kg, b * kb
    end
    local m = math.max(r, g, b, 1e-6)
    local intensity = M.SUN_LUX and math.max(0, math.min((lux or 0) / M.SUN_LUX, 16)) or 1
    return string.format("L %s %s %s %.4f %.4f %.4f %.3f %.2f\n", fmt(tx), fmt(ty), fmt(tz), r / m, g / m, b / m, intensity, visible)
end

---------------------------------------------------------------------------------------------------- the ground

--- Should she trace the ground now? g: the last trace {at, x, y}; at most every TRACE_MIN, at least every TRACE_MAX,
--- and in between once she moved TRACE_MOVE.
function M.should_trace(g, now, x, y)
    if g.at == nil then return true end
    local since = now - g.at
    if since < M.TRACE_MIN then return false end
    if since >= M.TRACE_MAX then return true end
    local dx, dy = x - g.x, y - g.y
    return dx * dx + dy * dy >= M.TRACE_MOVE * M.TRACE_MOVE
end

--- Her ground: under her (`ground(x, y, from, to)` -> the height of the first surface a line trace from `from` to `to`
--- hits, down or up, or nil), rate-limited; a miss keeps the last one GROUND_KEEP seconds; with no trace, the player's
--- ground while he stands on it. The trace starts above the higher of her and the player's feet (she steps up onto the
--- ledge he climbed); a surface more than STEP_UP above her own feet is hers only if nothing is between her and it - a
--- balcony the player stands on over her head is a ceiling to her, and she stays on her floor. Separately, a surface
--- more than OBJECT_BAND above the PLAYER's own feet is never hers either, ceiling or not - a ledge/balcony he
--- actually climbed has HIM up there too; an isolated prop (a crate, a table, a railing) near him does not, and a
--- single downward ray cannot otherwise tell the two apart (both read as "higher surface, nothing overhead"). The
--- retrace below (from z - 1 down) ONLY replaces z when it actually finds something lower (a crate sitting on a
--- floor); finding nothing there is not "no floor" - on a continuous slope or a hill, the surface already found
--- (z itself) IS the only floor there is, and the OLD retrace discarding it (review finding) sank her through
--- her own real floor the moment she stood more than OBJECT_BAND above the player's feet on one.
--- The first surface at (x, y) down from `top` to `bottom`; with none, the first from LOOK_UP higher down to `top`, if a
--- ray up from `feet` meets nothing short of it (an upper floor over her is a ceiling to her: SAME_SURFACE) - nil when
--- neither. `big`: his size (>= 1). The second value: true when it came from higher.
function M.surface(ground, x, y, feet, top, bottom, big)
    local z = ground(x, y, top, bottom)
    if z ~= nil then return z, false end
    local up = ground(x, y, top + M.LOOK_UP * big, top)
    if up == nil then return nil, false end
    local seen = ground(x, y, feet + M.STEP_UP * 0.5, up + 1)
    if seen ~= nil and seen < up - M.SAME_SURFACE then return nil, false end
    return up, true
end

--- His standing height against a standard character's (1: unknown).
function M.his_scale(p)
    local half = p.standing or p.half_height
    return type(half) == "number" and half > 0 and half / M.REF_HALF_HEIGHT or 1
end

function M.update_ground(s, p, now, ground, force)
    s.trace = s.trace or {}
    local g = s.trace
    if ground ~= nil and now ~= nil and (force or M.should_trace(g, now, s.x, s.y)) then
        local big = math.max(1, M.his_scale(p))
        local top = math.max(s.z, p.z) + M.TRACE_UP * big
        local bottom = math.min(s.z, p.z) - M.TRACE_DOWN * big
        local z, risen = M.surface(ground, s.x, s.y, s.z, top, bottom, big)
        if risen then g.risen = (g.risen or 0) + 1 end
        if z ~= nil and not force and z > s.z + M.STEP_UP and ground(s.x, s.y, s.z + M.STEP_UP * 0.5, z - 1) ~= nil then
            z = ground(s.x, s.y, s.z + M.STEP_UP, bottom) -- under a ceiling: her own floor
            g.ceilings = (g.ceilings or 0) + 1
        end
        if z ~= nil and z > p.z + M.OBJECT_BAND then
            local under = ground(s.x, s.y, z - 1, bottom) -- not a ledge he's on: is there a real floor under/around it?
            if under ~= nil then
                z = under -- yes - a crate (or similar) over a floor: the floor is hers, not the crate's top
                g.objects = (g.objects or 0) + 1
            else
                -- the retrace found nothing - but a single downward ray cannot tell a continuous slope (keep
                -- z) from an isolated object sitting over a void (a crate at a pit's edge, him down in the
                -- pit: the SAME "nothing lower" reading, for the opposite reason - review finding). CONSERVATIVE
                -- One more ray, at the midpoint between her and him: a CONTINUOUS slope reads there somewhere
                -- between their heights - keep z. A floor at HIS level beside her raised surface is an object -
                -- discard. Open air there (nothing found) is the ambiguous case a single ray cannot settle: an
                -- object over a void (a crate at a pit's edge) or a balcony whose stairs are off this straight
                -- line read the same. The POLICY: when it is unclear,
                -- she stays on HIS floor - a companion beside him never looks broken; one standing on a crate
                -- over a pit does; one not following him onto a balcony is merely modest. While he is falling or
                -- airborne (a jump, a ladder) p.z is no floor height at all: no verdict, keep z.
                if not p.falling then
                    local midx, midy = (s.x + p.x) / 2, (s.y + p.y) / 2
                    local mid_z = M.surface(ground, midx, midy, p.z, top, bottom, big)
                    if mid_z == nil or math.abs(mid_z - p.z) <= M.OBJECT_CONTINUITY or (risen and mid_z > z - M.RISE_SHARE * (z - p.z)) then
                        z = nil -- an object (or, unclear, the safe side): not her floor
                        g.objects = (g.objects or 0) + 1
                    end
                end
            end
        end
        g.at, g.x, g.y, g.traces = now, s.x, s.y, (g.traces or 0) + 1
        if z ~= nil then
            g.z, g.hit_at = z, now
        else
            g.misses = (g.misses or 0) + 1
        end
    end
    if g.z ~= nil and now ~= nil and now - g.hit_at <= M.GROUND_KEEP then
        s.ground = g.z
    elseif not p.falling then
        s.ground = p.z
    end
end

---------------------------------------------------------------------------------------------------- follow brain

--- His velocity (UE cm/s) as a raw fact: what the game reports (vx, vy - nil: no report), unless his own displacement
--- says he moves much faster - a pawn the game moves without a movement component reports ~0 while it walks (Mecha
--- Chameleon: she followed "at a slow walk however far, then teleported"), and the camera-only fallback has
--- no report at all (the camera's displacement). The displacement is measured over the REAL time since the last sample
--- (now: the tick clock, seconds - never the frame's clamped dt) and averaged over ~50 ms; a gap over GAP_MAX (a hitch,
--- frames without an answer) or a speed over JUMP_SPEED (a respawn, a cut) starts it over instead of reading as a sprint
--- (review of 0.2.6: a 1 s hitch read 10x his speed). st: this function's own state.
M.GAP_MAX, M.JUMP_SPEED = 0.25, 4000.0
function M.real_velocity(st, x, y, vx, vy, now)
    local gap = st.t ~= nil and now - st.t or nil
    if gap ~= nil and gap > 0 then
        local ux, uy = (x - st.x) / gap, (y - st.y) / gap
        if gap > M.GAP_MAX or ux * ux + uy * uy > M.JUMP_SPEED ^ 2 then
            st.vx, st.vy = nil, nil -- a hitch or a jump: no speed from it, a fresh start
        else
            local k = math.min(1, gap * 20)
            st.vx = st.vx == nil and ux or st.vx + (ux - st.vx) * k
            st.vy = st.vy == nil and uy or st.vy + (uy - st.vy) * k
        end
    end
    if gap == nil or gap > 0 then st.x, st.y, st.t = x, y, now end
    if st.vx == nil then return vx or 0, vy or 0 end
    if vx == nil then return st.vx, st.vy end
    local said, moved = math.sqrt(vx * vx + vy * vy), math.sqrt(st.vx * st.vx + st.vy * st.vy)
    if moved > said * 1.5 + M.GO_START then return st.vx, st.vy end
    return vx, vy
end

--- Is a fresh navmesh path query due (optional long-range steering hint)? `at`: when the last one was taken
--- (nil: never). Gates the GLUE's call, not a frame-rate thing M here decides on its own - never more than
--- once per NAV_EVERY seconds, so a comparatively expensive synchronous query never runs every frame.
function M.nav_due(at, now)
    return at == nil or now - at >= M.NAV_EVERY
end

--- Is she near enough to him (within NAV_MAX, straight) for a navmesh path to be asked for at all?
function M.nav_near(fx, fy, fz, tx, ty, tz)
    local dx, dy, dz = tx - fx, ty - fy, tz - fz
    return dx * dx + dy * dy + dz * dz <= M.NAV_MAX * M.NAV_MAX
end

--- Her next steering goal given a cached navmesh path (optional - nil/empty `points`: the plain goal,
--- unchanged, so a level with no baked NavMesh, or a game where the query call is missing or threw, behaves
--- exactly as without this). `points`: {x, y} pairs from the last successful, non-partial path query, nearest
--- first. Skips every point already within NAV_LOOKAHEAD of her (she steers at the next useful bend, not every
--- polyline vertex - a dense path would otherwise stall her re-aiming every few cm); the LAST point replaces
--- the plain goal only once she is past every point before it. `first`, `last` (optional): only those points
--- (M.follow asks about a path's BENDS alone - its first point is where she was when it was asked, up to
--- NAV_EVERY ago, and its last is him, where her own place beside him is the better goal).
function M.nav_goal(x, y, goal_x, goal_y, points, first, last)
    if points == nil or #points == 0 then return goal_x, goal_y end
    for i = first or 1, last or #points do
        local pt = points[i]
        local dx, dy = pt[1] - x, pt[2] - y
        if dx * dx + dy * dy > M.NAV_LOOKAHEAD * M.NAV_LOOKAHEAD then return pt[1], pt[2] end
    end
    return goal_x, goal_y
end

--- One try: from (x, y), by (dx, dy) - nil if it would land nearer the player than clear_r AND nearer him than she
--- was (she must never be pushed toward him inside his personal space by a SLIDE; one that takes her out of it, or
--- round him no nearer, is fine - M.follow passes his KEEP: at the old 90 cm, a stroll's slide along a wall carried
--- her from 255 cm to 91 cm of him, where no stroll may start again - the caller passes clear_r for a slide
--- candidate only, nil/0 for the direct
--- move: the direct move already has its own push-away steering in M.follow, before M.walk_collide is ever
--- called, and vetoing it too would read a merely-nearby direct step as "blocked", halving her pace and
--- counting a blocked frame for no obstacle at all), or if `sweep` finds her body blocked there; else the
--- landing x, y. `sweep(x1, y1, x2, y2) -> true if blocked` is ALREADY fail-safe at the call site (the glue's
--- capsule-sweep closure, or the test stub) - a throw there is the glue's job to latch, not this pure
--- function's; `sweep == nil` always answers clear (the caller only reaches here once a sweep IS given - see
--- M.follow).
local function try_move(x, y, dx, dy, sweep, px, py, clear_r, stats)
    local nx, ny = x + dx, y + dy
    if clear_r and clear_r > 0 then
        local d2 = (nx - px) ^ 2 + (ny - py) ^ 2
        if d2 < clear_r * clear_r and d2 < (x - px) ^ 2 + (y - py) ^ 2 then return nil end
    end
    if sweep == nil then return nx, ny end
    if stats then stats.sweeps = (stats.sweeps or 0) + 1 end
    if sweep(x, y, nx, ny) then return nil end
    return nx, ny
end

--- Fix #3: where she lands when she is PUT at a spot (first placement, TELEPORT, floor apart, stuck) - never
--- inside geometry, the way an unconditional teleport could before this. `sweep` already answers (blocked,
--- time) - see trace_capsule/capsule_sweep's own doc; `sweep == nil` always answers clear (the caller only
--- reaches here once a sweep IS given, same convention as try_move above). From the PLAYER's own position
--- (px, py) toward the candidate (cx, cy): if clear, she lands there exactly (as with no sweep). If blocked,
--- the free point along that SAME line - hit.Time short by about her own radius (M.SWEEP_RADIUS, a margin,
--- not literally her edge). Returns x, y (the landing point - ALWAYS a real point along the line, even when
--- not `ok`, so the caller can fall back to the best of several partial results - review finding, round 2:
--- the old "too little room" miss returned nil, nil, pushing the caller all the way to an unswept last
--- resort), ok (true once `free` reaches `near_player`, M.NEAR_PLAYER * scale), and free itself (the achieved distance - math.huge with no sweep, 0 if px,py and cx,cy
--- already coincide).
local function sweep_place(px, py, cx, cy, sweep, near_player)
    if sweep == nil then return cx, cy, true, math.huge end
    local dx, dy = cx - px, cy - py
    local dist = math.sqrt(dx * dx + dy * dy)
    if dist < 1e-3 then return px, py, true, 0 end
    local blocked, time = sweep(px, py, cx, cy)
    if not blocked then return cx, cy, true, dist end
    local free = math.max(0, (time or 0) * dist - M.SWEEP_RADIUS)
    local ux, uy = dx / dist, dy / dist
    return px + ux * free, py + uy * free, free >= near_player, free
end

--- The substepped walk, collision-aware: from (x, y), `total` cm along unit (ux, uy); `sweep` a capsule sweep
--- (see try_move) - ported from the Death Stranding follower's frame()-loop + try_step/slide (astra.cpp:580-
--- 607, in spirit: ONE capsule sweep per try here, where astra.cpp tests two spheres, since UE4SS gives one
--- call that already sweeps her whole body). `cross_for_side`: (her walk direction x the raw goal direction) -
--- only its SIGN matters, and only the FIRST time a slide is needed this stretch. `prev_side`/`prev_dir_x,y`:
--- what the LAST frame committed to (nil: nothing yet) - both are STICKY across frames (round-tripped through
--- the caller's persisted state), for two reasons astra-in-death-stranding's own port notes found by
--- reproducing the stalls directly: (1) with nothing committed yet, the walk direction and the raw goal
--- direction are the SAME vector, so their cross product is noise - re-picking a side fresh every frame
--- flip-flops between the two slide options and she never commits; (2) even with a side fixed, retrying the
--- fixed angle list smallest-first every frame oscillates in a stable 2-frame cycle right at a hard boundary
--- (pressed flush against a wall) - trying the exact direction that worked last FIRST, before the fixed list,
--- breaks the cycle ("keep doing what is working" beats "always prefer the smallest turn"). Both are returned
--- even on a frame that needed no slide at all - dropping them the moment a frame is briefly clear re-opens the
--- same stall over a wider, less predictable range; the caller drops them only on a real placement/teleport.
--- Returns final x, y, whether she ran out of substeps or every slide angle failed this frame, the side/
--- direction now committed (both nil: clear, nothing to stay committed to), and whether a sweep reported a
--- block AT ALL this frame (even one she slid around successfully) - the stuck detector's own input (see
--- M.follow), never just the "truly stuck" case below.
function M.walk_collide(x, y, ux, uy, total, sweep, substep, max_substeps, px, py, clear_r, cross_for_side, prev_side, prev_dir_x, prev_dir_y, stats)
    if sweep == nil or total <= 0 then return x + ux * total, y + uy * total, false, nil, nil, nil, false end
    local left, n, blocked_out, side, any_blocked = total, 0, false, prev_side, false
    local dir_x, dir_y = prev_dir_x, prev_dir_y
    while left > 1e-4 and n < max_substeps do
        n = n + 1
        local len = math.min(left, substep)
        local nx, ny = try_move(x, y, ux * len, uy * len, sweep, px, py, nil, stats) -- the direct move: no clear_r veto
        if nx ~= nil then
            x, y, left = nx, ny, left - len
        else
            any_blocked = true
            if side == nil then side = (cross_for_side >= 0) and 1 or -1 end
            local found, slen = false, len * M.SLIDE_FACTOR
            if dir_x ~= nil then
                local sxn, syn = try_move(x, y, dir_x * slen, dir_y * slen, sweep, px, py, clear_r, stats)
                if sxn ~= nil then x, y, found = sxn, syn, true end
            end
            if not found then
                for _, ang in ipairs(M.SLIDE_ANGLES) do
                    local a = ang * side
                    local c, sn = math.cos(a), math.sin(a)
                    local sx, sy = ux * c - uy * sn, ux * sn + uy * c
                    local sxn, syn = try_move(x, y, sx * slen, sy * slen, sweep, px, py, clear_r, stats)
                    if sxn ~= nil then x, y, found, dir_x, dir_y = sxn, syn, true, sx, sy break end
                end
            end
            left = left - len -- the full substep is spent whether she slid 0.7x of it or not at all (astra.cpp:605)
            if not found then blocked_out = true break end
        end
    end
    return x, y, blocked_out, side, dir_x, dir_y, any_blocked
end

-- The brain's helpers: follow.hpp's functions in UE's axes. UE is left-handed with Z up: a yaw that grows turns to his
-- RIGHT, so his right is (-fy, fx) (follow.hpp, right-handed: (fy, -fx)), and where follow.hpp turns his heading by
-- -side * angle toward her side, this turns it by +side * angle.

local TAU = 2 * math.pi
local function clamp(v, lo, hi)
    if v < lo then return lo end
    if v > hi then return hi end
    return v
end
local function hypot(x, y) return math.sqrt(x * x + y * y) end

--- A number in [0, 1) from her own xorshift32 (follow.hpp's rand01, bit for bit): her trips and strolls go the same
--- way run after run.
local function rand01(s)
    local x = s.rng
    if x == nil or x == 0 then x = 0x9E3779B9 end
    x = x ~ ((x << 13) & 0xFFFFFFFF)
    x = x ~ (x >> 17)
    x = x ~ ((x << 5) & 0xFFFFFFFF)
    s.rng = x
    return (x >> 8) * (1.0 / 16777216.0)
end
local function range(s, a, b) return a + rand01(s) * (b - a) end

--- Her brain's own fields, for a state table that brings only {placed, x, y, z, yaw} (the glue's, a test's).
local function ready(s)
    if s.mode ~= nil then return end
    s.mode = "idle" -- "idle": standing about (turning to him, now and then off for a stroll); "follow": coming along
                    -- beside him, or walking up to where he stopped; "roam": strolling to a spot near him
    s.v, s.acc, s.heading = s.v or 0, 0, math.rad(s.yaw or 0) -- her gait: speed (cm/s), its change, travel heading (rad)
    s.vx, s.vy, s.speed = s.vx or 0, s.vy or 0, s.speed or 0
    s.teleports = s.teleports or 0
    s.rng = s.rng or 0x9E3779B9
    s.idle_left, s.look_around_left, s.turning = 3, 0, false
    s.roam_x, s.roam_y, s.roam_speed, s.roam_left = 0, 0, 150, 0
    -- the place beside him she keeps (degrees off his heading, cm), re-picked every few seconds so she drifts ahead and
    -- back like someone walking with him; the side she is on (+1: his right)
    s.trip_angle, s.trip_dist, s.trip_left, s.side = 75, 220, 0, 1
    s.has_sample = false
    -- her teleport in a puff of smoke: the counts the glue raises teleport_out / teleport_in / teleport_done for, and
    -- how long until she is put (vanish_left) and until the puff is let go (done_left)
    s.puffs_out, s.puffs_in, s.puffs_done, s.vanish_left, s.done_left = 0, 0, 0, 0, 0
    s.stuck_time, s.stuck_giveup, s.stuck_best, s.stuck_blocked_seen = 0, 0, 1e9, false
end

--- His heading as she walks with him (unit): his eased pace's, or the last sample's while that is still small.
local function his_heading(s)
    local r, v = hypot(s.rvx, s.rvy), hypot(s.pvx, s.pvy)
    if r > 30 then return s.rvx / r, s.rvy / r end
    if v > 1e-4 then return s.pvx / v, s.pvy / v end
    return 1, 0
end

--- Her place beside him while he walks: his heading turned by the trip's angle toward her side, trip_dist out from his
--- eased position (farther by `wide`, else by s.wide: M.fit_size).
local function beside_spot(s, wide)
    local a = math.rad(s.side * s.trip_angle) -- UE: +angle turns to his right
    local c, sn = math.cos(a), math.sin(a)
    local dx, dy = his_heading(s)
    local dist = s.trip_dist * (wide or s.wide or 1)
    return s.hx + (dx * c - dy * sn) * dist, s.hy + (dx * sn + dy * c) * dist
end

--- Where she is put near him: in front of him at a side (APPEAR_AHEAD, APPEAR_SIDE), on the side she was on (mirror
--- -1: the other side).
local function appear_spot(s, p, ds, mirror)
    local yr = math.rad(p.yaw)
    local fx, fy = math.cos(yr), math.sin(yr)
    local rx, ry = -fy, fx -- UE: +Y is to the right of +X
    local side = (s.side < 0 and -1 or 1) * (mirror or 1)
    local ahead, aside = M.APPEAR_AHEAD * ds, M.APPEAR_SIDE * ds * side
    return p.x + fx * ahead + rx * aside, p.y + fy * ahead + ry * aside
end

---------------------------------------------------------------------------------- her size as the player set it
-- Astra has a slider for each game, 50 to 200 % (p.size, 1 = the size the game gives her; the add-on tells it, the Z
-- line). Not her body alone goes by it. The laws are the Unity games' (GaitLaw.PaceAt, RoomLaw, HurryLaw of
-- astra-bepinex) and the REDengine ones' (follow.hpp, Sized). At 100 % every number of hers is what it is without it.
M.SET_EASE = 1.5                -- 1/s: a change comes in at this much a second at most; at once while she is not seen
M.SET_OF_FAR = 0.7              -- she sets off after him at most this part of the way to where she is put near him
M.HURRY = 1.5                   -- left behind, a small one runs at most this much faster than her own run, and never
                                -- faster than at 100 %...
M.HURRY_EASE = 0.4              -- 1/s: ...coming and going by this much a second...
M.HURRY_BESIDE = 0.85           -- ...and beside him too, while he goes faster than this part of her own run...
M.HURRY_GAINS = 10.0            -- cm/s: ...and only when it gets her there: this much faster than he goes
M.ROOM_EVERY = 0.25             -- s between looks whether there is room for a big one's place beside him
M.ROOM_EASE = 1.0               -- 1/s: her distances shrink to the ordinary ones, and grow again, by this much a second

--- Her own paces at the size `k` the player set. Smaller, by as much as she is smaller: her legs go as often as ever,
--- her steps are short. Bigger, by its root: a big body's steps are longer and rarer.
function M.pace_at(k)
    if not (k > 0) or k == math.huge then return 1 end
    return k < 1 and k or math.sqrt(k)
end

--- How much farther off a big one stands, walks and is put - at twice her size, as near as ever, she fills his view.
--- Never under 1; `start`: where she sets off after him, `far`: where she is put near him instead.
function M.wider_at(k, start, far)
    if not (k > 1) or k == math.huge then return 1 end
    if start > 0 and start * k > M.SET_OF_FAR * far then k = M.SET_OF_FAR * far / start end
    return math.max(k, 1)
end

--- What her own paces are multiplied by: her size in this game, and what the player's changes them by.
function M.own_pace(s) return (s.scale or 1) * M.pace_at(s.set or 1) end

--- `now` toward `to` by at most `by`.
local function toward(now, to, by)
    if math.abs(to - now) <= by then return to end
    return to > now and now + by or now - by
end

--- One frame: s.set (the size the player set, eased) and s.wide (how much farther off she is for it). `size`: what the
--- player set, nil: not known. `seen` false: she is not on the screen, a change is taken at once.
function M.fit_size(s, size, dt, seen, start, far)
    local to = type(size) == "number" and size > 0 and size < math.huge and size or 1
    if s.set == nil or not seen then s.set = to else s.set = toward(s.set, to, M.SET_EASE * dt) end
    s.wide_open = M.wider_at(s.set, start, far)
    if s.wide == nil or not seen then s.wide, s.no_room = s.wide_open, false end
    if s.wide_open == 1 then
        s.wide = 1
    else
        s.wide = math.min(toward(s.wide, s.no_room and 1 or s.wide_open, M.ROOM_EASE * dt), s.wide_open)
    end
end

--- Is there room for a big one's place, at (x, y), beside him? A wall before it: she comes as near as at 100 %, or the
--- place behind the wall would send her the way round into the next room.
local function look_for_room(s, p, x, y, sweep, dt)
    s.room_left = (s.room_left or 0) - dt
    if s.room_left > 0 then return end
    s.room_left = M.ROOM_EVERY
    s.no_room = sweep(p.x, p.y, x, y) and true or false
end

--- Her run at a size below 100 % is slow, and he is as fast as ever: she hurries far behind him, till she is with him
--- again, and beside him while he goes on faster than she can run - else she would drop behind, hurry and drop behind
--- again, over and over. Only when that keeps her with him: after one who runs faster still she keeps her own pace, her legs no quicker
--- than ever, and is put near him like anyone left too far behind. `run`: her own fastest pace, `rv`: his, `apart` how
--- far he is; start, far: as M.wider_at's.
function M.hurry_step(s, run, rv, apart, start, far, dt)
    local k, want = s.set or 1, 1
    if k < 1 and run > 0 then
        local most = math.min(M.HURRY, 1 / k)
        -- from twice where she sets off, all the way back to it
        if apart > math.min(2 * start, far / 2) then s.hurries = true
        elseif not (apart > start) then s.hurries = false end
        if (s.hurries or rv > M.HURRY_BESIDE * run) and rv < run * most - M.HURRY_GAINS then want = most end
    else
        s.hurries = false
    end
    s.hurry = toward(s.hurry or 1, want, M.HURRY_EASE * dt)
end

--- `calm`: she has come to stand beside him, or ended a stroll: the long pause.
local function begin_idle(s, look_around, calm)
    s.mode, s.turning = "idle", false
    s.rest_to, s.rest_phase = nil, nil
    s.idle_left = calm and range(s, M.STAND_MIN, M.STAND_MAX) or range(s, 3, 8)
    s.look_around_left = look_around and range(s, 0.8, 2.5) or 0
end

--- A new place beside him: 50 degrees (a little ahead) to 105 (a little behind) off his heading, between her personal
--- space and 70 % of the way to follow_start; kept 3 to 7 s.
local function pick_trip(s, keep, follow_start, ds)
    local nearer = math.max(keep * 1.15, 100 * ds)
    local further = math.max(nearer + 30 * ds, keep + (follow_start - keep) * 0.7)
    s.trip_angle = range(s, 50, 105)
    s.trip_dist = range(s, nearer, further)
    s.trip_left = range(s, 3, 7)
end

--- A stroll's pace, cm/s.
local function stroll_pace(s)
    return range(s, M.STROLL_SLOWEST, M.STROLL_FASTEST) * M.own_pace(s)
end

--- Her pace walking up to him who stands, cm/s, `left` cm to go, she `size` times her own.
function M.walk_up(left, size)
    local near = math.min(size * M.WALK_UP_TOP, size * M.WALK_UP + math.max(0, left - size * M.WALK_UP_FROM) * M.WALK_UP_PER_M)
    return math.min(size * M.WALK_UP_FAR_TOP, near + math.max(0, left - size * M.WALK_UP_FAR) * M.WALK_UP_PER_M)
end

--- Her way, `nearest` to him, keeps clear of him: out of his personal space and STROLL_CLEAR, or, when she sets off
--- nearer than that (`apart`), no nearer than she stands.
function M.keeps_clear(nearest, apart, keep, ds)
    return nearest >= math.min(apart, keep + M.STROLL_CLEAR * ds) - 5
end

--- Filmed from behind him (p.lens off him), a stroll ends where he sees her: within PICTURE_IN degrees of the camera's
--- line to him, no nearer the camera than PICTURE_NEAR, its straight way no nearer it than PICTURE_CLEAR (or than she
--- stands). A camera nearer him than that is his own eyes, or pressed to his back by a wall: he turns his head, any
--- place will do. Without it she strolled off behind the camera and stood there, out of sight (The Witcher 3: every
--- sixth moment of his standing).
--- Nor, farther off than he is, behind his own back: PICTURE_HIDES to either side of the camera's line to him, at his
--- distance from it, he covers her.
--- Through his own eyes, while he stands: a stroll ends where he sees her as he looks when it begins (M.looks_on: waiting
--- for FRAMED_AFTER, she set out behind his back in the seconds after he had turned, and was back 15-22 s later). Once he
--- has stood FRAMED_AFTER, his view still, she rests there too, and comes into it. "There" is within
--- FRAME_PART of the picture's half to a side - no narrower and no wider than FRAME_LEAST and FRAME_MOST degrees (a scope;
--- a picture so wide that its side is no place to look at). FRAME_UNKNOWN: the half (degrees) of a picture nobody measured.
M.FRAMED_AFTER, M.FRAME_PART, M.FRAME_LEAST, M.FRAME_MOST, M.FRAME_UNKNOWN = 10.0, 0.8, 15.0, 45.0, 45.0
function M.looks_on(s, p, ds)
    return p.lens ~= nil and (s.away_for or 0) > 0 and not M.filmed(p, ds)
end
function M.framed(s, p, ds)
    return (s.away_for or 0) >= M.FRAMED_AFTER and M.looks_on(s, p, ds)
end
--- How far to a side of the middle she is still in the picture, degrees. `tan_h`: of the picture's half, across.
function M.frame_half(tan_h)
    local half = tan_h ~= nil and tan_h > 0 and math.deg(math.atan(tan_h)) or M.FRAME_UNKNOWN
    return clamp(half * M.FRAME_PART, M.FRAME_LEAST, M.FRAME_MOST)
end
function M.in_frame(p, x, y)
    local dx, dy = x - p.lens.x, y - p.lens.y
    local d = hypot(dx, dy)
    local a = math.rad(p.lens.yaw)
    return d > 1e-3 and (dx * math.cos(a) + dy * math.sin(a)) / d >= math.cos(math.rad(M.frame_half(p.lens.tan_h)))
end
M.PICTURE_IN, M.PICTURE_NEAR, M.PICTURE_CLEAR, M.PICTURE_HIDES = 35.0, 200.0, 110.0, 70.0
function M.filmed(p, ds)
    return p.lens ~= nil and hypot(p.x - p.lens.x, p.y - p.lens.y) >= M.PICTURE_CLEAR * ds
end
function M.stroll_in_picture(s, p, x, y, ds)
    if not M.filmed(p, ds) then return true end
    local cx, cy = p.lens.x, p.lens.y
    local lx, ly, dx, dy = p.x - cx, p.y - cy, x - cx, y - cy
    local d, l = hypot(dx, dy), hypot(lx, ly)
    local along = (dx * lx + dy * ly) / l
    if not (d >= M.PICTURE_NEAR * ds and along / d >= math.cos(math.rad(M.PICTURE_IN))) then return false end
    if along > l and math.abs(dx * ly - dy * lx) / along < M.PICTURE_HIDES * ds then return false end
    return M.clears_lens(s, p, x, y, ds)
end
--- Whether her straight way to (x, y) keeps clear of a camera that is not his eyes.
function M.clears_lens(s, p, x, y, ds)
    if not M.filmed(p, ds) then return true end
    local cx, cy, sx, sy = p.lens.x, p.lens.y, x - s.x, y - s.y
    local u = clamp(((cx - s.x) * sx + (cy - s.y) * sy) / math.max(sx * sx + sy * sy, 1e-6), 0, 1)
    return hypot(s.x + sx * u - cx, s.y + sy * u - cy) >= math.min(hypot(s.x - cx, s.y - cy), M.PICTURE_CLEAR * ds) - 5
end

--- A place where he sees her, whichever way he looks on: filmed from behind him, or through his own eyes. `stroll`: a
--- stroll is picked (M.looks_on; else M.framed).
function M.in_view(s, p, x, y, ds, stroll)
    return M.stroll_in_picture(s, p, x, y, ds) and (not (stroll and M.looks_on or M.framed)(s, p, ds) or M.in_frame(p, x, y))
end

--- Whether nothing of the level stands between his camera and her at (x, y), her feet at `z`: a building he is in, a car
--- or a rock may cover a place that is inside the picture (Astroneer: he in the shelter, she sat behind it). `sees`: the
--- look along that line (x, y, z of its end), nil where there is none to ask. `up`: her chest there, over her feet. `stroll`: as in M.in_view.
M.CHEST_SITTING, M.CHEST_STANDING = 60.0, 120.0
function M.in_sight(s, p, sees, x, y, z, up, ds, stroll)
    if sees == nil or not (M.filmed(p, ds) or (stroll and M.looks_on or M.framed)(s, p, ds)) then return true end
    return sees(x, y, z + up * M.body(s)) ~= false
end

--- The looks along one line, till one of them is stopped: what a game blocks on differs (Astroneer's shelter let the
--- plain look on the Visibility channel through). First as cheap as before, then the shapes as they are drawn, then the
--- channel the games stop their own cameras on. `look(channel, complex)`: true, stopped; nil, the call failed. Returns
--- whether the line is clear, and the number of the look that stopped it.
M.SIGHT_LOOKS = { { M.TRACE_CHANNEL, false }, { M.TRACE_CHANNEL, true }, { 1, false }, { 1, true } } -- (ETraceTypeQuery 1: Camera)
function M.clear_sight(look)
    for i, l in ipairs(M.SIGHT_LOOKS) do
        if look(l[1], l[2]) then return false, i end
    end
    return true
end

--- Whether a look that was stopped began inside something (then it says nothing of what stands farther on): stopped at the
--- very start of its way, as the flag says too. Not the flag alone: Astroneer sets it on every stop.
function M.starts_inside(hit)
    return hit.bStartPenetrating == true and (type(hit.Time) ~= "number" or hit.Time <= 0.0001)
end

--- Whether she is outside his picture as it is drawn: neither her chest nor her waist (her chest, sitting) is in it. nil:
--- the picture is not known. (x, y): were she there.
function M.off_picture(s, p, x, y)
    if p.lens == nil or p.lens.tan_h == nil or p.lens.tan_v == nil then return nil end
    local cy, sy = math.cos(math.rad(p.lens.yaw)), math.sin(math.rad(p.lens.yaw))
    local cp, sp = math.cos(math.rad(p.lens.pitch)), math.sin(math.rad(p.lens.pitch))
    local dx, dy = (x or s.x) - p.lens.x, (y or s.y) - p.lens.y
    local along, side = dx * cy + dy * sy, dy * cy - dx * sy
    local function shows(tall)
        local dz = s.z + tall * M.body(s) - p.lens.z
        local deep, up = along * cp + dz * sp, dz * cp - along * sp
        return deep > 0 and math.abs(side) <= deep * p.lens.tan_h and math.abs(up) <= deep * p.lens.tan_v
    end
    return not (shows(M.CHEST_STANDING) or shows(M.CHEST_SITTING))
end

--- Whether she is so far to a side that she is to come in: past the middle between where her strolls end and the edge of
--- the picture (at the edge itself a step would send her back and forth), or outside it altogether.
function M.to_come_in(s, p, ds)
    local off = M.off_picture(s, p)
    if off ~= false then return off end
    local half = math.deg(math.atan(p.lens.tan_h))
    local ends = math.min(half, M.filmed(p, ds) and M.PICTURE_IN or M.frame_half(p.lens.tan_h))
    local a = math.deg(math.atan(s.y - p.lens.y, s.x - p.lens.x)) - p.lens.yaw
    return math.abs((a + 540) % 360 - 180) > math.max(ends + 2, (ends + half) / 2)
end

--- For the log: of the time he stood, his view still (FRAMED_AFTER on), how long she was outside his picture
--- (s.off_view of s.watched, seconds), and the longest at once (s.off_most). Behind something is outside too: looked at
--- every COVERED_EVERY seconds.
M.COVERED_EVERY = 0.5
function M.seen_step(s, p, dt)
    local off = s.placed and (s.away_for or 0) >= M.FRAMED_AFTER and M.off_picture(s, p)
    if off == false and p.sees ~= nil then
        s.cover_look = (s.cover_look or 0) - dt
        if s.cover_look <= 0 then
            s.cover_look = M.COVERED_EVERY
            s.covered = p.sees(s.x, s.y, s.z + (s.mode == "rest" and M.CHEST_SITTING or M.CHEST_STANDING) * M.body(s)) == false
        end
        off = s.covered
    else
        s.cover_look, s.covered = nil, nil
    end
    if type(off) ~= "boolean" or (s.away_for or 0) < M.FRAMED_AFTER then s.off_now = 0 return end
    s.watched = (s.watched or 0) + dt
    s.off_now = off and (s.off_now or 0) + dt or 0
    if off then s.off_view, s.off_most = (s.off_view or 0) + dt, math.max(s.off_most or 0, s.off_now) end
end

--- A spot to stroll to: around him, out of his personal space, within roam_radius, more often where he looks (60 %:
--- within 75 degrees of it), at least 1.5 m from where she stands, and never one whose straight way passes inside his
--- personal space (round him, not through him: Unity's capsule slid round his collider, here nothing stands for him).
--- In the picture, when he is filmed from behind (M.stroll_in_picture) or stands looking through his own eyes
--- (M.looks_on): most spots are not, so more are drawn. Through his own eyes any other will do once FRAMED_LOOKS in it were
--- no good, if she stands outside it already: he may look at a wall. And in sight (M.in_sight, of ROAM_LOOKS of them),
--- not under the picture's lower edge (M.off_picture: at a camera behind and over him she stood before it, unseen):
--- with none such she takes the first rather than stand hidden, and stays where he sees her now. A wall on the way is
--- the sweep's (and the stuck rule's: the stroll just ends). `only`: in the picture or nowhere (come_step).
M.ROAM_LOOKS, M.FRAMED_LOOKS = 12, 6
local function pick_roam(s, p, keep, roam_radius, ds, only)
    local nearer = math.max(keep * 1.2, 100 * ds)
    if roam_radius <= nearer then return false end
    local filmed, framed = M.filmed(p, ds), M.looks_on(s, p, ds)
    local seen = framed and M.in_frame(p, s.x, s.y)
    local half = framed and M.frame_half(p.lens.tan_h) or 0
    local looks, hx, hy = 0, nil, nil -- (hx, hy: the first that was fit but for the sight)
    for i = 1, framed and 60 or filmed and 40 or 12 do
        local inside = framed and (only or seen or (looks < M.FRAMED_LOOKS and i <= 40))
        local a = math.rad(inside and p.lens.yaw + range(s, -half, half)
            or p.yaw + (rand01(s) < 0.6 and range(s, -75, 75) or range(s, -180, 180)))
        local r = range(s, nearer, roam_radius)
        local x, y = p.x + math.cos(a) * r, p.y + math.sin(a) * r
        local sx, sy = x - s.x, y - s.y
        if hypot(sx, sy) >= 150 * ds and (not inside or M.in_frame(p, x, y)) then
            local u = clamp(((p.x - s.x) * sx + (p.y - s.y) * sy) / math.max(sx * sx + sy * sy, 1e-6), 0, 1)
            local clear = M.keeps_clear(hypot(s.x + sx * u - p.x, s.y + sy * u - p.y), hypot(s.x - p.x, s.y - p.y), keep, ds)
            if inside then looks = looks + 1 end
            if clear and M.stroll_in_picture(s, p, x, y, ds) then
                if not inside then looks = looks + 1 end
                if (framed and not inside) or not M.off_picture(s, p, x, y) and M.in_sight(s, p, p.sees, x, y, s.ground or s.z, M.CHEST_STANDING, ds, true) then
                    s.roam_x, s.roam_y = x, y
                    looks = -1
                    break
                end
                if hx == nil then hx, hy = x, y end
            end
            if looks >= M.ROAM_LOOKS then break end
        end
    end
    if looks >= 0 then
        if hx == nil or (not M.off_picture(s, p) and M.in_view(s, p, s.x, s.y, ds, true) and M.in_sight(s, p, p.sees, s.x, s.y, s.ground or s.z, M.CHEST_STANDING, ds, true)) then return false end
        s.roam_x, s.roam_y = hx, hy
    end
    s.roam_speed = stroll_pace(s)
    s.roam_left = math.max(10, 1.5 * hypot(s.roam_x - s.x, s.roam_y - s.y) / s.roam_speed + 4)
    return true
end

--- The way into his picture where he himself (or his camera) stands in it: a spot on a ring round him, as far on toward
--- where he looks as her straight way there stays clear of both. False: there is none.
local function way_round(s, p, keep, roam_radius, ds)
    local nearer = math.max(keep * 1.2, 100 * ds)
    if roam_radius <= nearer or p.lens == nil then return false end
    local from, d = math.atan(s.y - p.y, s.x - p.x), hypot(s.x - p.x, s.y - p.y)
    local on = (math.rad(p.lens.yaw) - from + math.pi) % TAU - math.pi
    local side = on < 0 and -1 or 1
    for step = 120, 40, -20 do
        for _, way in ipairs({ side, -side }) do
            local whole = way == side and math.abs(on) or TAU - math.abs(on)
            for _, far in ipairs({ clamp(d, nearer, roam_radius), (nearer + roam_radius) / 2, roam_radius }) do
                local a = from + way * math.rad(step)
                local x, y = p.x + math.cos(a) * far, p.y + math.sin(a) * far
                local sx, sy = x - s.x, y - s.y
                local u = clamp(((p.x - s.x) * sx + (p.y - s.y) * sy) / math.max(sx * sx + sy * sy, 1e-6), 0, 1)
                if math.rad(step) < whole and M.keeps_clear(hypot(s.x + sx * u - p.x, s.y + sy * u - p.y), d, keep, ds)
                    and M.clears_lens(s, p, x, y, ds) then
                    s.roam_x, s.roam_y, s.roam_speed = x, y, stroll_pace(s)
                    s.roam_left = math.max(10, 1.5 * hypot(sx, sy) / s.roam_speed + 4)
                    return true
                end
            end
        end
    end
    return false
end

--- The speed (cm/s) she slows into a stop `left` cm on at: ARRIVE's, begun her gait's own lag (SPEED_TAU) earlier -
--- from the plain law she still walked ~70 cm/s where a stroll ended and ran 30-50 cm past it.
local function arrive_speed(s, left, big)
    return math.sqrt(2 * M.ARRIVE * (big or 1) * math.max(0, left - s.v * M.SPEED_TAU))
end

--- Her GAIT toward the velocity she wants (wx, wy, cm/s): her heading (s.heading) turns at most LATERAL / speed
--- (TURN_MAX from a stand), she slows into a sharp turn, and her speed (s.v) changes at most ACCEL + ACCEL_PER * the
--- speed she is after (ACCEL_TOP at most) up and BRAKE down, the change (s.acc) coming in at JERK_UP / JERK_DOWN, never
--- past the speed she wants. `big` (1 when nil): her size as M.follow's distances take it - a person that much bigger
--- covers that many more cm in the same time, so every cm/s^2 and cm/s^3 here is times it, her turn rate the same.
--- Unscaled, beside a big player (Astroneer, 2.26) she braked 2 s and ran on 9 m the old way when he turned round,
--- then took 3.5 s back up to his 8.4 m/s walk: 30 m behind in 4 s, put near him five times in eight minutes.
function M.gait(s, wx, wy, dt, big)
    big = big or 1
    local want, sp_want = hypot(wx, wy), 0
    if s.v < 5 and want <= M.SET_OFF then s.heading = math.rad(s.yaw) end -- standing: she sets off the way she faces
    if want > 0.1 then
        local err = (math.atan(wy, wx) - s.heading + math.pi) % TAU - math.pi
        local rate = math.min(M.TURN_MAX, M.LATERAL * big / math.max(s.v, 0.1)) * dt
        local turn = clamp(err, -rate, rate)
        s.heading = (s.heading + turn + math.pi) % TAU - math.pi
        sp_want = want * clamp(math.cos(err - turn), 0, 1)
    end
    local a_want = clamp((sp_want - s.v) / M.SPEED_TAU, -M.BRAKE * big,
        math.min(M.ACCEL_TOP * big, M.ACCEL * big + M.ACCEL_PER * sp_want))
    s.acc = s.acc + clamp(a_want - s.acc, -M.JERK_DOWN * big * dt, M.JERK_UP * big * dt)
    local sp = s.v + s.acc * dt
    -- never past the speed she wants on her way to it (the ramp's own lag)
    if (s.acc > 0 and s.v <= sp_want and sp > sp_want) or (s.acc < 0 and s.v >= sp_want and sp < sp_want) then sp, s.acc = sp_want, 0 end
    if sp <= 0 or (sp_want == 0 and sp < M.STOP_SNAP) then sp, s.acc = 0, math.max(s.acc, 0) end
    s.v = sp
end

--- One step of a HALT, her speed `v` and its change `acc` in, both out: it comes down at BRAKE, that brake coming in at
--- JERK_DOWN, her heading kept, to a stand - 0.4 m in half a second from a walk. Not M.gait wanting to stand: below
--- BRAKE x SPEED_TAU its stop is a tail that creeps on, her feet sliding.
function M.halt_step(v, acc, dt, big)
    acc = math.min(acc, 0)
    acc = acc + clamp(-M.BRAKE * big - acc, -M.JERK_DOWN * big * dt, 0)
    v = v + acc * dt
    if v < M.STOP_SNAP then return 0, 0 end
    return v, acc
end

--- How far a halt takes her from `v` with `acc` already in (frames of 1/60 s), cm.
function M.halt_distance(v, acc, big)
    local d = 0
    for _ = 1, 600 do
        if v <= 0 then break end
        v, acc = M.halt_step(v, acc, 1 / 60, big)
        d = d + v / 60
    end
    return d
end

--- Her line (vx, vy) and his personal space, he at (tx, ty) from her: how fast she closes on it, and the room left along
--- her line. Passing by outside it, or going away: closing 0.
function M.line_ahead(tx, ty, vx, vy, keep)
    local d, v = hypot(tx, ty), hypot(vx, vy)
    local room = d - keep
    if v <= 0.01 or d <= 0.01 then return 0, room end
    local along = (tx * vx + ty * vy) / v
    if along <= 0 then return 0, room end
    if room <= 0 then return v * along / d, room end
    local miss2 = d * d - along * along
    if miss2 >= keep * keep then return 0, room end
    return v, along - math.sqrt(keep * keep - miss2)
end

--- The fastest she nears him `room` cm outside his personal space, he going her way at `his`: should he stand, she sees
--- it a sample late and still stops at its edge.
function M.nearing_top(room, his, v, big)
    if room <= 0 then return math.max(0, his) end
    local lo, hi = 0, 1400 * big
    if M.halt_distance(hi, 0, big) + hi * M.SAMPLE_EVERY > room then
        for _ = 1, 14 do
            local mid = 0.5 * (lo + hi)
            if M.halt_distance(mid, 0, big) + mid * M.SAMPLE_EVERY <= room then lo = mid else hi = mid end
        end
        hi = lo
    end
    if his <= 0 or hi <= his then return hi end
    local left = room - M.halt_distance(his, 0, big) - his * M.SAMPLE_EVERY - math.max(0, v - his) * M.SPEED_TAU
    return math.min(hi, his + math.sqrt(2 * M.ARRIVE * big * math.max(0, left)))
end

--- One step of a halt nearing him: M.halt_step, or, where that would carry her more than `give` into his personal space,
--- a harder brake at once - never a stop dead in one frame.
function M.halt_short(v, acc, closing, room, give, dt, big)
    if closing > 0 and v > 0 then
        local along, reach = math.min(1, closing / v), room + give
        if M.halt_distance(v, acc, big) * along > reach then
            acc = -clamp(closing * closing / (2 * math.max(reach, 5)) / along, M.BRAKE * big, M.HARD_BRAKE * big)
            v = v + acc * dt
            if v < M.STOP_SNAP then return 0, 0 end
            return v, acc
        end
    end
    return M.halt_step(v, acc, dt, big)
end

--- Put her near him (the first time, or a teleport's puff in): on the ground there (traced at once), facing him.
--- Fix #3: never inside geometry - every candidate swept from HIM (sweep_place), in order: in front of him at the
--- side she was on (APPEAR_AHEAD, APPEAR_SIDE); its mirror, in front at his other side; his right side; his left side;
--- directly behind him. The three last are as far from him as the first two (out of his personal space: put at the old
--- spot's near_player + M.SWEEP_RADIUS, 124 cm, she stood inside 0.9 x KEEP, where no stroll may start, until he
--- walked off), and never nearer than near_player + M.SWEEP_RADIUS (an unblocked sweep_place lands a candidate exactly
--- where it was aimed, and the very next frame could nudge her inside near_player). If EVERY swept candidate falls
--- short of near_player (review finding, round 2: the old code then fell back to his EXACT position - inside his own
--- capsule, or inside the camera in a tight first-person room), the best PARTIAL result among the five - whichever
--- reached the most free distance - never his exact (p.x, p.y); under 1 cm free
--- (indistinguishable from his position), offset by exactly 1 cm along that candidate's own direction (round 3: never
--- "stay put" either - in a tight room that froze her for the whole session). Fix B: a placement that moved her less
--- than 1 cm counts no teleport (it was no rescue); her walk's bookkeeping starts over all the same - she did vanish
--- in a puff, and a stuck rule re-armed at once would puff her again every VANISH.
local function put(s, p, now, ground, sweep, ds)
    local yr = math.rad(p.yaw)
    local fx, fy = math.cos(yr), math.sin(yr)
    local rx, ry = -fy, fx -- UE: +Y is to the right of +X
    local near_player = M.NEAR_PLAYER * ds
    local wide = s.wide_open or 1 -- (a big one farther off; a wall there, and the sweep stops her before it)
    local beside = math.max(near_player + M.SWEEP_RADIUS, hypot(M.APPEAR_AHEAD, M.APPEAR_SIDE) * ds * wide)
    local ax, ay = appear_spot(s, p, ds * wide, 1)
    local bx, by = appear_spot(s, p, ds * wide, -1)
    local candidates = {
        { ax, ay },                                   -- in front of him at the side she was on
        { bx, by },                                   -- the mirror: in front of him at his other side
        { p.x + rx * beside, p.y + ry * beside },     -- his right side
        { p.x - rx * beside, p.y - ry * beside },     -- his left side
        { p.x - fx * beside, p.y - fy * beside },     -- directly behind him
    }
    local px2, py2, ok = nil, nil, false
    -- the sweeps are cast at her height: his, before any is cast. From a floor below him (she came up a hill after him)
    -- they ran through the ground he stands on, every way was blocked, and she was put in his own spot
    local x0, y0, z0 = s.x, s.y, s.z
    s.z = p.z
    local best_x, best_y, best_free, best_ux, best_uy = nil, nil, -1, nil, nil
    for _, c in ipairs(candidates) do
        local x, y, cok, free = sweep_place(p.x, p.y, c[1], c[2], sweep, near_player)
        if free > best_free then
            best_x, best_y, best_free = x, y, free
            local cdx, cdy = c[1] - p.x, c[2] - p.y
            local cdist = hypot(cdx, cdy)
            if cdist > 1e-3 then best_ux, best_uy = cdx / cdist, cdy / cdist end
        end
        if cok then
            px2, py2, ok = x, y, true
            break
        end
    end
    if not ok then
        if best_free < 1.0 and best_ux ~= nil then best_x, best_y = p.x + best_ux * 1.0, p.y + best_uy * 1.0 end
        px2, py2 = best_x, best_y
    end
    s.x, s.y, s.z = px2, py2, p.z
    if s.trace then s.trace.z = nil end
    M.update_ground(s, p, now, ground, true)
    M.stand_at(s, p, px2, py2, s.ground or p.z, x0, y0, z0)
    s.puffs_in, s.done_left = s.puffs_in + 1, M.PUFF_DONE -- her puff in, where she is put
end

--- Her state where she is put (from x0, y0, z0): standing at (x, y, z), facing him, her way there no walk.
function M.stand_at(s, p, x, y, z, x0, y0, z0)
    local again = s.placed
    s.x, s.y, s.z, s.placed = x, y, z, true
    if hypot(p.x - s.x, p.y - s.y) > 1e-3 then s.yaw = math.deg(math.atan(p.y - s.y, p.x - s.x)) end
    if again and math.sqrt((s.x - x0) ^ 2 + (s.y - y0) ^ 2 + (s.z - z0) ^ 2) >= 1.0 then -- a floor apart moves her in z alone
        s.teleports = s.teleports + 1
        if s.tele_stuck then s.stuck_teleports = (s.stuck_teleports or 0) + 1 end
    end
    s.tele_stuck = false
    s.look_x, s.look_y = p.x, p.y
    begin_idle(s, false)
    s.vx, s.vy, s.speed, s.v, s.acc, s.heading = 0, 0, 0, 0, 0, math.rad(s.yaw)
    s.vanish_left = 0
    s.has_sample = false
    s.stuck_time, s.stuck_giveup, s.stuck_best, s.stuck_blocked_seen, s.stuck_mode = 0, 0, 1e9, false, nil
    s.slide_side, s.slide_dir_x, s.slide_dir_y, s.collide_blocked = nil, nil, nil, false
end

--- Where her star comes back to a body (p.gather: {n, its number; go, not too old to act on; x, y, z}, her engine's word for
--- where the star flies - a point in the air). While he runs she is a star near him and her unseen body runs behind; when
--- he slows the star flew to that body, back past him. Now her body is put on the star's side of him first.
--- How much worse than the star's own side a spot is, the least taken: the farther round the more (past 1.5 m from the
--- star its landing is seen as one more flight), a floor not level with him as two steps round (a table, a sofa), the edge
--- of a drop worse than anything. The same numbers as in the Unity games (GatherLaw.Cost).
function M.gather_cost(side, firm, level) return math.abs(side) / 20 + (level and 0 or 2) + (firm and 0 or 100) end

--- How far from him she is put, his star `flies` from him: there, but out of his personal space, and no farther than she
--- would set off after him from.
function M.gather_distance(flies, keep, start) return math.max(keep, math.min(flies, start)) end

--- The spot `distance` from him toward (ux, uy), or one of `sides` round from it, where she can stand: no wall on the way
--- from him, a floor near his feet's height. Returns x, y, z, or nil. Her height is his by now (the sweeps are cast at
--- hers). ground nil: no floor can be looked for, his height is hers.
local function gather_spot(p, ux, uy, distance, sides, ground, sweep, big)
    local best, x, y, z = math.huge, nil, nil, nil
    local room, step = M.EDGE_ROOM * big, M.EDGE_STEP * big
    for _, side in ipairs(sides) do
        if M.gather_cost(side, true, true) >= best then break end -- no better one farther round
        local a = math.rad(side)
        local dx, dy = ux * math.cos(a) - uy * math.sin(a), ux * math.sin(a) + uy * math.cos(a)
        local cx, cy = p.x + dx * distance, p.y + dy * distance
        if not (sweep and sweep(p.x, p.y, cx, cy)) then
            local floor, firm = p.z, true
            if ground then
                floor = ground(cx, cy, p.z + 150 * big, p.z - 150 * big)
                for k = 0, 3 do
                    if floor == nil or not firm then break end
                    local q = a + k * math.pi / 2
                    local ex, ey = cx + (ux * math.cos(q) - uy * math.sin(q)) * room, cy + (ux * math.sin(q) + uy * math.cos(q)) * room
                    firm = ground(ex, ey, floor + step, floor - step) ~= nil
                end
            end
            if floor ~= nil and math.abs(floor - p.z) < M.GATHER_OFF * big then
                local cost = M.gather_cost(side, firm, math.abs(floor - p.z) <= M.GATHER_LEVEL * big)
                if cost < best then best, x, y, z = cost, cx, cy, floor end
            end
        end
    end
    return x, y, z
end

--- Puts her where her star gathers, or, with no room there, elsewhere round him: a cut (M.cut_line), no puff. False, and
--- she is left where she is, when there is no floor for her anywhere round him: the star lands at her body as it did.
local function gather_put(s, p, now, ground, sweep, ds)
    local at, big = p.gather, math.max(1, ds)
    local x0, y0, z0 = s.x, s.y, s.z
    local dx, dy = at.x - p.x, at.y - p.y
    local flies = hypot(dx, dy)
    local said = string.format("her star gathers %.1f m from him: ", flies * 0.01)
    -- right over him it has no side: hers then
    local off, side_of_star = flies, flies > 10
    if not side_of_star then dx, dy = x0 - p.x, y0 - p.y; off = hypot(dx, dy) end
    if off < 1 then dx, dy, off = 1, 0, 1 end
    -- a game whose floors no trace has found yet, wherever she went: she stands at his height, as she walks there. (None
    -- under him now is no such game: he stands on the edge of a drop, his middle past it.)
    local floors = ground
    if s.trace == nil or s.trace.hit_at == nil then floors = nil end
    local wide = s.wide_open or 1
    local distance = M.gather_distance(flies, M.KEEP * ds * wide, M.FOLLOW_START * ds * wide)
    local x, y, z
    s.z = p.z
    for _, sides in ipairs({ M.GATHER_SIDES, M.GATHER_ROUND }) do
        x, y, z = gather_spot(p, dx / off, dy / off, distance, sides, floors, sweep, big)
        if x == nil and wide > 1 then x, y, z = gather_spot(p, dx / off, dy / off, distance / wide, sides, floors, sweep, big) end
        if x == nil and big > 1 then x, y, z = gather_spot(p, dx / off, dy / off, distance / wide / big, sides, floors, sweep, big) end
        if x ~= nil then break end
        side_of_star = false
    end
    s.z = z0
    if x == nil then
        s.put_said = said .. "nowhere to stand round him, she stays where she is"
        return false
    end
    if s.mode == "rest" and s.rest_phase == "down" then s.rest_said = (s.rest_said or "") .. "T rest_end\n" end
    local vanishing, sampled = s.vanish_left > 0, s.has_sample
    M.stand_at(s, p, x, y, z, x0, y0, z0)
    s.has_sample = sampled -- he went on as he did: his pace is known when she is whole
    s.ground, s.trace = z, s.trace or {}
    if floors then s.trace.z, s.trace.hit_at, s.trace.at, s.trace.x, s.trace.y = z, now, now, x, y end
    s.airborne, s.trail_to, s.behind_for, s.from_rest = false, nil, 0, nil
    s.fly_px, s.fly_py, s.fly_pz = p.x, p.y, p.z
    s.cuts, s.gather_left = (s.cuts or 0) + 1, M.GATHER_HOLD
    if vanishing then s.puffs_in, s.done_left = s.puffs_in + 1, M.PUFF_DONE end -- her puff's first half was out: the other
    s.put_said = string.format("%sher body put %s, %.1f m from him, %.1f m from under the star (it was %.1f m from him)", said,
        side_of_star and "on its side" or "elsewhere round him (no room on its side)", hypot(s.x - p.x, s.y - p.y) * 0.01,
        hypot(s.x - at.x, s.y - at.y) * 0.01, hypot(x0 - p.x, y0 - p.y) * 0.01)
    return true
end

--- The line before her placement that says she was put there, not walked: "D\n", or "". `seen`: the glue's memory.
function M.cut_line(s, seen)
    if (s.cuts or 0) == (seen.cuts or 0) then return "" end
    seen.cuts = s.cuts
    return "D\n"
end

--- What the add-on's small file (the S line) says: {n, go, x, y, z} in UE cm, or nil: she gathers nowhere. `text`: the whole
--- record, "<n> <state> <x> <y> <z> <n>" with x, y, z in glTF metres.
function M.gather_of(text)
    local n, state, x, y, z, again = (text or ""):match("^(%d+) (%d) (%S+) (%S+) (%S+) (%d+)%s")
    if n == nil or n ~= again or n == "0" or state == "0" then return nil end
    x, y, z = tonumber(x), tonumber(y), tonumber(z)
    if x == nil or y == nil or z == nil then return nil end
    return { n = tonumber(n), go = state == "1", x = x * 100, y = z * 100, z = y * 100 }
end

--- His trail: a crumb {x, y, its number} at his feet each TRAIL_STEP he walks. A jump of his (a load, a ladder's top,
--- a lift) is no way she can go: the trail starts over there.
function M.trail_note(s, p, ds)
    local t = s.trail
    local function crumb()
        s.trail_count = (s.trail_count or 0) + 1
        return { p.x, p.y, s.trail_count }
    end
    if t == nil or #t == 0 then s.trail = { crumb() } return end
    local last = t[#t]
    local d = hypot(p.x - last[1], p.y - last[2])
    if d > 500 * ds then
        s.trail, s.trail_to = { crumb() }, nil
    elseif d >= M.TRAIL_STEP * ds then
        t[#t + 1] = crumb()
        if #t > M.TRAIL_MAX then table.remove(t, 1) end
    end
end

--- The way his trail leads from her to him when no straight one does: s.trail_to = {x, y, left}, the newest crumb she
--- can walk straight to and how far it is by it to him; nil when she can walk straight to him, or to none of them.
--- Looked for every TRAIL_EVERY, and at once when she is at the crumb she went for.
function M.trail_look(s, p, sweep, now)
    local to = s.trail_to
    if to ~= nil and hypot(to[1] - s.x, to[2] - s.y) <= M.TRAIL_THERE then
        -- there: what of his way is behind her is done with. Where he then went on as she cannot (he climbed over, he
        -- jumped down) no newer crumb is in reach, and she tries as she does without a trail - not back and forth here
        s.trail_at = nil
        for k = 1, #s.trail do
            if s.trail[k] == to.crumb then
                for _ = 1, k do table.remove(s.trail, 1) end
                break
            end
        end
    end
    if s.trail_at ~= nil and now - s.trail_at < M.TRAIL_EVERY then return to end
    s.trail_at, s.trail_to = now, nil
    local slim, t = M.SWEEP_RADIUS * M.TRAIL_BODY, s.trail
    if #t == 0 or not sweep(s.x, s.y, p.x, p.y, slim) then return nil end
    -- newest first, a stride apart, then the crumbs between the one found and the newer one that was not
    local n, looks = #t, 1
    local stride = math.max(1, math.ceil(n / (M.TRAIL_LOOKS - 4)))
    local function clear(i)
        looks = looks + 1
        return not sweep(s.x, s.y, t[i][1], t[i][2], slim)
    end
    local found, i = nil, n
    while i >= 1 and looks < M.TRAIL_LOOKS do
        if hypot(t[i][1] - s.x, t[i][2] - s.y) > M.TRAIL_THERE and clear(i) then found = i break end
        i = i - stride
    end
    if found == nil then
        -- she stands on his trail itself, the crumbs a stride apart all out of sight: the next ones along from her nearest
        local near, best = nil, 1e18
        for k = 1, n do
            local d = hypot(t[k][1] - s.x, t[k][2] - s.y)
            if d < best then near, best = k, d end
        end
        for k = math.min(n, near + 2), math.max(1, near), -1 do
            if hypot(t[k][1] - s.x, t[k][2] - s.y) > M.TRAIL_THERE and clear(k) then found = k break end
        end
    else
        local lo, hi = found, math.min(n, found + stride)
        while hi - lo > 1 and looks < M.TRAIL_LOOKS + 3 do
            local mid = (lo + hi) // 2
            if clear(mid) then lo = mid else hi = mid end
        end
        found = lo
    end
    if to ~= nil and (found == nil or t[found][3] < to.crumb[3]) then
        -- the look, a stride at a time, passed over the crumb she is on her way to: not back to an older one for that
        for k = n, 1, -1 do
            if t[k] == to.crumb then
                if hypot(t[k][1] - s.x, t[k][2] - s.y) > M.TRAIL_THERE and clear(k) then found = k end
                break
            end
        end
    end
    if found == nil then return nil end
    local left = hypot(t[found][1] - s.x, t[found][2] - s.y)
    for k = found, n - 1 do left = left + hypot(t[k + 1][1] - t[k][1], t[k + 1][2] - t[k][2]) end
    left = left + hypot(p.x - t[n][1], p.y - t[n][2])
    s.trail_to = { t[found][1], t[found][2], left, crumb = t[found] }
    return s.trail_to
end

--- Room to sit at (x, y), facing yaw: the floor goes on under her legs and to her sides, about as high (not the lid of a
--- box she strolled onto, not a kerb's edge), and nothing stands where her legs and her elbows go.
function M.sit_room(s, sweep, ground, x, y, z, yaw)
    local k = math.max(1, M.body(s))
    local fx, fy = math.cos(math.rad(yaw)), math.sin(math.rad(yaw))
    if ground ~= nil then
        for _, o in ipairs(M.SIT_FLOOR) do
            local on, side = o[1] * k, o[2] * k
            local g = ground(x + fx * on - fy * side, y + fy * on + fx * side, z + 60 * k, z - 60 * k)
            if g == nil or math.abs(g - z) > 4 * k + 0.2 * hypot(on, side) then return false end
        end
    end
    if sweep ~= nil then
        for _, h in ipairs({ 40, 72 }) do
            if sweep(x, y, x + fx * 60 * k, y + fy * 60 * k, 12 * k, h * k)
                or sweep(x, y, x - fy * 25 * k, y + fx * 25 * k, 12 * k, h * k)
                or sweep(x, y, x + fy * 25 * k, y - fx * 25 * k, 12 * k, h * k) then
                return false
            end
        end
    end
    return true
end

--- Room to lie down at (x, y, z), her feet there: she lies across the way she faced (`yaw`), on her back.
function M.lie_room(s, sweep, ground, x, y, z, yaw)
    if not M.sit_room(s, sweep, ground, x, y, z, yaw) then return false end
    local k = math.max(1, M.body(s))
    local fx, fy = math.cos(math.rad(yaw)), math.sin(math.rad(yaw))
    for side = -1, 1, 2 do
        local dx, dy = -fy * side * M.LIE_ROOM * k, fx * side * M.LIE_ROOM * k
        if ground ~= nil then
            for half = 0.5, 1, 0.5 do
                local g = ground(x + dx * half, y + dy * half, z + 60 * k, z - 60 * k)
                if g == nil or math.abs(g - z) > 6 * k then return false end
            end
        end
        if sweep ~= nil and sweep(x, y, x + dx, y + dy, 15 * k, 30 * k) then return false end
    end
    return true
end

--- How far from a lens `up` cm over her ground, looking `pitch` degrees up (down: negative), she stands to be seen by
--- it, or nil: there is no place before it. `near` (LENS_OFF when nil): no nearer than this. `half`: degrees from the middle
--- of its picture to the lower edge, nil: not known. (RestLaw.LensAway of astra-bepinex.)
function M.lens_away(up, pitch, k, half, near)
    if not (math.abs(pitch) <= M.LENS_TILT) or not (k > 0) then return nil end
    near = near or M.LENS_OFF
    up = up / k
    if not (up + math.tan(math.rad(pitch)) * M.LENS_OFF >= M.LENS_LOW) then return nil end
    local sees, under = math.tan(math.rad(M.LENS_SEES - pitch)), up - M.CROWN
    if half ~= nil and half > 0 then
        -- (a lens looking up may have its lower edge over the level: its slope is below 0 then)
        local function edge(inside) return math.tan(math.rad(math.min(half - inside - pitch, 80))) end
        local function shows(tall, inside, at) return up - tall <= at * edge(inside) end
        local most = math.sqrt(math.max(0, M.KNOCKS ^ 2 - (up - M.SHOULDER) ^ 2))
        local off = sees > 0 and math.max(near, under / sees) or near
        -- farther shows more of her only under a lower edge that goes down
        if edge(0) > 0 and (off > math.max(near, M.LENS_FAR) or not shows(M.LENS_FACE, 0, off)) then off = math.max(off, (up - M.LENS_FACE) / edge(0)) end
        off = math.min(off, most)
        return off >= M.LENS_OFF and shows(M.LENS_EYES, M.EYES_IN, off) and off * k or nil
    end
    if under <= sees * near then return near * k end
    return under <= sees * M.LENS_FAR and under / sees * k or nil
end

--- The place before his lens, facing it, when there is one: her ground there, she in its picture, and a straight
--- way there that does not go through him. {x, y, yaw, token} or nil. p.lens: {x, y, z, yaw, pitch} in her frame.
function M.find_lens(s, p, sweep, ground)
    -- as near as she fits: she knocks at the glass, not at the air before it
    for near = M.LENS_OFF, M.LENS_FAR, M.LENS_STEP do
        local to = M.lens_place(s, p, sweep, ground, near)
        if to ~= nil then return to end
    end
    return nil
end
function M.lens_place(s, p, sweep, ground, near)
    local lens = p.lens
    if lens == nil then return nil end
    local half = lens.tan_v ~= nil and math.deg(math.atan(lens.tan_v)) * M.LENS_PART or nil
    local k = M.body(s)
    local z = s.ground or s.z
    local away = M.lens_away(lens.z - z, lens.pitch, k, half, near)
    if away == nil then return nil end
    local x, y = lens.x + math.cos(math.rad(lens.yaw)) * away, lens.y + math.sin(math.rad(lens.yaw)) * away
    if ground ~= nil then
        local g = ground(x, y, z + 60, z - 60)
        if g == nil or math.abs(g - z) > 30 * k then return nil end
        z = g
    end
    -- the ground there may be a step from where she is now: the lens is as high as it is over THAT ground
    local on_it = M.lens_away(lens.z - z, lens.pitch, k, half, near)
    if on_it == nil then return nil end
    if ground ~= nil and math.abs(on_it - away) > 1 then
        away = on_it
        x, y = lens.x + math.cos(math.rad(lens.yaw)) * away, lens.y + math.sin(math.rad(lens.yaw)) * away
        local from = s.ground or s.z
        local g = ground(x, y, from + 60, from - 60)
        if g == nil or math.abs(g - from) > 30 * k then return nil end
        z = g
        local again = M.lens_away(lens.z - z, lens.pitch, k, half, near)
        if again == nil or math.abs(again - away) > 5 * k then return nil end -- (no even ground between the two: not here)
    end
    -- out of his body, and no nearer it on the way than where she sets off or ends
    if not p.from_camera then
        local sx, sy = x - s.x, y - s.y
        local u = clamp(((p.x - s.x) * sx + (p.y - s.y) * sy) / math.max(sx * sx + sy * sy, 1e-6), 0, 1)
        local there = hypot(x - p.x, y - p.y)
        if there < 25 * k or hypot(s.x + sx * u - p.x, s.y + sy * u - p.y) < math.min(there, hypot(s.x - p.x, s.y - p.y)) - 10 then
            return nil
        end
    end
    if sweep ~= nil and (sweep(s.x, s.y, x, y, M.SWEEP_RADIUS * 0.9) or sweep(x, y, lens.x, lens.y, 5 * k, 120 * k)) then return nil end
    return { x = x, y = y, yaw = lens.yaw + 180, token = "rest_camera" }
end

--- A wall near her to rest at: {x, y (where her feet go), yaw (her back to it), tall (she can lean on it standing)}, or
--- nil. Felt with a ball at the heights her back meets it: flat across her shoulders, no shelf or railing, ground of her
--- own height before it, a straight walk to it that keeps out of his personal space. Any of the first few fit ones, a
--- near one more often. In the picture, as a stroll's end (M.in_view; `ds`: his size): a rest he does not see is
--- a minute and a half without her.
function M.find_wall(s, p, sweep, ground, keep, far, ds, sees)
    if sweep == nil then return nil end
    local k = math.max(1, M.body(s))
    local r, look = M.WALL_BALL, M.WALL_LOOK * k
    local function feel(x, y, ux, uy, len, h) -- how far the wall is along (ux, uy), or nil
        local hit, t = sweep(x, y, x + ux * len, y + uy * len, r, h * k)
        if hit and t ~= nil and t > 0 then return t * len + r end
        return nil
    end
    local seen, turn = {}, range(s, 0, TAU)
    for i = 1, 24 do
        local a = turn + i * TAU / 24
        local ux, uy = math.cos(a), math.sin(a)
        local d = feel(s.x, s.y, ux, uy, look, 80)
        if d ~= nil then seen[#seen + 1] = { d, ux, uy } end
    end
    -- each in an order drawn for it, the near ones mostly first; the first fit one is taken
    for _, v in ipairs(seen) do v[4] = -math.log(math.max(rand01(s), 1e-9)) * (200 + v[1]) end
    table.sort(seen, function(a, b) return a[4] < b[4] end)
    for i = 1, math.min(12, #seen) do
        local d, ux, uy = seen[i][1], seen[i][2], seen[i][3]
        local stand, half = 80 * k, 20 * k
        -- which way it faces: felt to both sides
        local bx, by = s.x + ux * (d - stand), s.y + uy * (d - stand)
        local d1 = feel(bx - uy * half, by + ux * half, ux, uy, stand * 2, 80)
        local d2 = feel(bx + uy * half, by - ux * half, ux, uy, stand * 2, 80)
        if d1 ~= nil and d2 ~= nil then
            local slope = math.atan(d2 - d1, 2 * half)
            if math.abs(slope) < math.rad(50) then
                -- into the wall, square to it
                local c, sn = math.cos(slope), math.sin(slope)
                local ix, iy = ux * c - uy * sn, ux * sn + uy * c
                local mid = (d1 + d2) / 2 + r / c - r -- (the ball met it before its middle did, the more so aslant)
                local wx, wy = bx + ux * mid, by + uy * mid
                local ox, oy = wx - ix * stand, wy - iy * stand
                local function flat(h)
                    for side = -1, 1 do
                        local f = feel(ox - iy * half * side, oy + ix * half * side, ix, iy, stand + 40 * k, h)
                        if f == nil or math.abs(f - stand) > M.WALL_FLAT * k then return false end
                    end
                    return true
                end
                local x, y = wx - ix * M.WALL_BACK * k, wy - iy * M.WALL_BACK * k
                local seen_there = M.in_view(s, p, x, y, ds or 1)
                local sx, sy = x - s.x, y - s.y
                local u = clamp(((p.x - s.x) * sx + (p.y - s.y) * sy) / math.max(sx * sx + sy * sy, 1e-6), 0, 1)
                local apart = hypot(s.x + sx * u - p.x, s.y + sy * u - p.y)
                local z = s.ground or s.z
                local floor = seen_there and (ground == nil and z or ground(x, y, z + 60 * k, z - 60 * k)) or nil
                if seen_there and hypot(x - p.x, y - p.y) <= far and M.keeps_clear(apart, hypot(s.x - p.x, s.y - p.y), keep, M.his_scale(p))
                    and floor ~= nil and math.abs(floor - z) <= 12 * k and flat(35) and flat(80)
                    and M.sit_room(s, sweep, ground, x, y, floor, math.deg(math.atan(-iy, -ix)))
                    and not sweep(s.x, s.y, x, y, M.SWEEP_RADIUS * 0.9)
                    and M.in_sight(s, p, sees, x, y, floor, M.CHEST_SITTING, ds or 1) then
                    return { x = x, y = y, yaw = math.deg(math.atan(-iy, -ix)), tall = flat(125) }
                end
            end
        end
    end
    return nil
end

--- Open floor to sit on, half turned to him, whichever way there is room for her legs: where she stands, else a spot
--- near him she walks straight to; in the picture, as a stroll's end (`ds`: his size), so more spots are drawn, untraced.
--- `lying`: room to lie there. {x, y, yaw, token} or nil.
function M.find_floor(s, p, sweep, ground, keep, roam_radius, lying, ds, sees)
    local room, token = lying and M.lie_room or M.sit_room, lying and "rest_lie" or "rest_floor"
    local apart, nearer = hypot(s.x - p.x, s.y - p.y), math.max(keep * 1.2, 100)
    local framed = M.framed(s, p, ds or 1)
    for i = 0, M.FLOOR_LOOKS do
        local x, y = s.x, s.y
        local seen_there = M.in_view(s, p, x, y, ds or 1)
        if i > 0 then
            for _ = 1, 12 do
                local a, r = range(s, 0, TAU), range(s, nearer, math.max(nearer + 100, roam_radius))
                if framed then a = math.rad(p.lens.yaw + (a / TAU * 2 - 1) * M.frame_half(p.lens.tan_h)) end
                x, y = p.x + math.cos(a) * r, p.y + math.sin(a) * r
                seen_there = M.in_view(s, p, x, y, ds or 1)
                if seen_there then break end
            end
        end
        local z = s.ground or s.z
        -- on the ground itself: she stands a little off it on a slope or a rug
        if ground ~= nil and seen_there then z = ground(x, y, z + 60, z - 60) end
        local ok = seen_there and z ~= nil
        if ok and i > 0 then
            local sx, sy = x - s.x, y - s.y
            local u = clamp(((p.x - s.x) * sx + (p.y - s.y) * sy) / math.max(sx * sx + sy * sy, 1e-6), 0, 1)
            ok = M.keeps_clear(hypot(s.x + sx * u - p.x, s.y + sy * u - p.y), apart, keep, M.his_scale(p))
                and not (sweep ~= nil and sweep(s.x, s.y, x, y, M.SWEEP_RADIUS * 0.9))
        end
        if ok and M.in_sight(s, p, sees, x, y, z, M.CHEST_SITTING, ds or 1) then
            local to_him = math.deg(math.atan(p.y - y, p.x - x))
            local turn = range(s, 25, 55) * (rand01(s) < 0.5 and -1 or 1)
            for _, more in ipairs({ 1, -1, 2.2, -2.2 }) do
                if room(s, sweep, ground, x, y, z, to_him + turn * more) then
                    return { x = x, y = y, yaw = to_him + turn * more, token = token }
                end
            end
        end
    end
    return nil
end

--- She is seated (or leaning): the token her set answers.
local function rest_down(s, token)
    s.mode, s.rest_phase = "rest", "down"
    s.rest_said = (s.rest_said or "") .. "T " .. token .. "\n"
    s.rest_token = token
    if token == "rest_camera" then
        s.rest_left = M.VISIT_SECONDS
    else
        s.rest_left, s.rest_again = range(s, M.REST_MIN, M.REST_MAX), M.REST_EVERY
    end
    s.vx, s.vy, s.speed, s.v, s.acc, s.turning = 0, 0, 0, 0, 0, false
end

--- She walks to a place to rest at and rests there (rest_step, once she is at it).
local function go_rest(s, to)
    s.rest_to = to
    s.mode, s.roam_x, s.roam_y, s.roam_speed = "roam", to.x, to.y, stroll_pace(s)
    s.roam_left = hypot(to.x - s.x, to.y - s.y) / s.roam_speed + 4
end

--- Does her engine take the rests? The add-on holds a pipe of this name while it does. It is only looked for, never read
--- (a read would hold the game up): the first look opens it, the next ones find it busy; without it there is no such file.
function M.engine_rests()
    local f, _, why = io.open(M.RESTS_PIPE, "rb")
    if f then f:close() end
    return f ~= nil or (why ~= nil and why ~= 2)
end

--- ...and does it have her wave at a player who is back while she is at his lens (player_back)? A sign of the same kind.
function M.engine_waves()
    local f, _, why = io.open(M.WAVES_PIPE, "rb")
    if f then f:close() end
    return f ~= nil or (why ~= nil and why ~= 2)
end

--- `find(sweep, ground, sees)`, a search that traces the level, SEARCH_TRACES of them a frame: start it (a coroutine that hands
--- each trace out, so that the game is called from here and never from inside it)...
local function search_start(s, sweep, ground, sees, find)
    local function ask(which) return function(...) return coroutine.yield(which, ...) end end
    s.search = { x = s.x, y = s.y, co = coroutine.create(find), args = { sweep and ask("sweep"), ground and ask("ground"), sees and ask("sees"), n = 3 } }
end

--- ...and one frame of it: is it done, and what it found. Nothing once she is not where it began, or the level can no
--- longer be traced.
local function search_step(s, sweep, ground, sees)
    local q, traces = s.search, { sweep = sweep, ground = ground, sees = sees }
    s.search = nil
    if hypot(s.x - q.x, s.y - q.y) >= 1 then return true end
    for _ = 1, M.SEARCH_TRACES do
        local r = table.pack(coroutine.resume(q.co, table.unpack(q.args, 1, q.args.n)))
        if not r[1] then error(r[2], 0) end
        if coroutine.status(q.co) == "dead" then return true, r[2] end
        local trace = traces[r[2]]
        if trace == nil then return true end
        q.args = table.pack(trace(table.unpack(r, 3, r.n)))
    end
    s.search = q
    return false
end

--- What its other small file (the Z line) says: the size the player set for her, or nil: nothing yet, or half written.
--- `text`: the whole record, "<n> <size> <n>".
function M.size_of(text)
    local n, k, again = (text or ""):match("^(%d+) (%S+) (%d+)%s")
    k = tonumber(k)
    if n == nil or n ~= again or k == nil or not (k > 0 and k < math.huge) then return nil end
    return k
end

--- A stroll is due and he is away: now and then something else. True when she took it up (her mode is set), nil while
--- she looks for a place for it (she stands on: ask again the next frame).
local function pick_rest(s, p, sweep, ground, keep, roam_radius, ds)
    if (s.away_for or 0) < M.AFK_AFTER then s.search = nil end
    if s.search ~= nil then
        local done, to = search_step(s, sweep, ground, p.sees)
        if not done then return nil end
        if to == nil then return false end
        go_rest(s, to)
        return true
    end
    if not M.REST or (s.away_for or 0) < M.AFK_AFTER or not M.engine_rests() then return false end
    local r = rand01(s)
    if r < M.REST_CHANCE then
        if (s.rest_again or 0) > 0 then return false end
        search_start(s, sweep, ground, p.sees, function(sweep, ground, sees)
            local function wall()
                local to = M.find_wall(s, p, sweep, ground, keep, M.REST_FAR * ds, ds, sees)
                if to ~= nil then to.token = (to.tall and rand01(s) < 0.4) and "rest_lean" or "rest_wall" end
                return to
            end
            local lies = rand01(s) < M.LIE_CHANCE
            local function floor()
                return lies and M.find_floor(s, p, sweep, ground, keep, roam_radius, true, ds, sees)
                    or M.find_floor(s, p, sweep, ground, keep, roam_radius, false, ds, sees)
            end
            if rand01(s) < M.WALL_CHANCE then return wall() or floor() end
            return floor() or wall()
        end)
        return nil
    elseif r < M.REST_CHANCE + M.OWN_CHANCE and s.away_for >= M.OWN_AFTER and (s.own_again or 0) <= 0 then
        if rand01(s) < M.CAMERA_CHANCE and s.visit_since == nil then s.visit_since = s.away_for end
        if s.visit_since ~= nil and s.away_for - s.visit_since <= M.VISIT_WAITS then
            local to = M.find_lens(s, p, sweep, ground)
            if to == nil then return false end
            s.own_again, s.visit_since = M.OWN_EVERY, nil
            go_rest(s, to)
            return true
        end
        if M.framed(s, p, ds) and not M.in_frame(p, s.x, s.y) then return false end -- (into his picture first)
        s.own_again, s.visit_since = M.OWN_EVERY, nil
        s.rest_said = (s.rest_said or "") .. "T rest_play\n"
        s.idle_left = M.PLAY_SECONDS
        return true
    end
    return false
end

--- One frame of a rest: she steps back to the wall and turns her back on it, is down, gets up. `leave`: he went off;
--- `at_once`: he runs. `lens`: his camera, which she faces as she waves.
local function rest_step(s, dt, leave, at_once, big, lens)
    local mx, my = 0, 0
    local goes_off = leave
    local at_lens = (s.rest_phase == "back" and s.rest_to ~= nil and s.rest_to.token or s.rest_token) == "rest_camera"
    leave = leave or at_lens and (s.away_for or 0) < M.AFK_AFTER -- (there she is in his way as soon as he is back)
    if s.rest_phase == "back" and s.rest_to == nil then
        begin_idle(s, false) -- her frame was turned under her (M.reframe): the wall's place went with it
    elseif s.rest_phase == "back" then
        local to = s.rest_to
        local dx, dy = to.x - s.x, to.y - s.y
        local d = hypot(dx, dy)
        local step = math.min(d, 45 * big * dt)
        if d > 1e-6 then mx, my = dx / d * step, dy / d * step end
        s.yaw = M.turn(s.yaw, to.yaw, 160 * dt)
        s.rest_left = s.rest_left - dt
        local there = d - step < 0.5 and math.abs((to.yaw - s.yaw + 540) % 360 - 180) < 0.5
        to.still = there and (to.still or 0) + dt or 0
        if there then s.yaw, mx, my = to.yaw, 0, 0 end
        if leave or s.rest_left <= 0 then
            begin_idle(s, false)
        elseif to.still > M.REST_STILL then
            rest_down(s, to.token)
        end
    elseif s.rest_phase == "down" then
        s.rest_left = s.rest_left - dt
        if leave or s.rest_left <= 0 then
            -- he is back, and stays: she waves at him before she leaves
            s.waving = at_lens and not goes_off and (s.away_for or 0) < M.AFK_AFTER and M.engine_waves()
            s.rest_phase, s.rest_left = "up", at_once and 0 or s.waving and M.WAVE_SECONDS or M.REST_UP_FROM[s.rest_token] or M.REST_UP
            s.rest_said = (s.rest_said or "") .. (s.waving and "T player_back\n" or "T rest_end\n")
        end
    else
        s.rest_left = s.rest_left - dt
        if s.waving and lens ~= nil and hypot(lens.x - s.x, lens.y - s.y) > 1 then
            s.yaw = M.turn(s.yaw, math.deg(math.atan(lens.y - s.y, lens.x - s.x)), 160 * dt)
        end
        if s.rest_left <= 0 or (s.waving and goes_off) then
            begin_idle(s, true)
            if at_lens then s.idle_left = 0.3 end -- a stroll, out of his face
            s.from_rest = true -- (a rest may be farther off than her strolls: she walks back from it, no puff)
        end
    end
    s.x, s.y = s.x + mx, s.y + my
    s.vx, s.vy = mx / dt, my / dt
    s.speed = hypot(s.vx, s.vy) * 0.01
    s.v, s.acc, s.heading = 0, 0, math.rad(s.yaw)
end

--- He has stood FRAMED_AFTER, his view still, and she is outside his picture: she comes into it now - not after the
--- minutes of a rest he does not see, nor after the rest of a stand. Once for each time he stands (s.comes: false, yet to
--- look; the legs she has left for it, COME_LEGS; nil, done), so that a picture with no room for her does not keep her
--- walking: he looks at a wall, and after COME_LEGS tries she takes any stroll, and then her usual stands.
M.COME_AFTER, M.COME_LEGS = 1.0, 6 -- s she stands before it; tries
local function come_step(s, p, ds)
    if s.away_for < M.FRAMED_AFTER then s.comes = false return end
    if s.comes ~= false or s.mode == "follow" then return end
    if not M.to_come_in(s, p, ds) then s.comes = nil return end
    if s.mode == "roam" and M.in_view(s, p, s.roam_x, s.roam_y, ds) then return end -- (she is on her way there)
    if s.mode == "rest" then
        if s.rest_token == "rest_camera" and s.rest_phase == "down" then s.comes = nil return end -- (his lens is where she is)
        if s.rest_phase == "back" then begin_idle(s, false) elseif s.rest_phase == "down" then s.rest_left = 0 end
    elseif s.mode == "roam" then
        begin_idle(s, false)
    end
    s.comes, s.come_waits, s.search = M.COME_LEGS, nil, nil
end

--- The cue lines of her rests since the last call ("T rest_floor\n"...), or "". Before M.puff_lines': a teleport's own
--- cue comes last.
function M.rest_lines(s)
    local said = s.rest_said or ""
    s.rest_said = nil
    return said
end

--- A teleport begins: she stops and vanishes in a puff where she stands (teleport_out); VANISH later she is put near
--- him as he is then (put: teleport_in). `stuck`: the stuck rule asked for it (counted in s.stuck_teleports).
local function begin_teleport(s, stuck)
    s.puffs_out = s.puffs_out + 1
    s.vanish_left = M.VANISH
    if s.rest_phase == "down" then s.rest_said = (s.rest_said or "") .. "T rest_end\n" end
    s.done_left = 0 -- an arrival still settling: its teleport_done would cut this vanishing puff short
    s.tele_stuck = stuck
    s.vx, s.vy, s.speed, s.v, s.acc = 0, 0, 0, 0, 0
end

--- The cue lines her puffs ask for since `seen` (the glue's own table) last looked - "T teleport_done\n",
--- "T teleport_out\n", "T teleport_in\n", in that order - or "". The glue writes them after her A line and before the
--- camera's C line: the add-on takes her pose, then the cues, then the camera, so her puff in is thrown where the
--- frame puts her. teleport_done FIRST: one in the same frame as a teleport_out is always the arrival before it letting
--- go, and her engine folds a frame's cues with the last one winning - a done after the out sent her back to rest and
--- the vanishing never showed (follow.hpp's raise_puffs).
function M.puff_lines(s, seen)
    local lines = ""
    if (s.puffs_done or 0) ~= (seen.puffs_done or 0) then seen.puffs_done, lines = s.puffs_done, lines .. "T teleport_done\n" end
    if (s.puffs_out or 0) ~= (seen.puffs_out or 0) then seen.puffs_out, lines = s.puffs_out, lines .. "T teleport_out\n" end
    if (s.puffs_in or 0) ~= (seen.puffs_in or 0) then seen.puffs_in, lines = s.puffs_in, lines .. "T teleport_in\n" end
    return lines
end

--- Is there ground under her: did the last trace find one? (No trace at all: nobody can say - `unknown`.)
local function ground_under(s, ground, unknown)
    if ground == nil then return unknown end
    local g = s.trace
    return g ~= nil and g.hit_at ~= nil and g.hit_at == g.at
end

--- His flight (FLY_SPEED), told from where he is alone: a pod or a rocket reports neither a speed nor a fall. Keeps
--- s.fly_vx, fly_vy, fly_vz (cm/s, over FLY_SAMPLE) and s.fast_for (s: how long he has gone up or down that fast), and
--- starts and ends s.flying. True in the frame he has landed.
local function watch_flight(s, p, dt, now, ground)
    s.fly_t = now or (s.fly_t or 0) + dt
    if s.fly_sx == nil then
        s.fly_sx, s.fly_sy, s.fly_sz, s.fly_st = p.x, p.y, p.z, s.fly_t
        s.fly_vx, s.fly_vy, s.fly_vz, s.fast_for, s.landed_for = 0, 0, 0, 0, 0
        return false
    end
    local age = s.fly_t - s.fly_st
    if age >= M.FLY_SAMPLE then
        s.fly_vx, s.fly_vy, s.fly_vz = (p.x - s.fly_sx) / age, (p.y - s.fly_sy) / age, (p.z - s.fly_sz) / age
        s.fly_sx, s.fly_sy, s.fly_sz, s.fly_st = p.x, p.y, p.z, s.fly_t
        s.fast_for = math.abs(s.fly_vz) > M.FLY_SPEED and s.fast_for + age or 0
    end
    if not s.flying then
        if s.fast_for >= M.FLY_FOR and not ground_under(s, ground, false) then
            s.flying, s.landed_for = true, 0
            s.fly_px, s.fly_py, s.fly_pz = p.x, p.y, p.z
            s.put_said = string.format("he flies: %.0f m/s up or down, no ground under her: she flies beside him", s.fly_vz * 0.01)
        end
        return false
    end
    local all = math.sqrt(s.fly_vx ^ 2 + s.fly_vy ^ 2 + s.fly_vz ^ 2)
    local down = ground_under(s, ground, true) and math.abs(s.fly_vz) < M.FLY_LANDED or all < M.FLY_STILL
    s.landed_for = down and s.landed_for + dt or 0
    if s.landed_for < M.FLY_LANDED_FOR then return false end
    s.flying, s.airborne, s.fast_for, s.has_sample = false, false, 0, false
    return true
end

--- A frame of her flight beside him: she goes exactly as he goes, whatever way that is, and comes in to her place at
--- his side, at his height. Her speed is his whole one, up and down with it: with airborne, her engine's word for a star.
local function fly_beside(s, p, dt, ds)
    local ox, oy, oz = s.x - s.fly_px, s.y - s.fly_py, s.z - s.fly_pz
    local d, place = hypot(ox, oy), hypot(M.APPEAR_AHEAD, M.APPEAR_SIDE) * ds * (s.wide_open or 1)
    local k = math.exp(-dt / M.FLY_TAU)
    if d > place then
        local to = (place + (d - place) * k) / d
        ox, oy = ox * to, oy * to
    end
    s.x, s.y, s.z = p.x + ox, p.y + oy, p.z + oz * k
    s.fly_px, s.fly_py, s.fly_pz = p.x, p.y, p.z
    s.ground = p.z
    s.vx, s.vy, s.v, s.acc = s.fly_vx, s.fly_vy, 0, 0
    s.speed = math.sqrt(s.fly_vx ^ 2 + s.fly_vy ^ 2 + s.fly_vz ^ 2) * 0.01
    s.airborne, s.collide_blocked = true, false
end

--- Her top speed now, cm/s, he going at `rv`, `flat` from her: JOG or RUN_TOP; beside a big player a little over his own
--- pace, 7 m/s at the least, and never past RUN_TOP. All of it her own paces: by the size the player set too (she jogs
--- beside a pace her jog can hold), and faster while she hurries after him.
local function top_speed(s, rv, flat, big)
    local k, set = s.scale or 1, M.pace_at(s.set or 1)
    if k > 1 then return math.min(math.max(700, math.min(rv + 100 * big, 875 * big)), M.RUN_TOP * k) * set * (s.hurry or 1) end
    local hurry, near = s.hurry or 1, flat <= M.JOG_NEAR * big * (s.wide or 1)
    if hurry > 1 then
        local top = M.RUN_TOP * k * set * hurry -- (beside him no faster than at 100 %)
        return not s.hurries and near and rv <= M.JOG_TO and math.min(top, M.JOG * k) or top
    end
    return (rv <= M.JOG_TO * set and near and M.JOG or M.RUN_TOP) * k * set
end

--- One frame of her follow brain (follow.hpp's step, in UE centimetres). s: her state (any table: the fields she needs
--- are added); p: the player {x, y, z (feet), yaw (where he looks), falling, half_height (optional: the pawn's capsule
--- half-height as it is now), standing (optional: that of him standing, for scale - M.standing), from_camera (his position is the camera's: no actor), vx, vy (the glue's measure of his
--- velocity - raw facts for its log; the brain samples his pace from his position itself, over SAMPLE_EVERY, never
--- frame to frame, as follow.hpp does)}; dt seconds; now: a clock (seconds); ground: a line trace down (optional:
--- without it she stands on the player's ground); sweep(x1, y1, x2, y2) -> blocked, time (optional: without it -
--- missing, or withdrawn by the glue after it threw once - she takes the plain straight step her gait gives); nav: a
--- cached navmesh path's points from her to him (optional, see M.nav_goal - a best-effort hint around what stands
--- between them, only while she comes along with him).
function M.follow(s, p, dt, now, ground, sweep, nav)
    ready(s)
    local z_of = ground
    -- scale-aware distances (F): a smaller/taller capsule than the reference keeps her proportionally nearer/further
    local ds = M.his_scale(p)
    -- and her own size, when he is far from a human's (M.size_for)
    local half = p.standing or p.half_height
    M.size_step(s, half and half > 0 and M.size_for(half, p.tall) or nil, math.max(0, math.min(dt, 0.1)), s.vanish_left > 0)
    -- and the size the player set: her paces and, for a big one, her distances. (Each of them times 1 at 100 %.)
    M.fit_size(s, p.size, math.max(0, math.min(dt, 0.1)), s.placed and s.vanish_left <= 0 and not p.size_new, M.FOLLOW_START * ds, M.TELEPORT * math.max(1, ds))
    local keep, follow_start, roam_radius = M.KEEP * ds * s.wide, M.FOLLOW_START * ds * s.wide, M.ROAM_RADIUS * ds
    if roam_radius > 0 then roam_radius = roam_radius + (keep - M.KEEP * ds) end -- (as wide a ground to stroll on as ever)
    -- what she may go above him scales with his size as her distances do (never below a standard character's): she is
    -- as big as he is, and behind a big player's 7.8 m/s walk (Astroneer, ds about 2.25) a standard + 100 cm/s closed
    -- 15 m at 0.6 m/s - a minute's trail, not a run up
    local big = math.max(1, ds)
    local far_walking = M.TELEPORT * big * M.FAR_WALKING
    if not s.placed then
        -- the first time: put near him at once, on his right, in her puff in
        s.side = 1
        put(s, p, now, ground, sweep, ds)
        return s
    end
    M.update_ground(s, p, now, ground)
    if not (dt > 0) then return s end
    dt = math.min(dt, 0.1)
    if s.done_left > 0 then
        s.done_left = s.done_left - dt
        if s.done_left <= 0 then s.puffs_done = s.puffs_done + 1 end
    end
    local landed = watch_flight(s, p, dt, now, ground)
    -- her star comes back to a body: she is put where it is, once, and stands there until her engine says she is whole
    if p.gather ~= nil and p.gather.go and p.gather.n ~= s.gather_n and not s.flying and not landed then
        s.gather_n = p.gather.n
        if gather_put(s, p, now, ground, sweep, ds) then return s end
        if s.gather_left ~= nil then s.gather_left = 0 end -- (nowhere to put her: nor does she stand on for the one before)
    end
    local gathering, whole = false, false
    if s.gather_left ~= nil then
        s.gather_left = s.gather_left - dt
        gathering = p.gather ~= nil and p.gather.n == s.gather_n and s.gather_left > 0 and not s.flying and not landed
        if not gathering then s.gather_left, whole = nil, true end
    end
    if s.vanish_left > 0 then
        -- vanishing in her puff: she stands in it, then is put near him
        s.vx, s.vy, s.speed = 0, 0, 0
        s.vanish_left = s.vanish_left - dt
        if s.vanish_left <= 0 then
            put(s, p, now, ground, sweep, ds)
            s.fly_px, s.fly_py, s.fly_pz = p.x, p.y, p.z
        end
        return s
    end
    if s.flying then
        if s.mode == "rest" then -- he sets off while she rests: up first
            if s.rest_phase == "down" then s.rest_said = (s.rest_said or "") .. "T rest_end\n" end
            begin_idle(s, false)
        end
        fly_beside(s, p, dt, ds)
        return s
    end
    if landed then
        s.put_said = "he landed: put near him"
        begin_teleport(s, false)
        return s
    end

    -- his pace, from where he was at least SAMPLE_EVERY ago (a body's centimetre jitter is no walk; a jump of his - a
    -- fast travel, a load - is no pace), eased in over PACE_TAU; his position as she walks with him, led by that pace
    -- and eased over SEE_TAU (a jump of his over 2 m: taken at once); where she looks while she stands, his position
    -- smoothed
    if not s.has_sample then
        s.sample_x, s.sample_y, s.sample_age, s.pvx, s.pvy, s.walking = p.x, p.y, 0, 0, 0, 0
        s.rvx, s.rvy, s.hx, s.hy = 0, 0, p.x, p.y
        s.look_x, s.look_y = p.x, p.y
        s.has_sample = true
    end
    s.sample_age = s.sample_age + dt
    if s.sample_age >= M.SAMPLE_EVERY then
        local ux, uy = (p.x - s.sample_x) / s.sample_age, (p.y - s.sample_y) / s.sample_age
        if ux * ux + uy * uy > M.JUMP_SPEED * M.JUMP_SPEED then
            s.pvx, s.pvy = 0, 0
        else
            s.pvx, s.pvy = s.pvx + (ux - s.pvx) * 0.6, s.pvy + (uy - s.pvy) * 0.6
        end
        s.sample_x, s.sample_y, s.sample_age = p.x, p.y, 0
    end
    local k = 1 - math.exp(-dt * 3)
    s.look_x, s.look_y = s.look_x + (p.x - s.look_x) * k, s.look_y + (p.y - s.look_y) * k
    local kr = 1 - math.exp(-dt / M.PACE_TAU)
    s.rvx, s.rvy = s.rvx + (s.pvx - s.rvx) * kr, s.rvy + (s.pvy - s.rvy) * kr
    s.hx, s.hy = s.hx + s.rvx * dt, s.hy + s.rvy * dt
    local kh = 1 - math.exp(-dt / M.SEE_TAU)
    s.hx, s.hy = s.hx + (p.x - s.hx) * kh, s.hy + (p.y - s.hy) * kh
    if hypot(p.x - s.hx, p.y - s.hy) > 200 then s.hx, s.hy = p.x, p.y end
    local v = hypot(s.pvx, s.pvy)
    local walking = p.from_camera and M.CAMERA_WALKING or M.WALKING
    s.walking = v > walking and s.walking + dt or 0
    s.stood = v <= walking and (s.stood or 0) + dt or 0

    M.trail_note(s, p, ds)
    if gathering then
        s.vx, s.vy, s.speed, s.v, s.acc = 0, 0, 0, 0, 0
        return s
    end
    if whole and s.mode == "idle" and v > walking then
        -- whole, and he only slowed to a walk: she goes on with him at once, not when he is a leash away
        s.mode = "follow"
        pick_trip(s, M.KEEP * ds, M.FOLLOW_START * ds, ds)
    end
    -- away from the keyboard: he stands, and his view with him
    local view = p.view or p.yaw -- (the camera's: a third-person body does not turn with it)
    local tilt = p.lens and p.lens.pitch or 0
    if s.stood <= 0 or s.away_yaw == nil or math.abs((view - s.away_yaw + 540) % 360 - 180) > M.AFK_TURN
        or math.abs(tilt - s.away_tilt) > M.AFK_TURN or hypot(p.x - s.away_x, p.y - s.away_y) > M.AFK_STEP * (s.scale or 1) then
        s.away_for, s.away_yaw, s.away_tilt, s.away_x, s.away_y = 0, view, tilt, p.x, p.y
    else
        s.away_for = s.away_for + dt
    end
    s.rest_again = math.max(0, (s.rest_again or 0) - dt)
    s.own_again = math.max(0, (s.own_again or 0) - dt)
    if s.away_for < M.AFK_AFTER then s.visit_since = nil end
    -- on her way to his lens, the one time she comes into his personal space of her own will: he is not there. He is
    -- back: she leaves it
    local visiting = s.mode == "roam" and s.rest_to ~= nil and s.rest_to.token == "rest_camera"
    if visiting and s.away_for < M.AFK_AFTER then
        begin_idle(s, false)
        visiting = false
    end

    come_step(s, p, ds)

    -- too far, a floor apart: near him again, in a puff (each rule that puts her says so in the log: put_said)
    local tx, ty = p.x - s.x, p.y - s.y
    local flat = hypot(tx, ty)
    local apart, too_far = math.abs((s.ground or p.z) - s.z), M.TELEPORT * big
    -- (he may be setting off on a flight: FLY_FOR tells, and until then she is not put after him)
    local setting_off_to_fly = s.fast_for > 0 and not ground_under(s, ground, false)
    if (flat > too_far or apart > M.FLOOR_APART) and not setting_off_to_fly then
        if flat > too_far then
            s.put_said = string.format("too far: %.1f m from him (over %.0f m), his pace %.2f m/s, hers %.2f m/s, %s: put near him",
                flat * 0.01, too_far * 0.01, v * 0.01, (s.v or 0) * 0.01, s.mode or "-")
        else
            s.put_said = string.format("a floor apart: the ground under her %.1f m off her feet (over %.0f m): put near him",
                apart * 0.01, M.FLOOR_APART * 0.01)
        end
        begin_teleport(s, false)
        return s
    end

    -- she comes along when he WALKS AWAY past follow_start (at once when he runs off); while he stands she may be as
    -- far as her strolls take her (plus a step) before she comes back
    local going_away = s.walking > M.WALKING_FOR and (s.pvx * tx + s.pvy * ty) > 0
    local leash = math.max(follow_start, roam_radius + 100 * ds)
    if s.rest_to ~= nil then leash = math.max(leash, (M.REST_FAR + 100) * ds) end -- (a rest may be farther off)
    local runs_off = going_away and hypot(s.rvx, s.rvy) > M.RUN_OFF
    if s.mode == "rest" then
        rest_step(s, dt, runs_off or flat > (going_away and follow_start or leash), runs_off, big, p.lens)
        s.z = s.z + ((s.ground or p.z) - s.z) * math.min(1, dt * 8)
        s.airborne, s.trail_to = false, nil
        return s
    end
    if s.mode ~= "follow" and (runs_off or flat > (going_away and follow_start or leash)) then
        s.mode, s.rest_to = "follow", nil
        pick_trip(s, M.KEEP * ds, M.FOLLOW_START * ds, ds)
    end
    -- something stands between them while she comes along: the way he went (nil: straight on, as ever)
    local trail = nil
    if M.TRAIL and sweep ~= nil and s.mode == "follow" then trail = M.trail_look(s, p, sweep, now) else s.trail_to = nil end
    local away = trail and math.max(flat, trail[3]) or flat -- how far he is to walk, for her

    M.hurry_step(s, M.RUN_TOP * M.own_pace(s), hypot(s.rvx, s.rvy), flat, follow_start, too_far, dt)
    local wx, wy = 0, 0     -- the velocity she wants
    local gx, gy = s.x, s.y -- where she heads (the stuck rule's and the navmesh hint's goal)
    local ux, uy = 0, 0     -- toward him
    if flat > 1e-3 then ux, uy = tx / flat, ty / flat end
    if s.mode == "follow" then
        s.trip_left = s.trip_left - dt
        if s.trip_left <= 0 then pick_trip(s, M.KEEP * ds, M.FOLLOW_START * ds, ds) end -- (s.wide farther: where it is used)
        if v < walking then
            -- he stopped: she walks up to about where she would walk beside him and stops there, wherever around him
            -- that is - no place that turns with his look
            local at = s.trip_dist * s.wide + 50 * ds
            if s.wide_open > 1 and sweep ~= nil then
                local far = s.trip_dist * s.wide_open + 50 * ds
                look_for_room(s, p, p.x - ux * far, p.y - uy * far, sweep, dt)
            end
            s.behind_for = 0
            if away <= at then
                s.from_rest = nil
                begin_idle(s, false, true)
            else
                gx, gy = p.x - ux * at, p.y - uy * at
                local left = away - at
                local sp = math.min(M.walk_up(left, M.own_pace(s)), top_speed(s, 0, flat, big))
                sp = math.min(sp, arrive_speed(s, left, big) + 30)
                wx, wy = ux * sp, uy * sp
            end
        else
            -- he walks: she keeps her place beside him, on the side she is on (switching only once she is clearly on
            -- the other - he turned round), pacing him: his pace along his heading, a little faster while she is
            -- behind her place (a little slower ahead of it), and across toward it - her gait does the rest
            s.from_rest = nil
            local dx, dy = his_heading(s)
            local rx, ry = -dy, dx -- his right (UE)
            if (-tx * rx - ty * ry) * s.side < -50 * ds then s.side = -s.side end
            gx, gy = beside_spot(s)
            if s.wide_open > 1 and sweep ~= nil then
                local fx, fy = beside_spot(s, s.wide_open)
                look_for_room(s, p, fx, fy, sweep, dt)
            end
            -- far from her place beside him for FAR_SECONDS and not closing in by FAR_CLOSING: near him in a puff
            local gap = hypot(gx - s.x, gy - s.y)
            if gap > far_walking then
                if (s.behind_for or 0) == 0 then s.behind_gap, s.closing = gap, 0 end
                s.behind_for = s.behind_for + dt
                s.closing = s.closing + ((s.behind_gap - gap) / dt - s.closing) * math.min(1, dt)
                s.behind_gap = gap
                if s.behind_for >= M.FAR_SECONDS and s.closing < M.FAR_CLOSING then
                    s.put_said = string.format("far behind (b: %.1f s while he walks): %.1f m from her place, his pace %.2f m/s, closing %.2f m/s: put near him",
                        s.behind_for, gap * 0.01, hypot(s.rvx, s.rvy) * 0.01, s.closing * 0.01)
                    s.behind_for = 0
                    begin_teleport(s, false)
                    return s
                end
            else
                s.behind_for = 0
            end
            local rv = hypot(s.rvx, s.rvy)
            local along, across = (gx - s.x) * dx + (gy - s.y) * dy, (gx - s.x) * rx + (gy - s.y) * ry
            local most = math.min(M.CATCH_UP_TOP * big, M.CATCH_UP_BASE + M.CATCH_UP_PER_PACE * rv + M.CATCH_UP_PER_M * math.max(0, along - 300))
            local fwd = math.max(0, rv + clamp(along * M.CATCH_UP, -0.4 * rv, most))
            local lim = math.max(80, 0.5 * rv)
            local sideways = clamp(across * 0.8, -lim, lim)
            wx, wy = dx * fwd + rx * sideways, dy * fwd + ry * sideways
            local top, w = top_speed(s, rv, flat, big), hypot(wx, wy)
            if w > top then wx, wy = wx * top / w, wy * top / w end
        end
    elseif s.mode == "roam" then
        s.roam_left = s.roam_left - dt
        gx, gy = s.roam_x, s.roam_y
        local dx, dy = gx - s.x, gy - s.y
        local d = hypot(dx, dy)
        if s.rest_to ~= nil and d < 30 then
            -- at the wall: she steps back to it
            s.mode, s.rest_phase, s.rest_left = "rest", "back", 4
            gx, gy = s.x, s.y
        elseif d < 30 or s.roam_left <= 0 then
            begin_idle(s, true, true)
            gx, gy = s.x, s.y
        else
            local sp = math.min(s.roam_speed, arrive_speed(s, d, big) + 20)
            wx, wy = dx / d * sp, dy / d * sp
        end
    else
        -- standing about: now and then a stroll, never while he walks about within her leash
        s.look_around_left = s.look_around_left - dt
        if roam_radius > 0 then
            if v > walking then s.idle_left = math.max(s.idle_left, 1.5) end
            s.idle_left = s.idle_left - dt
            if s.comes and not M.to_come_in(s, p, ds) then s.comes = nil end
            if s.comes and not s.come_waits then s.idle_left = math.min(s.idle_left, M.COME_AFTER) end -- (come_step)
            if s.idle_left <= 0 and s.search == nil then
                s.idle_left = math.max(0, M.LOOK_BEFORE_STROLL - (s.since_turned or M.LOOK_BEFORE_STROLL))
            end
            if s.idle_left <= 0 then
                if s.comes then
                    local there = pick_roam(s, p, keep, roam_radius, ds, true)
                    s.comes = not there and s.comes > 1 and s.comes - 1 or nil
                    there = there or way_round(s, p, keep, roam_radius, ds)
                        or s.comes == nil and pick_roam(s, p, keep, roam_radius, ds)
                    s.come_waits = not there
                    if s.come_waits then s.idle_left = range(s, 1, 2.5) else s.mode = "roam" end
                elseif pick_rest(s, p, sweep, z_of, keep, roam_radius, ds) ~= false then
                    gx, gy = s.x, s.y -- (a wall to walk to: from the next frame; or she is still looking for one)
                elseif pick_roam(s, p, keep, roam_radius, ds) then s.mode = "roam" else s.idle_left = range(s, 1, 2.5) end
            end
        end
    end

    -- by his trail: at the crumb, at least as fast as he goes and a little more (her place beside him says little about
    -- it: the way there may lead back), slowing for the end of it when he stands
    if trail ~= nil and s.mode == "follow" then
        gx, gy = trail[1], trail[2]
        local dx, dy = gx - s.x, gy - s.y
        local d, w = hypot(dx, dy), hypot(wx, wy)
        if v >= walking then
            local rv = hypot(s.rvx, s.rvy)
            w = clamp(rv + M.CATCH_UP_BASE + M.CATCH_UP_PER_M * math.max(0, away - 300), w, top_speed(s, rv, flat, big))
        end
        if d > 1e-3 then wx, wy = dx / d * w, dy / d * w end
    end
    if (trail ~= nil) ~= (s.by_trail == true) then
        -- another measure from here; how long she has been stuck stays (a crumb in and out of reach is no headway)
        s.by_trail = trail ~= nil
        s.stuck_best = hypot(gx - s.x, gy - s.y)
    end

    if trail ~= nil and trail.crumb[3] > (s.trail_far or 0) then
        -- further along his way than ever: headway, however far off he has run meanwhile
        s.trail_far = trail.crumb[3]
        s.stuck_time, s.stuck_giveup, s.stuck_best, s.stuck_blocked_seen = 0, 0, 1e9, false
    end

    -- stuck (G): the Death Stranding follower's own conservative rule (astra.cpp:494-516), on her goal - no progress
    -- toward it (it has not come STUCK_IMPROVE nearer since this stretch's best) AND a sweep reported a block at some
    -- point during the SAME no-progress stretch (s.collide_blocked is last frame's walk; latched, not required on every
    -- frame - a sealed wall reports a block on most frames, not literally all). Coming along with him and still over
    -- STUCK_DISTANCE from her goal for STUCK_SECONDS of that: she is put near him in her puff (follow.hpp's way_stuck).
    -- A stroll, or a walk up to where he stands from within STUCK_DISTANCE, just ends after STUCK_GIVEUP: she stands.
    -- Progress starts a stretch over; with sweep == nil no block is ever seen, so this never fires (an open-field
    -- sprint plateauing the gap at her top speed reads the same as a wedge on distance alone).
    if s.mode ~= "idle" and s.mode == s.stuck_mode then
        local to_goal = hypot(gx - s.x, gy - s.y)
        if to_goal < s.stuck_best - M.STUCK_IMPROVE then
            s.stuck_best, s.stuck_time, s.stuck_giveup, s.stuck_blocked_seen = to_goal, 0, 0, false
        else
            if s.collide_blocked then s.stuck_blocked_seen = true end
            if s.stuck_blocked_seen then
                s.stuck_giveup = s.stuck_giveup + dt
                -- held up is no headway (astra-bepinex's HeadwayLaw), not far from her place: beside a wall that place
                -- can be behind it while she walks along at his pace
                local w = hypot(wx, wy)
                local gets_on = w > 1 and s.vx * wx + s.vy * wy >= M.HEADWAY_SHARE * w * w
                if to_goal > M.STUCK_DISTANCE and not gets_on then s.stuck_time = s.stuck_time + dt end
            end
        end
        if s.mode == "follow" and s.stuck_time > M.STUCK_SECONDS then
            s.put_said = string.format("stuck: %.1f s no nearer her place, %.1f m from it, a wall in her way: put near him",
                s.stuck_time, to_goal * 0.01)
            begin_teleport(s, true)
            return s
        end
        if s.stuck_giveup > M.STUCK_GIVEUP and (s.mode == "roam" or (v < walking and to_goal <= M.STUCK_DISTANCE)) then
            begin_idle(s, s.mode == "roam", s.mode == "roam")
            wx, wy, gx, gy = 0, 0, s.x, s.y
        end
    end
    if s.mode ~= s.stuck_mode then
        s.stuck_mode = s.mode ~= "idle" and s.mode or nil
        s.stuck_time, s.stuck_giveup, s.stuck_best, s.stuck_blocked_seen = 0, 0, 1e9, false
    end
    s.goal_x, s.goal_y = gx, gy

    -- inside his personal space she never heads toward him, whatever she is doing: round him, not through him
    -- (round a wall, how near she is is the way's length: beside a thin one the straight line kept her from its corner)
    if away < keep and flat > 1e-3 and not visiting then
        local closer = wx * ux + wy * uy
        if closer > 0 then wx, wy = wx - ux * closer, wy - uy * closer end
    end
    -- the navmesh hint (optional - nothing without a usable path): while she comes along with him, a BEND of the path
    -- from her to him is a way round what stands between them - she heads for it instead, as fast as she wanted to go,
    -- never past it (follow.hpp's way point). A straight path has no bend: her place beside him stays her goal.
    local reach = math.huge
    if nav ~= nil and trail == nil and #nav > 2 and s.mode == "follow" and (wx ~= 0 or wy ~= 0) then
        local bx, by = M.nav_goal(s.x, s.y, gx, gy, nav, 2, #nav - 1)
        if bx ~= gx or by ~= gy then
            local dx, dy = bx - s.x, by - s.y
            local d, w = hypot(dx, dy), hypot(wx, wy)
            if d > 1e-3 then wx, wy, reach = dx / d * w, dy / d * w, d end
        end
    end

    -- coming along, she nears him no faster than she can stop short of him should he stand (not where the straight line to
    -- him is no way of hers: by his trail, round what stands between them, or come to his lens)
    local direct = trail == nil and reach == math.huge and not visiting
    if s.mode == "follow" and direct then
        local w = hypot(wx, wy)
        local closing, room = M.line_ahead(tx, ty, wx, wy, keep)
        if w > 0.01 and closing > 0 and room > 0 then
            local most = M.nearing_top(room, math.max(0, (s.rvx * wx + s.rvy * wy) / w), s.v, big)
            if closing > most then wx, wy = wx * most / closing, wy * most / closing end
        end
    end
    -- her gait carries her toward the velocity she wants; standing about with her stride still on, or up at his personal
    -- space while he stands, she halts as a person does
    local closing, room = M.line_ahead(tx, ty, math.cos(s.heading) * s.v, math.sin(s.heading) * s.v, keep)
    if s.v <= 0 or not direct or s.mode == "roam" or (closing <= 5 and closing < 0.5 * s.v) then
        s.bracing = false
    elseif v < walking and closing > 0 and M.halt_distance(s.v, s.acc, big) * (closing / s.v) + closing * dt >= room then
        s.bracing = true
    end
    if s.bracing or (s.mode == "idle" and s.v > 0) then
        s.v, s.acc = M.halt_short(s.v, s.acc, direct and closing or 0, room, M.SPACE_GIVE * ds, dt, big)
    else
        M.gait(s, wx, wy, dt, big)
    end
    local mx, my = math.cos(s.heading) * s.v * dt, math.sin(s.heading) * s.v * dt
    local md = hypot(mx, my)
    if md > reach then mx, my = mx * reach / md, my * reach / md end
    -- inside his personal space no step of hers takes her nearer him (her gait may still be turning away; a halt may
    -- carry her SPACE_GIVE in): what is left is her speed
    if away < keep - M.SPACE_GIVE * ds and flat > 1e-3 and not visiting then
        local closer = mx * ux + my * uy
        if closer > 0 then
            mx, my = mx - ux * closer, my - uy * closer
            s.v, s.acc = hypot(mx, my) / dt, math.min(s.acc, 0)
        end
    end
    -- her body against the world (optional): the step along her gait's heading - a stable direction, not the raw
    -- bearing to her goal - substepped and slid along what blocks it (M.walk_collide). Blocked outright, her speed is
    -- what she managed (astra.cpp:611: never left slammed at full pace against a wall).
    s.collide_blocked = false -- the stuck rule's input (read next frame): a sweep reported a block this frame
    local step = hypot(mx, my)
    if sweep ~= nil and step > 0 then
        local fux, fuy = mx / step, my / step
        local cross_for_side = fux * (gy - s.y) - fuy * (gx - s.x)
        local nx, ny, blocked_out, side, sdx, sdy, any_blocked = M.walk_collide(s.x, s.y, fux, fuy, step, sweep, M.COLLIDE_SUBSTEP * ds,
            M.COLLIDE_MAX_SUBSTEPS, p.x, p.y, keep, cross_for_side, s.slide_side, s.slide_dir_x, s.slide_dir_y, s.collide_stats)
        s.slide_side, s.slide_dir_x, s.slide_dir_y, s.collide_blocked = side, sdx, sdy, any_blocked
        mx, my = nx - s.x, ny - s.y
        if blocked_out then
            s.blocked_frames = (s.blocked_frames or 0) + 1
            s.v, s.acc = math.min(s.v, hypot(mx, my) / dt), math.min(s.acc, 0)
        end
    end
    s.x, s.y = s.x + mx, s.y + my
    s.z = s.z + ((s.ground or p.z) - s.z) * math.min(1, dt * 8)
    -- her velocity and pace (m/s) are the step that just moved her (C) - never a second, separately filtered number
    -- that could leave her sliding with no walk animation
    s.vx, s.vy = mx / dt, my / dt
    s.speed = hypot(s.vx, s.vy) * 0.01

    -- facing: where she goes; standing, she turns to him - from a little way off once he is well to her side (35
    -- degrees), close by (he came up to her) at 12 - and then all the way round toward his smoothed position, stopping at
    -- 3 (turning only past 35 and stopping AT 35 made her twitch left and right). After a stroll she
    -- looks around a moment first, unless he is near. His view turning moves none of this.
    local lx, ly = s.look_x - s.x, s.look_y - s.y
    local moving = hypot(s.vx, s.vy) > 30
    local setting_off = not moving and hypot(wx, wy) > M.SET_OFF -- she turns the way she will go before she walks
    local fx, fy = lx, ly
    if moving then
        fx, fy = s.vx, s.vy
    elseif setting_off then
        fx, fy = math.cos(s.heading) * 100, math.sin(s.heading) * 100
    end
    local near_him = flat < math.max(250 * ds, keep * 1.5)
    if near_him then s.look_around_left = 0 end
    if moving or setting_off or hypot(lx, ly) < 35 * ds then
        s.turning = false -- walking, setting off, or he stands in her: no bearing to keep
    else
        local off = math.abs((math.deg(math.atan(fy, fx)) - s.yaw + 540) % 360 - 180)
        if not s.turning and off > (near_him and 12 or 35) and s.look_around_left <= 0 then
            s.turning = true
        elseif s.turning and off < 3 then
            s.turning = false
        end
    end
    s.since_turned = s.turning and 0 or (s.since_turned or M.LOOK_BEFORE_STROLL) + dt
    if (moving or setting_off or s.turning) and hypot(fx, fy) > 1 then
        s.yaw = M.turn(s.yaw, math.deg(math.atan(fy, fx)), (near_him and 200 or 270) * dt)
    end
    s.airborne = false
    return s
end

---------------------------------------------------------------------------------------------------- the game

--- A small file the add-on answers in, "astra-<what>-<the game>.txt" of the temporary folder: made empty (what an earlier
--- run left in it is gone) and opened. Returns it and its path; nil where it cannot be made. The add-on cannot be asked
--- over its pipe: a read would hold the game up.
local function answer_file(what, name)
    local dir = os.getenv("TEMP") or os.getenv("TMP")
    if dir == nil or dir == "" then return nil end
    local path = string.format("%s\\astra-%s-%s.txt", dir, what, (name:gsub("[^%w]", "")))
    local f = io.open(path, "wb")
    if f == nil then return nil end
    f:close()
    f = io.open(path, "rb")
    if f == nil then return nil end
    f:setvbuf("no") -- each look is a read of the file, not of what was read before
    return f, path
end

local gather_file = nil      -- the file the add-on writes her star's place into, kept open for reading

function M.drop_gather_file()
    if gather_file then gather_file:close() end
    gather_file = nil
end

--- Makes that file for this game and returns its path; nil: her star then lands as before.
function M.make_gather_file(name)
    M.drop_gather_file()
    local path
    gather_file, path = answer_file("gather", name)
    return path
end

local size_file = nil        -- the file it writes the size the player set for her into

function M.drop_size_file()
    if size_file then size_file:close() end
    size_file = nil
end

--- Makes that file and returns its path; nil: the add-on goes on multiplying her size itself, her body's alone.
function M.make_size_file(name)
    M.drop_size_file()
    local path
    size_file, path = answer_file("size", name)
    return path
end

--- The size in it now (M.size_of), or nil.
function M.size_look()
    if size_file == nil then return nil end
    size_file:seek("set", 0)
    return M.size_of(size_file:read(M.SIZE_RECORD))
end

--- Where her star gathers now (M.gather_of), or nil.
function M.gather_look()
    if gather_file == nil then return nil end
    gather_file:seek("set", 0)
    return M.gather_of(gather_file:read(M.GATHER_RECORD))
end

if ASTRAUE_TEST then return M end -- tests/astraue_tests.lua loads the maths only

local UEHelpers = require("UEHelpers")

local pipe, next_open = nil, 0
local pc, next_find = nil, 0
local cache = { at = -1, paused_at = -1, project_misses = 0, project_next = -1 }
local her = { placed = false, x = 0, y = 0, z = 0, yaw = 0, v = 0, vx = 0, vy = 0, speed = 0 }
local his_height = {} -- M.standing's memory: how tall this pawn stands
local cuts_seen = {}  -- M.cut_line's memory
local puffs_seen = {} -- M.puff_lines' memory: her puff counts already sent as cue lines
local last_frame, own_frame, frame_counter = -1, 0, nil
local stats = { frames = 0, sent = 0, cost = 0, logged_at = 0, errors = 0 }
local kismet = nil
local NO_COLOR = { R = 0, G = 0, B = 0, A = 0 }
local trace_broken = false
local sun = { comp = nil, find_at = -1e9, sent_at = -1e9, said = nil, visible = 1 }
local his_motion = {} -- M.real_velocity's state for the followed actor (a Pawn or a view target)
local cam_motion = {} -- ... and for the camera-only fallback (no actor at all: GTA DE's Gameface, see player_actor)
M.frame = nil -- her frame (see "her frame: his own up"): nil, the world's axes
local frame_count = 0 -- how many frames of her own she has had (her first one included), for the log
-- M.reframe gave her a new frame: the next placement goes out after an F line (the add-on's astra_provider_rebase), so her
-- engine moves her whole state along instead of reading a jump - her hair and particles left at the old numbers
local rebase_pending = false
local looks_at_him = false -- M.head_of's answer a frame ago: his head, not the camera
local looks_said = {} -- each answer once in the log
-- the size the player set for her: the last one read, and whether the add-on was told that her placements have it (Z 1;
-- until then it multiplies them itself). `unseen`: she was not drawn a frame ago, a change of it needs no easing
local size_read, size_told, unseen = nil, false, true
local rebase_from = nil -- the frame the engine last heard her in, while rebase_pending: its F line turns from there

local function log(fmtstr, ...)
    print(string.format("[AstraUE] " .. fmtstr .. "\n", ...))
end

local function send(text)
    if not pipe then return false end
    local ok = pipe:write(text)
    if not ok then
        log("the add-on's pipe closed")
        pipe:close()
        pipe = nil
        size_read, size_told = nil, false
        return false
    end
    return true
end

local gather_until = -1e9    -- it is looked into until then: she comes along with him, or just did

local function open_pipe(now)
    if pipe or now < next_open then return end
    next_open = now + 2
    local f = io.open(M.PIPE, "r+b")
    if not f then return end
    f:setvbuf("no")
    pipe = f
    local name = "Unreal game"
    pcall(function()
        local n = kismet:GetGameName():ToString()
        if n and #n > 0 then name = n end
    end)
    log("connected to the astra-reshade add-on (%s)", name)
    local version = "?"
    pcall(function() version = string.format("%d.%d", UnrealVersion.GetMajor(), UnrealVersion.GetMinor()) end)
    -- the game's engine, a raw fact: the add-on draws her before an Unreal game's tonemapper (its grade and UI over her)
    local star = M.make_gather_file(name)
    if star == nil then log("no file for her star's place: it lands at her body") end
    local size = M.make_size_file(name)
    if size == nil then log("no file for her size: the player's slider changes her body alone") end
    size_read, size_told = nil, false
    send(string.format("I %s %s\nE unreal\n%s%sM AstraUE connected (UE %s)\n", M.INTEGRATION, name, star and "S " .. star .. "\n" or "",
        size and "Z " .. size .. "\n" or "", version))
end

local function valid(o)
    return o ~= nil and o:IsValid()
end

--- An object's class + path (UE4SS's GetFullName), defensively - for the diagnostics below. "none" for
--- nil/invalid, "?" when the read itself fails (an engine too old/new for GetFullName on this class).
local function class_name(o)
    if not valid(o) then return "none" end
    local ok, name = pcall(function() return o:GetFullName() end)
    return ok and name or "?"
end

--- Logs WHY no camera is being sent, at most once per 10 s: what the log needs to show.
local no_cam = { logged_at = -1e9 }
local function log_no_camera(now, reason, pawn, vt)
    if now - no_cam.logged_at < 10 then return end
    no_cam.logged_at = now
    log("no camera sent (%s): pc.Pawn %s  view target %s", reason, class_name(pawn), class_name(vt))
end

--- The actor to read her follow-target from: the Pawn if valid; else the controller's view target (GTA DE's
--- Gameface, and any game whose player logic never possesses a UE Pawn, still points the camera somewhere -
--- its target is the closest thing to "where the player is"), when that is a valid actor other than the
--- camera manager itself. nil: no actor at all - she is then placed relative to the camera alone (below).
--- The second return is the view target found (or nil), for the diagnostics above - read only when there is
--- no Pawn, so a game that does possess one never pays for the extra calls.
local function player_actor(pc, pcm, pawn)
    if valid(pawn) then return pawn, nil end
    local ok, vt = pcall(function() return pc:GetViewTarget() end)
    if not (ok and valid(vt)) then ok, vt = pcall(function() return pcm.ViewTarget.Target end) end
    vt = (ok and valid(vt)) and vt or nil
    if vt ~= nil and vt ~= pcm then return vt, vt end
    return nil, vt
end

--- An actor's location, rotation, velocity: K2_GetActorLocation/K2_GetActorRotation/GetVelocity are
--- blueprint-callable on every AActor, but defensively - a view target standing in for a missing Pawn may be
--- a class that does not answer one of them the way a Character does. nil: the actor stopped answering even
--- its location (gone mid-frame); the caller falls through to the camera-only placement.
--- The actor's up (GetActorUpVector, blueprint-callable on every AActor), or nil when it does not answer one: then
--- her frame stays as it is (the world's axes in a game that never gave one).
local function actor_up(actor)
    local ok, u = pcall(function() return actor:GetActorUpVector() end)
    if not (ok and u ~= nil and type(u.X) == "number" and type(u.Y) == "number" and type(u.Z) == "number") then return nil end
    return u
end

local function actor_state(actor)
    local ok, at = pcall(function() return actor:K2_GetActorLocation() end)
    if not (ok and at) then return nil end
    local rok, prot = pcall(function() return actor:K2_GetActorRotation() end)
    local vok, vel = pcall(function() return actor:GetVelocity() end)
    local falling = false
    pcall(function() falling = actor.CharacterMovement:IsFalling() end)
    return at, (rok and prot) or { Pitch = 0, Yaw = 0, Roll = 0 }, (vok and vel) or { X = 0, Y = 0, Z = 0 }, falling
end

--- Values that change rarely, read once a second: the camera's near plane and fov axis, the pawn's capsule.
local function refresh_cache(now, pcm, pawn)
    if now - cache.at < 1 then return end
    cache.at = now
    cache.horizontal, cache.aspect, cache.near, cache.ortho = true, 0, 0, false
    pcall(function()
        local c = pc.Player.AspectRatioAxisConstraint -- 0 MaintainYFOV, 1 MaintainXFOV, 2 MajorAxisFOV
        cache.horizontal = c ~= 0
    end)
    pcall(function()
        local pov = pcm.CameraCachePrivate.POV
        if pov.bConstrainAspectRatio then cache.aspect = pov.AspectRatio end
        if pov.PerspectiveNearClipPlane and pov.PerspectiveNearClipPlane > 0 then cache.near = pov.PerspectiveNearClipPlane end
        cache.ortho = pov.ProjectionMode == 1 -- ECameraProjectionMode::Orthographic
    end)
    -- no per-camera near plane (the POV's is <= 0: "use the engine's"): the engine's own, UEngine::NearClipPlane - a
    -- project setting (Unreal's default 10 cm, which the add-on assumes when told nothing). The add-on turns the game's
    -- depth buffer into metres with it, so a game drawing with a 1 cm near plane read every wall ~10x further than it
    -- is and she showed through all of them (Mecha Chameleon: depth bands every few cm).
    if cache.near <= 0 then
        pcall(function()
            if not (cache.engine and cache.engine:IsValid()) then cache.engine = FindFirstOf("Engine") end
            local n = cache.engine.NearClipPlane
            if type(n) == "number" and n > 0 then cache.near = n end
        end)
    end
    if cache.near ~= cache.said_near then
        cache.said_near = cache.near
        -- (the engine's is its project setting: a game changing it at run time with r.SetNearClipPlane moves only the
        -- renderer's global, which nothing here can read - the add-on's DebugView 2 shows it: bands 1 m apart are right)
        log("the game's near plane: %s", cache.near > 0 and string.format("%.2f cm", cache.near) or "unknown (the add-on assumes 10 cm)")
    end
    cache.half_height = 0
    pcall(function() cache.half_height = pawn.CapsuleComponent:GetScaledCapsuleHalfHeight() end)
    local scale, crouched = nil, false
    pcall(function() scale = pawn.CapsuleComponent:K2_GetComponentScale().Z end)
    pcall(function() crouched = pawn.bIsCrouched == true end)
    cache.standing = M.standing(his_height, pawn, cache.half_height, scale, crouched)
    -- (his mesh is read again for another pawn or another standing height, never at a crouch)
    if cache.half_height > 0 and (cache.standing ~= cache.said_half or pawn ~= cache.tall_of) then
        cache.said_half, cache.tall_of = cache.standing, pawn
        -- his mesh's height (M.size_for): its LOCAL bounds, upright whatever the world's up (his actor's world bounds
        -- read 94698 cm on Astroneer's planet - a tilted box round components far from him), times its scale
        cache.tall = nil
        local how = "no mesh"
        if cache.mesh_classes == nil then
            cache.mesh_classes = {}
            for _, path in ipairs({ "/Script/Engine.SkeletalMeshComponent", "/Script/Engine.StaticMeshComponent" }) do
                local okF, cls = pcall(function() return StaticFindObject(path) end)
                if okF and live(cls) then cache.mesh_classes[#cache.mesh_classes + 1] = cls end
            end
        end
        pcall(function()
            local mesh, found = M.player_mesh(pawn, cache.mesh_classes)
            how = found
            if mesh == nil then return end
            local t, from = M.mesh_tall(mesh)
            how = found .. ", " .. from
            local sz, by = M.mesh_scale(mesh)
            how = string.format("%s, scale %.2f by %s", how, sz, by)
            local bones, top, n = M.skeleton_tall(mesh)
            if bones then how = string.format("%s; his skeleton %.0f cm to %s, of %d bones", how, bones * sz, top, n)
            else how = string.format("%s; his skeleton: %s", how, tostring(top)) end
            if t then how = string.format("%s; his box %.0f cm", how, t * sz) end
            cache.tall = M.his_height(t and t * sz, bones and bones * sz)
        end)
        log("the player's capsule: half height %.0f cm%s, his mesh %s tall (%s): her size x%.2f", cache.standing,
            crouched and " standing (he crouches)" or "", cache.tall and string.format("%.0f cm", cache.tall) or "unknown", how,
            M.size_for(cache.standing, cache.tall))
    elseif not (cache.half_height > 0) and pawn ~= cache.said_none then
        cache.said_none = pawn
        log("the player has no capsule to read: her size stays")
    end
end

--- Is the game paused (its pause menu)? Read ten times a second: she hides as the menu opens. GameplayStatics'
--- IsGamePaused, a UFunction in every UE4/UE5 - APlayerController's own IsPaused is plain C++, not callable from
--- here (UE 5.6 live: "attempt to call a TrivialObject value"). A read that fails says so once and counts as running.
local function paused(now)
    if now - cache.paused_at < 0.1 then return cache.paused end
    cache.paused_at = now
    local ok, value = pcall(function() return UEHelpers.GetGameplayStatics():IsGamePaused(pc) end)
    if not ok and not cache.pause_warned then
        cache.pause_warned = true
        log("cannot read the game's pause (she stays out in its pause menu): %s", tostring(value))
    end
    cache.paused = ok and value == true
    return cache.paused
end

--- A line trace straight down at (x, y) from top to bottom (cm): the height it hits, or nil. The player's pawn is the
--- world context and is ignored. A game where the call fails says so once and is not traced again.
local tracer, tracer_pawn = nil, nil
local function trace_down(pawn)
    if tracer_pawn == pawn and tracer ~= nil then return tracer end
    tracer_pawn = pawn
    -- (x, y, top, bottom: her frame's - M.frame, read at each call - the ray along its ez, the height it hits in it)
    tracer = function(x, y, top, bottom)
        if trace_broken then return nil end
        local F = M.frame
        local hit = {}
        local ax, ay, az = M.to_world(F, x, y, top)
        local bx, by, bz = M.to_world(F, x, y, bottom)
        local ok, did = pcall(function()
            return kismet:LineTraceSingle(pawn, { X = ax, Y = ay, Z = az }, { X = bx, Y = by, Z = bz }, M.TRACE_CHANNEL, false, { pawn }, 0, hit,
                true, NO_COLOR, NO_COLOR, 0.0)
        end)
        if not ok then
            trace_broken = true
            log("cannot trace the ground (she stands on the player's ground): %s", tostring(did))
            return nil
        end
        if did ~= true then return nil end
        local point = hit.ImpactPoint or hit.Location
        local z = point ~= nil and point.Z or nil
        if F == nil or type(z) ~= "number" then return type(z) == "number" and z or nil end
        if type(point.X) ~= "number" or type(point.Y) ~= "number" then return nil end
        local _, _, lz = M.to_local(F, point.X, point.Y, z)
        return lz
    end
    return tracer
end

--- The look from his camera (lx, ly, lz, her frame's) to a point: false when something of the level stands between, the
--- pawn itself aside; true when nothing does, when the camera is inside something, or when the trace fails (trace_down
--- says so).
local look_skips_him, look_said, look_by = false, false, {} -- (look_by: which further looks have stopped one: said once)
local function look_from(pawn, lx, ly, lz)
    local skip = nil -- him, and what he holds (the actors he owns)
    return function(x, y, z)
        if trace_broken then return true end
        if skip == nil then
            skip = { pawn }
            pcall(function()
                pawn.Children:ForEach(function(_, held)
                    local a = held:get()
                    if #skip < 32 and valid(a) then skip[#skip + 1] = a end
                end)
            end)
        end
        local hit = {}
        local ax, ay, az = M.to_world(M.frame, lx, ly, lz)
        local bx, by, bz = M.to_world(M.frame, x, y, z)
        local function look(channel, complex)
            return kismet:LineTraceSingle(pawn, { X = ax, Y = ay, Z = az }, { X = bx, Y = by, Z = bz }, channel, complex,
                look_skips_him and { pawn } or skip, 0, hit, true, NO_COLOR, NO_COLOR, 0.0)
        end
        local clear, stopped = M.clear_sight(function(channel, complex)
            hit = {}
            local ok, did = pcall(look, channel, complex)
            if not ok and not look_skips_him then
                log("the look from his eyes, past the %d actors he holds, threw (%s): past him alone from now on", #skip - 1, tostring(did))
                look_skips_him, hit = true, {}
                ok, did = pcall(look, channel, complex)
            end
            if not ok and not look_said then
                look_said = true
                log("the look from his eyes threw (%s): she takes every place for one he sees", tostring(did))
            end
            if not ok then return nil end
            return did == true and not M.starts_inside(hit)
        end)
        if stopped ~= nil and stopped > 1 and not look_by[stopped] then
            look_by[stopped] = true
            log("something hides her that the plain look goes through: stopped by look %d of %d", stopped, #M.SIGHT_LOOKS)
        end
        return clear
    end
end

--- One capsule trace along the horizontal segment (x1,y1)-(x2,y2) at world Z `z` (her sweep height), on
--- M.TRACE_CHANNEL - the SAME channel the ground ray already uses, never an object-type query (see the
--- M.SWEEP_RADIUS comment above for why). `pawn` is the WorldContextObject, with bIgnoreSelf = true - the
--- player must never block her own sweep, and never only because he happens to be named in ActorsToIgnore
--- (passed empty here, {}). Returns: ok (the call did not throw), blocked (a clean blocking hit OR
--- bStartPenetrating - she must never read "clear" while already inside something), hit.Time (0..1, nil
--- without a hit or without ok). The one place AstraUE calls CapsuleTraceSingle; both the walking sweep below
--- and the placement sweep (M.follow's teleport branch) go through this, never a second call site.
local function trace_capsule(pawn, x1, y1, x2, y2, z, radius, half_height)
    local hit = {}
    local ok, did = pcall(function()
        return kismet:CapsuleTraceSingle(pawn, { X = x1, Y = y1, Z = z }, { X = x2, Y = y2, Z = z }, radius, half_height,
            M.TRACE_CHANNEL, false, {}, 0, hit, true, NO_COLOR, NO_COLOR, 0.0)
    end)
    if not ok then return false, false, nil, did end
    return true, did == true or hit.bStartPenetrating == true, hit.Time, nil
end

--- Her body against the world, horizontally: a capsule sweep between two XY points at her current feet
--- height (cm), through trace_capsule above. `half_height` (optional, cm - the followed pawn's own capsule
--- half-height, same as M.follow's own scale argument): fix #2's step allowance. Her swept capsule's BOTTOM
--- sits M.STEP_UP above her feet, not at them - centre Z = her feet + M.STEP_UP + sweep_half, sweep_half =
--- max(M.SWEEP_RADIUS, (M.SWEEP_BODY_HEIGHT * dscale - M.STEP_UP) / 2) - so a stair/kerb no taller than
--- M.STEP_UP sits entirely below the swept capsule and never blocks (Unreal's own CharacterMovement sweeps
--- with exactly this kind of MaxStepHeight allowance); a wall taller than that still fills the band and
--- blocks as before. The ground ray (M.update_ground, with its own, separate M.STEP_UP/M.OBJECT_BAND rule)
--- still decides her actual Z - this only keeps a step from reading as a wall to the HORIZONTAL sweep.
--- A game where the call fails disables collision-aware walking for the rest of the session (sweep_broken,
--- permanent - same shape as trace_broken/trace_down) and says so once; M.follow is then given `nil` for its
--- sweep argument, taking the plain straight step her gait gives, byte for byte the same as with no sweep at
--- all - not a softer, still-different fallback. UNVERIFIED: whether UE4SS's Lua reflection marshals CapsuleTraceSingle at
--- all (only LineTraceSingle is exercised anywhere in this codebase or its installed UE4SS examples) - this is
--- exactly what the latch is for.
local sweeper, sweeper_pawn, sweeper_half, sweep_broken = nil, nil, nil, false
local function capsule_sweep(pawn, half_height)
    if sweep_broken then return nil end
    if M.frame ~= nil then return nil end -- her own frame: the world-upright capsule would lie across a tilted ground
    local dscale = (half_height and half_height > 0) and (half_height / M.REF_HALF_HEIGHT) or 1.0
    local sweep_half = math.max(M.SWEEP_RADIUS, (M.SWEEP_BODY_HEIGHT * dscale - M.STEP_UP) / 2)
    local center = M.STEP_UP + sweep_half
    if sweeper_pawn == pawn and sweeper_half == sweep_half and sweeper ~= nil then return sweeper end
    sweeper_pawn, sweeper_half = pawn, sweep_half
    -- `radius`: a slimmer body than hers (a look along his trail); `height`: not her body but a ball of that radius, that
    -- high above her feet (feeling a wall)
    sweeper = function(x1, y1, x2, y2, radius, height)
        radius = radius or M.SWEEP_RADIUS
        local ok, blocked, time, err = trace_capsule(pawn, x1, y1, x2, y2, her.z + (height or center), radius, height and radius or sweep_half)
        if not ok then
            sweep_broken = true
            log("cannot sweep for collision (she walks through walls as before): %s", tostring(err))
            return false
        end
        return blocked, time
    end
    return sweeper
end

--- A long-range steering hint from the game's navmesh (optional, best-effort - never required; see
--- M.nav_goal). Re-asked at most every NAV_EVERY seconds (M.nav_due), never per frame: a synchronous path
--- query is comparatively expensive and only needs to be roughly right. UNVERIFIED: whether
--- NavigationSystemV1's CDO is reachable (StaticFindObject on its default object) and its
--- FindPathToLocationSynchronously is callable through UE4SS the same general way KismetSystemLibrary/
--- GameplayStatics already are in this codebase - and whether either game even carries a baked NavMesh at all
--- (plausible for a scripted first-person game with no AI; a missing NavMesh answers invalid/empty every time,
--- handled the same as the call itself being missing - never a hard dependency). A throw disables it for the
--- session (nav_broken, permanent) and `nil` is given to M.follow from then on - unchanged from today.
local navsys, nav_broken, nav_at, nav_points = nil, false, nil, nil
local function nav_update(pawn, fx, fy, fz, tx, ty, tz, now)
    if not M.NAV_QUERY then return nil end
    if M.frame ~= nil then return nil end -- her own frame: the navmesh answers in the world's
    if not M.nav_near(fx, fy, fz, tx, ty, tz) then
        nav_points = nil -- far from him (a new level: still where the last one left her): no query, no old path
        return nil
    end
    if nav_broken or not M.nav_due(nav_at, now) then return nav_points end
    nav_at = now
    if navsys == nil then
        local ok, found = pcall(function() return StaticFindObject("/Script/NavigationSystem.Default__NavigationSystemV1") end)
        if not ok or found == nil then
            nav_broken = true
            log("no navmesh query available (her route is the straight line to her spot, as before): %s", tostring(found))
            return nil
        end
        navsys = found
    end
    local ok, path = pcall(function()
        -- all FIVE parameters (UE4SS checks the arity): no pathfinding context actor, the default filter class
        return navsys:FindPathToLocationSynchronously(pawn, { X = fx, Y = fy, Z = fz }, { X = tx, Y = ty, Z = tz }, nil, nil)
    end)
    if not ok then
        nav_broken = true
        log("cannot query a path (her route is the straight line to her spot, as before): %s", tostring(path))
        return nil
    end
    if path == nil or path.PathPoints == nil then
        nav_points = nil
        return nil
    end
    local vok, is_valid = pcall(function() return path:IsValid() end)
    local pok, is_partial = pcall(function() return path:IsPartial() end)
    if not (vok and is_valid) or (pok and is_partial) then
        nav_points = nil
        return nil
    end
    local pts = {}
    for _, v in ipairs(path.PathPoints) do pts[#pts + 1] = { v.X, v.Y } end
    nav_points = pts
    return nav_points
end

--- The game's sun. UE4SS's FindAllOf walks every object (a hitch), so it is searched for only when there is none (then
--- after SUN_FIND_EVERY seconds, doubling up to SUN_FIND_MAX while there still is none), when the one found is gone (a
--- level change destroys it) or the player controller changed (a new level: the wait starts over) - never while the
--- one found is valid.
local function find_sun(now)
    local alive = false
    if sun.comp ~= nil then
        local ok, v = pcall(function() return sun.comp:IsValid() end)
        alive = ok and v == true
    end
    if alive and sun.world == pc then return sun.comp end
    if sun.world ~= pc then sun.wait = nil end
    if not alive and sun.comp == nil and sun.world == pc and now - sun.find_at < (sun.wait or M.SUN_FIND_EVERY) then return nil end
    sun.find_at, sun.world = now, pc
    local lights, found = {}, {}
    pcall(function()
        for _, c in ipairs(FindAllOf("DirectionalLightComponent") or {}) do
            if c:IsValid() then
                local l = { comp = c }
                pcall(function() l.name = c:GetFullName() end)
                pcall(function() l.intensity = c.Intensity end)
                pcall(function() l.affects = c.bAffectsWorld end)
                pcall(function() l.visible = c.bVisible end)
                -- UE5's name, then UE4's: a version lacking one throws on it, so each is read on its own
                pcall(function() l.atmosphere = c.bAtmosphereSunLight == true end)
                if not l.atmosphere then pcall(function() l.atmosphere = c.bUsedAsAtmosphereSunLight == true end) end
                lights[#lights + 1] = l
                found[#found + 1] = l
            end
        end
    end)
    local i = M.pick_sun(lights)
    sun.comp = i and lights[i].comp or nil
    sun.wait = sun.comp == nil and math.min((sun.wait or M.SUN_FIND_EVERY / 2) * 2, M.SUN_FIND_MAX) or nil
    local said = sun.comp and lights[i].name or "none"
    if said ~= sun.said then
        sun.said = said
        log("the game's sun: %s (%d directional lights)", said, #found)
    end
    return sun.comp
end

--- The light line for this moment (rate-limited), or "".
local function sun_line(now, pawn)
    if now - sun.sent_at < M.SUN_EVERY then return "" end
    sun.sent_at = now
    local comp = find_sun(now)
    if comp == nil or not comp:IsValid() then
        sun.comp = nil
        return ""
    end
    local ok, line = pcall(function()
        local rot = comp:K2_GetComponentRotation()
        local color = comp.LightColor or { R = 255, G = 255, B = 255 }
        local temperature = comp.bUseTemperature == true and comp.Temperature or nil
        -- how much of her does it reach? traces from her body toward it (the player ignored); a blocker within SUN_REACH: shade
        local fx, fy, fz = M.rotator_axes(rot.Pitch, rot.Yaw, rot.Roll)
        if not trace_broken then
            sun.reach = sun.reach or { lit = {}, next = 0 }
            sun.visible = M.sun_reach(sun.reach, her.x, her.y, her.z, M.body(her), function(ox, oy, oz)
                local cx, cy, cz = M.to_world(M.frame, her.x + ox, her.y + oy, her.z + oz)
                local from = { X = cx, Y = cy, Z = cz }
                local to = { X = from.X - fx * M.SUN_REACH, Y = from.Y - fy * M.SUN_REACH, Z = from.Z - fz * M.SUN_REACH }
                local tok, blocked = pcall(function()
                    return kismet:LineTraceSingle(pawn, from, to, M.TRACE_CHANNEL, false, { pawn }, 0, {}, true, NO_COLOR, NO_COLOR, 0.0)
                end)
                if tok then return blocked ~= true end
            end) or sun.visible
        end
        return M.light_line(rot, color, temperature, comp.Intensity, sun.visible, M.frame)
    end)
    if not ok then
        if not sun.warned then
            sun.warned = true
            log("cannot read the game's sun: %s", tostring(line))
        end
        sun.comp = nil
        return ""
    end
    return line
end

--- The game's own tan(half vertical fov) this frame: M.projected_tan_v through APlayerController::
--- ProjectWorldLocationToScreen (player-viewport-relative pixels), or nil - then she keeps the fov from its settings.
--- Two seconds without an answer (a game without the function, one that always says no, a long loading screen): it is
--- asked once a second from then on, until it answers again (said once per such stretch) - never given up for good,
--- since an alt-tab or a resolution change can make the call fail for a moment (review r2). An orthographic camera
--- (cache.ortho) is not asked at all: the measure is a pinhole's.
local function measured_tan_v(pc, loc, rot, now)
    if cache.ortho or now < cache.project_next then return nil end
    local fx, fy, fz, ux, uy, uz = M.rotator_axes(rot.Pitch, rot.Yaw, rot.Roll)
    local failed = false
    local function project(x, y, z)
        local screen = {}
        local ok, on = pcall(function() return pc:ProjectWorldLocationToScreen({ X = x, Y = y, Z = z }, screen, true) end)
        if not ok then
            failed, cache.project_error = true, on
            return nil
        end
        if on ~= true or type(screen.X) ~= "number" or type(screen.Y) ~= "number" then return nil end
        return screen.X, screen.Y
    end
    local t, across = M.projected_tan_v(project, loc.X, loc.Y, loc.Z, fx, fy, fz, ux, uy, uz)
    if t ~= nil then
        cache.project_misses, cache.said_no_projection = 0, false
        return t, across
    end
    cache.project_misses = cache.project_misses + 1
    if cache.project_misses >= 120 then
        cache.project_next = now + 1
        if not cache.said_no_projection then
            cache.said_no_projection = true
            log("the game does not say where it draws (%s): her fov comes from its settings, asked again once a second",
                failed and tostring(cache.project_error) or "no answer")
        end
    end
    return nil
end

--- The tick's step and her clock (seconds): the game's own frame time - GameplayStatics' GetWorldDeltaSeconds, the
--- world's step this frame, times the engine frames since the last step - where the engine counts its frames, else
--- the tick clock's own gap. Never the gap between our ticks while the frame time is there: polled every 4 ms (no
--- EngineTick) a tick lands anywhere in its frame, those gaps differ by up to 4 ms while the frames are even, and she
--- moved by uneven steps and shook - the shake seen in Cyberpunk (where the tick clock was
--- GetTickCount64 and its 15.6 ms steps). Her clock (`now` of M.follow and M.real_velocity) is the sum of the steps.
--- The third answer is the camera's clock (M.camera_line): the same steps in real seconds, the world's rate taken out;
--- nil when the game gave no step.
local game_now, step_frame, step_clock, delta_said = 0.0, nil, nil, false
local real_now = 0.0
local function frame_step(frame, now)
    local first = step_clock == nil
    local gap, frames = first and 0 or math.max(now - step_clock, 0), first and 1 or frame - step_frame
    step_clock, step_frame = now, frame
    if first then return 0, game_now end
    local step, real, told = gap, gap, false
    if frame_counter then
        local ok, d = pcall(function() return UEHelpers.GetGameplayStatics():GetWorldDeltaSeconds(pc) end)
        if ok and type(d) == "number" and d >= 0 and d < 1 then
            step, told = d * math.max(frames, 1), true
            local rated, rate = pcall(function() return UEHelpers.GetGameplayStatics():GetGlobalTimeDilation(pc) end)
            real = rated and type(rate) == "number" and rate > 0 and step / rate or step
        elseif not delta_said then
            delta_said = true
            log("no frame time from the game, her steps go by the tick clock: %s", tostring(d))
        end
    end
    game_now, real_now = game_now + step, real_now + real
    return math.min(step, 0.1), game_now, told and real_now or nil
end

local function tick()
    local t0 = os.clock()
    local now = t0
    if not kismet or not kismet:IsValid() then kismet = UEHelpers.GetKismetSystemLibrary() end
    open_pipe(now)
    -- one camera per engine frame (GFrameCounter; an engine without GetFrameCount: ours, one per tick)
    if frame_counter == nil then
        frame_counter = pcall(function() return kismet:GetFrameCount() end)
        log("frame counter: %s", frame_counter and "the engine's" or "AstraUE's own")
    end
    own_frame = own_frame + 1
    local frame = frame_counter and kismet:GetFrameCount() or own_frame
    if frame == last_frame then return end
    last_frame = frame
    -- no add-on (ReShade not there yet, or not installed): read and log the camera now and then, send nothing
    if not pipe and own_frame % 60 ~= 0 then return end
    if not valid(pc) and now >= next_find then
        next_find = now + 1
        pc = UEHelpers.GetPlayerController()
        if valid(pc) then log("player controller: %s", pc:GetFullName()) end
    end
    if not valid(pc) then
        log_no_camera(now, "no pc", nil, nil)
        send("V 0\n")
        unseen = true
        return
    end
    local pcm = pc.PlayerCameraManager
    if not valid(pcm) then
        log_no_camera(now, "no pcm", pc.Pawn, nil)
        send("V 0\n")
        unseen = true
        return
    end
    if not cache.said_pcm then
        cache.said_pcm = true
        log("camera manager: %s", class_name(pcm))
    end
    local pawn = pc.Pawn
    -- her follow-target: the Pawn, else the view target (GTA DE's Gameface never possesses one) - never a
    -- reason to withhold the camera: a camera manager alone is enough to keep her on screen
    local actor, vt = player_actor(pc, pcm, pawn)
    refresh_cache(now, pcm, pawn)
    if paused(now) then
        log_no_camera(now, "paused", pawn, vt)
        send("V 0\n")
        unseen = true
        return
    end

    local loc, rot, fov = pcm:GetCameraLocation(), pcm:GetCameraRotation(), pcm:GetFOVAngle()
    -- the fov sent: the game's own projection, measured each frame (M.projected_tan_v); its settings only when it
    -- cannot answer (then GetFOVAngle on the axis its aspect-axis setting names, as before)
    local send_fov, send_horizontal = fov, cache.horizontal
    local tan_v, tan_h = measured_tan_v(pc, loc, rot, now)
    if tan_v ~= nil then
        send_fov, send_horizontal = math.deg(2 * math.atan(tan_v)), false
        if not cache.said_projection then
            cache.said_projection = true
            log("the game draws a %.1f degree vertical fov (GetFOVAngle %.1f, its aspect-axis setting reads %s)", send_fov, fov,
                cache.horizontal and "horizontal" or "vertical")
        end
    end
    local dt, her_now, real_clock = frame_step(frame, now)

    local source, p, tracer_actor
    if actor ~= nil then
        local at, prot, vel, falling = actor_state(actor)
        if at ~= nil then
            -- her frame follows his up (M.next_frame: the world's axes in every game whose up is +Z); a new one
            -- re-expresses her where she is (M.reframe), his pace starts over in it
            local hu = actor_up(actor)
            local hfx, hfy, hfz = M.rotator_axes(prot.Pitch or 0, prot.Yaw or 0, prot.Roll or 0)
            local half = cache.half_height or 0
            local F = M.next_frame(M.frame, at.X - (hu and hu.X or 0) * half, at.Y - (hu and hu.Y or 0) * half,
                at.Z - (hu and hu.Z or 1) * half, hu and hu.X, hu and hu.Y, hu and hu.Z)
            if F ~= M.frame then
                M.reframe(her, M.frame, F)
                if not rebase_pending then rebase_from = M.frame end
                rebase_pending = true
                if M.frame == nil then
                    log("his up is %.1f degrees off the world's (a planet?): she follows his own up from here",
                        M.angle_deg(F.ez[1], F.ez[2], F.ez[3], 0, 0, 1))
                end
                M.frame, frame_count, nav_points = F, frame_count + 1, nil
                his_motion, cam_motion = { actor = actor }, {}
            end
            if his_motion.actor ~= actor then his_motion = { actor = actor } end -- another actor: no speed from the switch
            local lx, ly, lz = M.to_local(F, at.X, at.Y, at.Z)
            local lvx, lvy = M.dir_to_local(F, vel.X or 0, vel.Y or 0, vel.Z or 0)
            local yaw = prot.Yaw
            if F ~= nil then
                local dx, dy = M.dir_to_local(F, hfx, hfy, hfz)
                yaw = math.deg(math.atan(dy, dx))
            end
            local vx, vy = M.real_velocity(his_motion, lx, ly, lvx, lvy, her_now)
            -- his feet under his middle along HIS up (M.head_of has why); in the world's axes straight down, as ever
            local px, py, pz, up = lx, ly, lz - half, nil
            if F ~= nil and hu ~= nil then
                local n = math.sqrt(hu.X * hu.X + hu.Y * hu.Y + hu.Z * hu.Z)
                if n > 1e-6 then
                    local ux, uy, uz = M.dir_to_local(F, hu.X / n, hu.Y / n, hu.Z / n)
                    px, py, pz, up = lx - ux * half, ly - uy * half, lz - uz * half, { ux, uy, uz }
                end
            end
            p = { x = px, y = py, z = pz, up = up, yaw = yaw, vx = vx, vy = vy, falling = falling,
                half_height = cache.half_height, standing = cache.standing, tall = cache.tall, view = rot.Yaw }
            source, tracer_actor = (actor == pawn and "pawn" or "view target"), actor
        else
            actor = nil -- stopped answering mid-frame (gone): fall through to the camera-only placement
        end
    end
    if actor == nil then
        -- no actor for the player at all: the camera stands for him - she is put near it (in front of it at a side,
        -- as near a Pawn) and walks with it, her ground traced from it. His pace: the camera's own movement (there is
        -- no actor to read one from). A third-person camera moves whenever the view only turns, and camera motion
        -- alone cannot tell an orbit round a still player from a player stepping sideways while the view turns (review
        -- r3 of 0.2.5: a two-ray pivot estimate failed both slow pans and strafing) - so this pace only counts as a walk
        -- past the higher CAMERA_WALKING (from_camera). A pawnless game wants a provider of its own (astra-gta-trilogy).
        -- (in her frame, when she has one: the camera stands for him in it; it never sets the frame)
        local cx, cy, cz = M.to_local(M.frame, loc.X, loc.Y, loc.Z)
        local cyaw = rot.Yaw
        if M.frame ~= nil then
            local fx, fy, fz = M.rotator_axes(rot.Pitch, rot.Yaw, rot.Roll)
            local dx, dy = M.dir_to_local(M.frame, fx, fy, fz)
            cyaw = math.deg(math.atan(dy, dx))
        end
        local vx, vy = M.real_velocity(cam_motion, cx, cy, nil, nil, her_now)
        p = { x = cx, y = cy, z = cz, yaw = cyaw, vx = vx, vy = vy, falling = false, from_camera = true }
        source, tracer_actor = "camera", pcm
    end
    -- his lens in her frame (she comes up to it while he is away)
    do
        local lx, ly, lz = M.to_local(M.frame, loc.X, loc.Y, loc.Z)
        local fx, fy, fz = M.rotator_axes(rot.Pitch or 0, rot.Yaw or 0, rot.Roll or 0)
        local dx, dy, dz = M.dir_to_local(M.frame, fx, fy, fz)
        p.lens = { x = lx, y = ly, z = lz, yaw = math.deg(math.atan(dy, dx)), pitch = math.deg(math.asin(clamp(dz, -1, 1))),
            tan_v = tan_v, tan_h = tan_h or (cache.horizontal and fov > 1 and fov < 170 and math.tan(math.rad(fov / 2)) or nil) }
        p.sees = look_from(tracer_actor, lx, ly, lz)
    end
    -- her route to him (M.follow steers only by the path's bends, the corners round what stands between them - her
    -- place beside him is her own)
    local nav = nav_update(tracer_actor, her.x, her.y, her.z, p.x, p.y, p.z, now)
    -- where her star comes back to a body (a new frame of hers since: the point is in the old one)
    if her.mode == "follow" or her.flying or (her.vanish_left or 0) > 0 then gather_until = now + 3 end
    if (now < gather_until or her.gather_left ~= nil) and not rebase_pending then p.gather = M.gather_look() end
    -- her size as the player set it: hers to multiply in from the first record on, and the add-on is told right before that
    -- placement. Every one before it is the add-on's to multiply, so she is on the screen at that size already: no easing
    local size = M.size_look()
    if size ~= nil and size ~= size_read then log("her size as the player set it: %.0f %%", size * 100) end
    size_read = size or size_read
    p.size, p.size_new = size_read, unseen or not size_told
    M.follow(her, p, dt, her_now, trace_down(tracer_actor), capsule_sweep(tracer_actor, p.standing or p.half_height), nav)
    M.seen_step(her, p, dt)
    if her.put_said then
        log("%s", her.put_said)
        her.put_said = nil
    end
    -- her teleport in a puff of smoke: her animation set throws it on these cues (astra-companion's teleport_* rows)
    local rests = M.rest_lines(her)
    if rests ~= "" then log("her rest: %s(he has been away %.0f s)", rests:gsub("T (%S+)\n", "%1 "), her.away_for or 0) end
    local cues = rests .. M.puff_lines(her, puffs_seen)
    if cues ~= "" then
        for token in cues:gmatch("T (teleport%S+)") do log("her teleport: %s at %.0f %.0f %.0f", token, her.x, her.y, her.z) end
    end
    -- his head in the same frame as her placement (after the F line, which makes the add-on forget the old frame's)
    local ex, ey, ez = M.to_local(M.frame, loc.X, loc.Y, loc.Z)
    local hx, hy, hz = M.head_of(p, ex, ey, ez, looks_at_him)
    looks_at_him = hx ~= nil
    if not looks_said[looks_at_him] then
        looks_said[looks_at_him] = true
        log("%s", looks_at_him and string.format("she looks at his head, %.0f cm over his feet", hz - p.z) or "she looks into the camera")
    end
    -- her placement first, then her cues (her puff in is thrown where this frame puts her), the camera last (the
    -- engine draws when the camera comes)
    if send("V 1\n" .. sun_line(now, tracer_actor) .. (rebase_pending and M.rebase_line(rebase_from, M.frame) or "") .. M.look_line(hx, hy, hz) ..
        M.cut_line(her, cuts_seen) .. (size_read ~= nil and not size_told and "Z 1\n" or "") .. M.avatar_line(her) .. cues ..
        M.camera_line(frame, loc, rot, send_fov, send_horizontal, cache.aspect, cache.near, M.frame, real_clock)) then
        stats.sent = stats.sent + 1
        rebase_pending, unseen, size_told = false, false, size_read ~= nil
    end
    stats.frames = stats.frames + 1
    stats.cost = stats.cost + (os.clock() - t0)
    if now - stats.logged_at >= 10 then
        stats.logged_at = now
        local t = her.trace or {}
        -- (the player and she are given in her frame; with one of her own, the log says so and the camera stays the world's)
        if M.frame ~= nil then
            log("her frame: his up %.3f %.3f %.3f at %.0f %.0f %.0f (%d frames so far)", M.frame.ez[1], M.frame.ez[2], M.frame.ez[3],
                M.frame.ox, M.frame.oy, M.frame.oz, frame_count)
        end
        log("frame %d  camera %.0f %.0f %.0f  pitch %.1f yaw %.1f roll %.1f  fov %.1f%s, drawn %s  %s %.0f %.0f %.0f%s %.0f cm/s  her %.0f %.0f %.0f %s %.0f cm/s, %d teleports  ground %s (%d traces, %d missed, %d objects, %d from higher)  collide %s (%d blocked, %d stuck)  %.3f ms/frame  her size x%.2f, his capsule %.0f of %.0f cm",
            frame, loc.X, loc.Y, loc.Z, rot.Pitch, rot.Yaw, rot.Roll, fov, cache.horizontal and "h" or "v",
            tan_v ~= nil and string.format("%.1fv", send_fov) or "not measured", source, p.x, p.y, p.z,
            p.falling and " (falling)" or "", math.sqrt(p.vx * p.vx + p.vy * p.vy), her.x, her.y, her.z, her.mode or "-", her.speed * 100,
            her.teleports or 0, t.z ~= nil and string.format("%.0f", t.z) or "the player's", t.traces or 0,
            t.misses or 0, t.objects or 0, t.risen or 0, sweep_broken and "off (threw)" or (capsule_sweep(tracer_actor, p.standing or p.half_height) and "on" or "off"),
            her.blocked_frames or 0, her.stuck_teleports or 0, stats.frames > 0 and stats.cost * 1000 / stats.frames or 0,
            M.body(her), cache.half_height or 0, cache.standing or 0)
        stats.frames, stats.cost = 0, 0
        if (her.watched or 0) - (stats.watched or 0) >= 20 then
            stats.watched = her.watched
            log("seen: off his picture or behind something %.0f%% of the %.0f s he stood, his view still, %.0f s at once at most (his view tilts %.0f degrees, the picture's half %.0f x %.0f)",
                100 * (her.off_view or 0) / her.watched, her.watched, her.off_most or 0, p.lens.pitch,
                math.deg(math.atan(p.lens.tan_h or 0)), math.deg(math.atan(p.lens.tan_v or 0)))
        end
    end
end

local function safe_tick()
    local ok, err = pcall(tick)
    if not ok then
        stats.errors = stats.errors + 1
        if stats.errors <= 5 or stats.errors % 1000 == 0 then log("error (%d): %s", stats.errors, tostring(err)) end
        pc = nil -- found again next second (a level change destroys it)
    end
end

if EngineTickAvailable then
    LoopInGameThreadAfterFrames(1, safe_tick)
    log("started: every engine frame (EngineTick)")
else
    LoopInGameThreadWithDelay(4, safe_tick) -- deduplicated by the frame counter
    log("started: EngineTick hook unavailable, polling every 4 ms on the game thread (ProcessEvent)")
end

return M -- (UE4SS ignores it; tests/astraue_tests.lua reads her frame, M.frame, through it)
