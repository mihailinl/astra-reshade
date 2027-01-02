// follow.hpp - Astra's follow brain for a game whose world is Z-up METRES and right-handed (x east, y north, z up):
// both REDengine 3 (The Witcher 3) and REDengine 4 (Cyberpunk 2077). A companion, not a shadow - the same brain as the
// Unity foundation's FollowBrain (astra-bepinex src/Astra.Unity/Follower.cs, 2026-12-02):
//   - while he stands, she stays where she is however he looks around, and every few seconds she strolls to a spot
//     near him (more often one he looks at), looks around, and turns back to him (roam_radius);
//   - when he walks off, she comes along BESIDE him, on the side she is on, sometimes a little ahead, sometimes a little
//     behind - never in his back, where a first-person player cannot see her; she paces him instead of chasing a point;
//   - she never comes closer than keep on her own (round him, not through him);
//   - she is put near him (beside him, a little ahead) when she is far, a floor apart, or has had no way for 2 s.
// Why (Cyberpunk, 2026-12-06): she always pressed up against the player: this brain was
// AstraUE's port - a spot 1.4 m behind and 0.9 m right of him that turned with his body, where she ran whenever he
// moved. What the game adds, as before: whether a spot is free (a parked car, a wall: free_spot_around), the way
// around what stands between her and her goal (find_way over his Trail), the ground under her. Raw facts out: her
// position, her facing, her velocity and speed - her animation set decides walk or run.
#pragma once

#include "rest.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace astra::follow
{
// the follow brain's numbers (metres, seconds): the Unity foundation's defaults (Settings.cs [Follow])
constexpr double KEEP = 1.6;          // her personal space: she never comes closer to him on her own
constexpr double FOLLOW_START = 3.5;  // how far he may walk off before she comes along
constexpr double ROAM_RADIUS = 5.0;   // how far from him she strolls on her own while he stands (0: she stays put)
constexpr double MAX_SPEED = 7.0;     // her top speed
constexpr double TELEPORT = 30.0;     // further than this from him: she is put beside him
constexpr double FLOOR_APART = 3.0;   // ...or a floor apart: over him or under him, steeper than any stair (45°), for
constexpr double FLOOR_FOR = 1.0;     // this long - on a stair she walks after him
constexpr double FLOORS_APART = 8.0;  // ...or this far up or down wherever he is
constexpr double WALKING = 0.8;       // he counts as going somewhere above this pace (m/s)...
constexpr double WALKING_FOR = 0.35;  // ...held this long (a step aside or a turn on the spot is not a walk)
constexpr double SAMPLE_EVERY = 0.15; // his pace from where he was at least this long ago, never frame to frame
constexpr double STROLL_ENDS = 0.5;   // held up this long on a stroll (Headway): it ends
constexpr double LOOKS_MOST = 0.5;    // s: she appears no later than this after she would have, seen or not (Player::looking)
constexpr double STUCK_TIME = 2.0;    // no way to her goal for this long (Player::way_stuck): she is put at her goal
constexpr double WAY_LONGER = 2.0;    // a way this many times TELEPORT: she is put beside him; a stroll's, this many times the
                                      // straight line (and a metre): it ends
constexpr double ROUND_MOVED = 0.3;   // m: he stands: how long the way to him is, is looked at anew when he has moved this far
constexpr double HOLD_AT = 0.15;      // m: this near the place a game holds her at she is there
constexpr double ROOM_WAITS = 15.0;   // s: the first time she waits this long for room for one of her size (a lift's ride),
constexpr double ROOM_LAST = 20.0;    // ...and past this, or with no floor even under him for so long, she is put where he is
constexpr double FLOORLESS = 3.0;
constexpr double GAP_MAX = 0.25, JUMP_SPEED = 40.0; // a caller's Motion: a hitch or a jump starts its measure over
// Her GAIT: how a person speeds up, slows down and turns - the same in every game (Unity's Follower.cs, AstraUE's
// main.lua). Why (2026-12-06): fallen behind, she sped up unnaturally fast, and to too high a speed - the old
// Unity law (his velocity + 1.2 x the gap, eased at 10 m/s²) took her from a stand to 7 m/s in 0.7 s.
constexpr double ACCEL = 1.5, ACCEL_PER = 0.22, ACCEL_TOP = 3.0; // m/s²: her speeding up at most - 1.5 + 0.22 per m/s
                                  // of the speed she is after, 3 at most: a walk picks up gently (2 m/s² toward a
                                  // brisk walk), a sprint after a runner harder (3: at 2 a sprinting V was 17 m off
                                  // before she matched him)...
constexpr double BRAKE = 4.5;     // m/s²: ...and slowing down (a person stops quicker than she sets off: a jog to a
                                  // stand in about a second - at 3 she ran 2.4 m on past him when he stopped)
constexpr double JERK_UP = 8.0, JERK_DOWN = 15.0; // m/s³: how fast that change comes in - gently as she sets off (no
                                  // jolt), quicker into a stop
constexpr double SEE_TAU = 0.2;   // s: his position as she walks with him - led by his eased pace, a game's centimetre
                                  // jitter of his body eased out (her place beside him swung with it: her heading
                                  // wobbled 27 °/s rms beside a walker in the model, follow_sim)
constexpr double RUN_OFF = 2.5;   // m/s: he runs off - she comes along at once, not only once he is follow_start away
constexpr double SPEED_TAU = 0.6; // s: the speed she wants is closed over about this long
constexpr double WAY_BRAKE = 14.0; // m/s²: ...and before a way point her arc would miss: round a gate's post, not through it
constexpr double TURN_BACK_AT = 1.2; // m/s: ...and to this before one behind her
constexpr double LATERAL = 4.0;   // m/s²: a turn at speed is an arc - her heading turns at most LATERAL / speed...
constexpr double TURN_MAX = 4.0;  // rad/s: ...and at most this (from a stand, she turns on the spot)
constexpr double PACE_TAU = 0.35; // s: his pace as she paces him - the SAMPLE_EVERY steps eased in (a step every
                                  // 0.15 s made her speed and heading twitch beside him: Cyberpunk,
                                  // 2026-12-06)
constexpr double CATCH_UP = 0.5;  // 1/s: behind her place beside him she goes this much faster per metre...
constexpr double CATCH_UP_BASE = 0.6, CATCH_UP_PER_PACE = 0.25, CATCH_UP_PER_M = 0.06, CATCH_UP_TOP = 2.0;
                                  // ...by at most 0.6 m/s + 25 % of his pace + 0.06 per metre past 3 m (2 at most):
                                  // a brisk walk after a walker, a jog after a runner - never a sprint to his heels
constexpr double ACROSS = 0.5;    // m: her place is a free spot this far aside of her line: she goes straight to it, along the
constexpr double BESIDE_HIM = 1.4; // line the game was asked about - while it is beside him, within this many of her distances
constexpr double WALK_UP = 0.55, WALK_UP_PER_M = 0.35, WALK_UP_NEAR = 0.45, WALK_UP_TOP = 1.7; // he stopped: she
                                  // walks up at 0.55 m/s, faster by 0.35 per metre past 0.45, a brisk walk at most
                                  // (her size 1, the same in every game)...
constexpr double WALK_UP_FAR = 6.0, WALK_UP_FAR_TOP = 3.8; // ...and further off than this faster again, a jog at most:
                                  // 18 m at the walk alone took her 14 s
constexpr double ARRIVE = 1.5;    // m/s²: she slows into where she stops, gently, from this far ahead
constexpr double VANISH = 0.12;   // s: a teleport's first puff covers her this long before she is put (the dress
                                  // smoke's own swap lead, astra-companion app/dress.rs)
constexpr double PUFF_DONE = 1.0; // s: after her second puff, its effect is let go (teleport_done)
// she means to go once she wants this fast (m/s); she stops below STOP_SNAP when she wants to stand
constexpr double SET_OFF = 0.05, STOP_SNAP = 0.02;
// Standing about and stopping, as the Unity foundation has them (StandLaw.cs, GaitLaw.cs):
constexpr double STROLL_SLOWEST = 0.90, STROLL_FASTEST = 1.10; // m/s, her size 1: a slow walk about a person who
                                  // stands, picked anew for each stroll (up to 1.3 some of them looked hurried)
constexpr double STAND_SHORTEST = 10, STAND_LONGEST = 20; // s: she has come to a stop, off a stroll or up to him: she
                                  // stands this long before the next stroll (at 3 to 8 she was hardly ever still)...
constexpr double ARRIVED_SHORTEST = 3, ARRIVED_LONGEST = 8; // ...and this long where she has just appeared
constexpr double STROLL_CLEAR = 0.2;       // m: a stroll's way keeps this far outside his personal space
constexpr double LOOK_BEFORE_STROLL = 1.2; // s: turned to him, she looks at him this long before she strolls off
constexpr double HARD_BRAKE = 9.0; // m/s²: braking at most this hard, and only to stand short of him
constexpr double SPACE_GIVE = 0.4; // m: a stop that has to be hard may carry her this far into his personal space
// A game filmed from behind the player (Player::has_lens): where she stops when he does.
constexpr double LENS_CLEAR = 1.1;    // m: a stop this near the camera is no stop: she goes on to his side
constexpr double LENS_SIDE = 75;      // degrees off the camera's line to him: beside him, a little further on, in the picture
constexpr double LENS_FAR = 5.0;      // m: put beside him as he ran (her set may carry her as a stream, which gathers
                                      // within 5 m of him), still further off when he stops: put at his side at once
constexpr double LENS_IN = 35;        // degrees off the camera's line to him: a stroll ends within it, in a 16:9 picture whole
constexpr double LENS_NEAR = 2.0;     // m: ...and no nearer the camera than this
constexpr double LENS_HIDES = 0.7;    // m to either side of the camera's line through him: past him he covers her there
constexpr double ROUND_STEP = 1.0, ROUND_LOOK = 0.25; // m, s: round him the game is asked about this much of her way, and has this long to say
constexpr double LENS_SETTLE = 0.2;   // s: ...once the game has said whether that place is free
constexpr double PI = 3.14159265358979323846;

/// He stands: how fast she walks up to her place `left` metres off (StandLaw.WalkUp of astra-bepinex, her size 1).
inline double walk_up(double left)
{
	const double near_him = std::min(WALK_UP_TOP, WALK_UP + WALK_UP_PER_M * std::max(0.0, left - WALK_UP_NEAR));
	return std::min(WALK_UP_FAR_TOP, near_him + WALK_UP_PER_M * std::max(0.0, left - WALK_UP_FAR));
}

/// What the game says about the player this frame (Z-up metres, degrees: yaw 0 = +X, 90 = +Y).
struct Player
{
	double x = 0, y = 0, z = 0;
	double yaw = 0;          // where he looks (his body, or his camera in first person): her strolls favour it
	double camera_dist = -1; // the camera's distance from his centre; < 0: unknown (kept for the callers' logs)
	// where the camera hangs, in a game filmed from behind him. Following him she comes from behind and stopped where it
	// hangs: her head filled the picture, or she stood out of it (The Witcher 3, 2.3-2.9 m behind him)
	bool has_lens = false;
	double lens_x = 0, lens_y = 0;
	// where she is put when she appears (the first time, too far, a floor apart): this far behind him (negative:
	// ahead) and this far to his side, on the side she was on (first person: in front at a side, or she appeared in his
	// back - PEAK, 2026-12-02)
	// 29.5° off straight ahead, 3.3 m: inside every first-person view with her puff around her (Unity's TrySpotNear
	// takes 40° at 2.55 m: Cyberpunk's view is 40° to its edge on foot, she and her puff appeared half off it,
	// 2026-12-06), and no nearer his line than KEEP - walking on, he passes her outside his personal space
	double back = -2.90, side = 1.64; // in a first-person view
	// the brain's numbers (an ini may change them)
	double keep = KEEP, follow_start = FOLLOW_START, roam_radius = ROAM_RADIUS, max_speed = MAX_SPEED;
	double teleport = TELEPORT; // further off than this she is put beside him
	bool off_ground = false;    // he jumps, falls or hangs on something: how high he is says nothing of a floor yet
	double run_off = RUN_OFF; // m/s: his pace above it is running off (above the game's ordinary pace of his)
	// > 0: he has only just set off, at no run, and is still within calm_far: she comes along no faster than this (m/s),
	// a walk; a trot once he has gone on for calm_for seconds, or is further off (0: at his pace at once)
	double calm = 0, calm_for = 1.4, calm_far = 5.5;
	// > 0: her top speed while he goes at no run and she is within far_off of him - a jog beside him, not a run to
	// catch him up (Unity's RunTop, 4); 0: max_speed
	double jog = 0, far_off = 10;
	// her size as the player set it (Sized::fit): what her own paces go by, and how much farther off she stands
	double pace_by = 1, wider = 1;
	double her_scale = 1; // ...and how big she is, 1: her usual size
	// her rests while he is away (rest.hpp). `rests`: her engine takes them. `rest_now`: nothing goes on that she would sit
	// through - a fight, a talk. His view, whosever eyes it is from: its bearing, how far up it looks, where from
	bool rests = false, rest_now = true;
	bool has_eye = false;
	double view = 0, tilt = 0, eye_x = 0, eye_y = 0, eye_z = 0;
	double half_tall = 0; // degrees from the middle of his picture to its lower edge; 0: not known
	double half_wide = 0; // ...and to its side
	bool sees_past_him = false; // a line from her to his eye never meets him in this game: she rests where nothing hides her
	bool waves = false;   // her engine takes `player_back`: she waves to him when he is back while she knocks
	double over = 1.25; // he outruns her top speed: she may go this much past it, to stay with him (1: never past it)
	// the game's word that her goal (nominal_spot) is blocked - a fence, a wall, a parked car - and where the nearest
	// free one is: she heads there instead
	bool looking = false; // the game has not said yet whether she can appear there (late.hpp): she waits, LOOKS_MOST at most
	bool has_free_spot = false;
	double free_x = 0, free_y = 0;
	// the game's word that where she stands NOW is blocked (inside a parked car, a wall): she leaves for a free spot
	bool her_blocked = false;
	bool has_out = false; // ...by the nearest free place to step out to (way_out), when the caller looked for one
	double out_x = 0, out_y = 0;
	// the game's word that the straight way from her to her goal (Her::goal_x/y, as step() left it) is blocked - a
	// fence, a wall, a car - and the point she heads for instead (a point of his trail, a corner around it): find_way
	bool has_way = false;
	double way_x = 0, way_y = 0;
	bool way_back = false; // it leads back the way she came: she stops at once, and coasts no farther into what is there
	// ...or that no way there was found for STUCK_TIME: she is put at her goal (as a game's companions are) rather than
	// walking through it; a stroll just ends
	bool way_stuck = false;

	// What only some games can say (behaviour/astra_behaviour.h); as it stands here it changes nothing.
	bool has_map = false; // it finds whole ways by a map of its own: how long hers to her goal is, and hers to him (0: straight)
	double way_left = 0, round = 0;
	bool round_known = false; // ...and whether the way to him has been looked at since he stopped
	bool held = false;        // it has something for her to do on her way (a door): she goes to (hold_x, hold_y) and stands there
	double hold_x = 0, hold_y = 0;
	bool barred = false;  // ...and it is a wall to her
	bool carried = false; // what she stands on moved her this frame: how far her own steps got her says nothing
	bool no_room = false; // there is no free place beside him at all
	bool no_floor = false; // ...nor a floor under him
	bool never_in_a_wall = false; // no free place: she is put where he is, not at her usual place in whatever is there
};

/// What she is doing.
enum class Mode
{
	Idle,   // standing about (turning to him, now and then off for a stroll)
	Follow, // coming along beside him, or walking up to where he stopped
	Roam,   // strolling to a spot near him
};

/// Held up: over the last seconds she meant to go, how far did her steps get her of the way they meant? (Unity's Headway;
/// a game that never stops her says she went all the way, and she never is.)
struct Headway
{
	static constexpr double SHARE = 0.25;  // less than this of the way she stepped is no headway...
	static constexpr double MEANING = 0.3; // m/s: ...as long as she wants to go this fast (below it she arrives or stands)
	static constexpr double LEAST = 0.1;   // m/s: stepping less, she turned on the spot
	static constexpr double LEAN = 0.5;    // m/s: up against something she leans into it at this and builds up no more
	static constexpr double BUCKET = 0.05; // s
	static constexpr int KEPT = 48;        // buckets: 2.4 s
	double span[KEPT] = {}, meant[KEPT] = {}, made[KEPT] = {};
	int newest = 0, n = 0;
	bool open = false;

	void reset() { n = 0, open = false; }
	/// One frame: she wanted to go at `want`, stepped (sx, sy), went (x, y).
	void add(double dt, double want, double sx, double sy, double x, double y, double metre)
	{
		if (want < MEANING * metre)
			return reset();
		if (!open)
			newest = (newest + 1) % KEPT, span[newest] = meant[newest] = made[newest] = 0, n = std::min(n + 1, KEPT), open = true;
		const double len = std::hypot(sx, sy);
		span[newest] += dt, meant[newest] += len;
		if (len > 1e-9)
			made[newest] += (x * sx + y * sy) / len;
		open = span[newest] < BUCKET;
	}
	bool held_up(double over, double metre) const
	{
		double t = 0, stepped = 0, got = 0;
		for (int i = 0; i < n && t < over; ++i)
		{
			const int k = (newest + KEPT - i) % KEPT;
			t += span[k], stepped += meant[k], got += made[k];
		}
		return t >= over && stepped > LEAST * metre * t && got < SHARE * stepped;
	}
};

/// Her state, owned by the caller, kept between frames.
struct Her
{
	bool placed = false;
	double x = 0, y = 0, z = 0, yaw = 0;
	double vx = 0, vy = 0, speed = 0; // what she did this frame (m/s)
	int teleports = 0;
	// where step() headed her last frame (her own position: she stands) - what a caller asks the game about: is the
	// straight way there clear?
	double goal_x = 0, goal_y = 0;

	Mode mode = Mode::Idle;
	// his pace: where he was at the last sample, how long ago, his velocity from it; how long he has walked
	bool has_sample = false;
	double sample_x = 0, sample_y = 0, sample_age = 0, pvx = 0, pvy = 0, walking = 0;
	double look_x = 0, look_y = 0; // where she looks while she stands: his position, smoothed
	// Idle: how long until she strolls; how long she keeps looking where she looks; turning to him now
	double idle_left = 3, look_around_left = 0;
	bool turning = false;
	double since_turned = 99;  // s since she last turned to him, standing
	bool bracing = false;      // halting to stand at the edge of his personal space
	double floor_apart = 0;    // s she has been a floor over him or under him
	bool trotting = false;     // he has gone on: she keeps his pace (Player::calm)
	// Roam: where to, how fast, for how long at most
	double roam_x = 0, roam_y = 0, roam_speed = 1.1, roam_left = 0;
	// Follow: the place beside him she keeps (angle off his heading, distance), re-picked every few seconds so she
	// drifts ahead and back like someone walking with him; the side she is on (+1: his right)
	double trip_angle = 75, trip_dist = 2.2, trip_left = 0, side = 1;
	uint32_t rng = 0x9E3779B9u;
	// his pace as she paces him: the samples eased in over PACE_TAU (pvx/pvy step every SAMPLE_EVERY); his position as
	// she walks with him (SEE_TAU)
	double rvx = 0, rvy = 0, hx = 0, hy = 0;
	// her gait: her travel heading (radians, x east), the rate her speed is changing at (m/s²)
	double heading = 0, acc = 0;
	// A TELEPORT in a puff of smoke: she vanishes where she stands (a puff out), and VANISH later she is put where she
	// goes (a puff in). The caller raises a token for each count that moved since the last frame - teleport_out,
	// teleport_in, teleport_done (PUFF_DONE after the puff in) - and her animation set throws the smoke,
	// the one she changes clothes in, where she vanishes and where she appears.
	int puffs_out = 0, puffs_in = 0, puffs_done = 0;
	double vanish_left = 0, done_left = 0; // > 0: under way
	double looked = 0; // how long she has waited for the game's word on where she appears
	bool tele_appear = false;              // put at the appear spot, worked out again at the moment she is put
	double tele_x = 0, tele_y = 0, tele_z = 0;
	bool put_running = false; // the last time she was put beside him he ran
	// Follow, he stands: the place at his side she goes to instead of stopping at the camera, kept while he stands there
	bool beside = false;
	double beside_x = 0, beside_y = 0, beside_him_x = 0, beside_him_y = 0, beside_for = 0;
	int round_by = 0;           // which side she goes round him (0: she does not), for how long, and whether the first was closed
	double round_for = 0;
	bool round_turned = false;
	bool held = false; // she stands where she was put to gather (Gather): no walk of hers until her engine is done
	bool let_go = false; // ...and it is, this frame: he walks on already, so she comes along at once
	rest::State rest;    // what she does while he is away
	Headway headway;
	double barred_for = 0; // s she has stood before what is a wall to her (Player::barred)
	// not in the world yet, and the game would rather wait than have her anywhere (arrive_anew): how long she has waited for
	// room, and how long he has had no floor under him
	bool arrives = false;
	double waited = 0, floorless = 0;
};

/// A floor that moves took what stands on it along (a ship, a lift): by (dx, dy, dz) where she stood, (ox, oy), and turned
/// `turn` degrees about there.
struct Carry
{
	double ox = 0, oy = 0, dx = 0, dy = 0, dz = 0, turn = 0;
	double c = 1, sn = 0;

	Carry() = default;

	Carry(double x, double y, double mx, double my, double mz, double turned)
		: ox(x), oy(y), dx(mx), dy(my), dz(mz), turn(turned), c(std::cos(turned * PI / 180.0)), sn(std::sin(turned * PI / 180.0))
	{
	}
	void point(double &x, double &y) const
	{
		const double ax = x - ox, ay = y - oy;
		x = ox + dx + ax * c - ay * sn, y = oy + dy + ax * sn + ay * c;
	}
	/// Where a point that is at (x, y) now was before it.
	void back(double &x, double &y) const
	{
		const double ax = x - ox - dx, ay = y - oy - dy;
		x = ox + ax * c + ay * sn, y = oy - ax * sn + ay * c;
	}
	void way(double &x, double &y) const
	{
		const double ax = x, ay = y;
		x = ax * c - ay * sn, y = ax * sn + ay * c;
	}
	/// This move and then that one, as one.
	Carry then(const Carry &next) const
	{
		double x = 0, y = 0;
		point(x, y), next.point(x, y);
		return { 0, 0, x, y, dz + next.dz, turn + next.turn };
	}
};

/// His trail: where he walked, a point every TRAIL_STEP metres, the newest TRAIL_MAX of them. He got through there, so
/// it is a way around what stands between her and her goal.
struct Trail
{
	static constexpr int MAX = 48;
	static constexpr double STEP = 0.7, JUMP = 10.0; // a step of his longer than JUMP: a fast travel, a load - started over
	static constexpr double CLIMB = 1.15, RISING = 1.0; // off the ground: steeper than any stair, and this fast (m/s)
	static constexpr double SETTLE = 0.35; // s: no longer rising or falling for this long, he stands (a jump's top is shorter)
	static constexpr double LEVEL = 0.5;   // m: ...on the ground he left, or a step off it
	double x[MAX] = {}, y[MAX] = {}, z[MAX] = {};
	int n = 0, head = 0; // head: where the next point goes
	int laid = 0;        // how many he has left in all
	bool off = false;    // he is off the ground
	double still = 0, was_x = 0, was_y = 0, was_z = 0;

	/// He is at (px, py, pz), `dt` later. A jump leaves no points; where he came down again the trail goes on, if she
	/// could walk there too (`clear`, as find_way's). What he climbed onto or over is not her way: started over there.
	template <class Clear>
	void add(double px, double py, double pz, double dt, Clear clear)
	{
		if (n)
		{
			const int last = (head + MAX - 1) % MAX;
			const double d = std::hypot(px - x[last], py - y[last]);
			const double rise = std::fabs(pz - was_z), run = std::hypot(px - was_x, py - was_y);
			const bool rising = rise > RISING * dt && rise > CLIMB * run;
			was_x = px, was_y = py, was_z = pz;
			if (d > JUMP)
				n = 0, off = false;
			else if (off || rising)
			{
				still = !off || rise > RISING * dt ? 0 : still + dt;
				off = still < SETTLE;
				if (off)
					return;
				if (std::fabs(pz - z[last]) > std::max(LEVEL, CLIMB * d) || !clear(x[last], y[last], z[last], px, py, pz))
					n = 0;
			}
			if (n && d < STEP)
				return;
		}
		was_x = px, was_y = py, was_z = pz;
		x[head] = px, y[head] = py, z[head] = pz;
		head = (head + 1) % MAX, ++laid;
		n = std::min(n + 1, MAX);
	}
	/// He rides on a floor that moved: where he walked on it went along.
	void carry(const Carry &by)
	{
		for (int i = 0; i < MAX; ++i)
			by.point(x[i], y[i]), z[i] += by.dz;
		by.point(was_x, was_y), was_z += by.dz;
	}
	/// The i-th point back from the newest (0: the newest).
	void at(int i, double &px, double &py, double &pz) const
	{
		const int k = (head + MAX - 1 - i) % MAX;
		px = x[k], py = y[k], pz = z[k];
	}
};

/// What find_way found.
enum class Way
{
	Straight, // the straight way to her goal is clear
	Around,   // it is not: (wx, wy) is the next point of a way around
	None,     // no way around was found
};

constexpr double ON_TRAIL = 0.5; // m: this near a point of his trail she is on it

/// Her way from (hx, hy, hz) to her goal (gx, gy, gz), for a game that can only say whether ONE straight line is clear
/// (`clear(x0, y0, z0, x1, y1, z1)`: a navmesh line test, rays at her knees and chest). The newest point of his trail
/// she sees, and if none, a corner around: a point 2, 4 or 6 m from her, ±25° ... ±135° off the straight way, that sees both her
/// and the goal; and if none, two corners, past the end of what stands between them (a parked car she stands beside,
/// him on its other side: no one point sees both). `keep` (when has_keep): the point she heads for now, kept while she still sees it - a way does not
/// flicker between two corners. At most `budget` line tests.
template <class Clear>
inline Way find_way(double hx, double hy, double hz, double gx, double gy, double gz, const Trail &trail, Clear clear, bool has_keep,
	double kx, double ky, double kz, double &wx, double &wy, int budget = 48)
{
	if (clear(hx, hy, hz, gx, gy, gz))
		return Way::Straight;
	--budget;
	if (has_keep && std::hypot(kx - hx, ky - hy) > 0.4 && budget-- > 0 && clear(hx, hy, hz, kx, ky, kz))
	{
		wx = kx, wy = ky;
		return Way::Around;
	}
	// his trail, newest first (the newest she sees is the furthest along); every other point, past the ones she is on.
	// A share of the budget: a full trail none of which she sees must leave the corners theirs.
	// On his trail herself she goes on along it: the next points one by one (at a gate's post the second one was hidden,
	// and she went back to one behind her, to and fro), and the ones he left before it are behind her
	int of_trail = budget / 4, on = trail.n;
	for (int i = trail.n - 1; i >= 0; --i)
	{
		double tx, ty, tz;
		trail.at(i, tx, ty, tz);
		if (std::hypot(tx - hx, ty - hy) < ON_TRAIL && std::fabs(tz - hz) < 1)
			on = i;
	}
	for (int i = 0; i < on && of_trail > 0; i += on - i <= 4 ? 1 : 2)
	{
		double tx, ty, tz;
		trail.at(i, tx, ty, tz);
		if (std::hypot(tx - hx, ty - hy) < 0.6)
			continue;
		--budget, --of_trail;
		if (clear(hx, hy, hz, tx, ty, tz))
		{
			wx = tx, wy = ty;
			return Way::Around;
		}
	}
	const double dx = gx - hx, dy = gy - hy, d = std::hypot(dx, dy);
	if (d < 1e-3)
		return Way::None;
	static const double kTurns[] = { 45, -45, 25, -25, 90, -90, 135, -135 };
	static const double kReach[] = { 2.0, 4.0, 6.0 };
	constexpr int kTwoCorners = 12; // left for the search past both ends
	for (double r : kReach)
		for (double t : kTurns)
		{
			if (budget < 2 + kTwoCorners)
				break;
			const double a = t * PI / 180.0, c = std::cos(a), sn = std::sin(a);
			const double cx = hx + (dx * c - dy * sn) / d * r, cy = hy + (dx * sn + dy * c) / d * r;
			--budget;
			if (clear(hx, hy, hz, cx, cy, hz) && budget-- > 0 && clear(cx, cy, hz, gx, gy, gz))
			{
				wx = cx, wy = cy;
				return Way::Around;
			}
		}
	static const double kAside[] = { 2.0, -2.0, 3.5, -3.5, 5.0, -5.0 };
	for (double r : kAside)
	{
		if (budget < 1)
			return Way::None;
		const double ox = -dy / d * r, oy = dx / d * r;
		--budget;
		if (!clear(hx, hy, hz, hx + ox, hy + oy, hz))
			continue;
		if (budget < 2)
			return Way::None;
		budget -= 2;
		if (clear(hx + ox, hy + oy, hz, gx + ox, gy + oy, gz) && clear(gx + ox, gy + oy, gz, gx, gy, gz))
		{
			wx = hx + ox, wy = hy + oy;
			return Way::Around;
		}
	}
	return Way::None;
}

/// Where she steps out to from a car she touches or a wall: the nearest place around her that is free and that she can
/// walk straight to; of those as near, the one nearer her goal. From a car's edge she took too close (no line is clear
/// from inside it): the nearest free place within a step. false: there is none.
template <class Free, class Clear>
inline bool way_out(const Her &s, Free is_free, Clear clear, double &x, double &y)
{
	static const double kReach[] = { 0.4, 0.8, 1.3 };
	for (bool inside : { false, true })
		for (double r : kReach)
		{
			if (inside && r > 1)
				break;
			double best = 1e18;
			for (int i = 0; i < 8; ++i)
			{
				const double a = i * PI / 4, cx = s.x + r * std::cos(a), cy = s.y + r * std::sin(a);
				const double left = std::hypot(s.goal_x - cx, s.goal_y - cy);
				if (left < best && is_free(cx, cy) && (inside || clear(s.x, s.y, cx, cy)))
					best = left, x = cx, y = cy;
			}
			if (best < 1e18)
				return true;
		}
	return false;
}

/// His velocity measured from his own displacement over real time (averaged over ~50 ms).
struct Motion
{
	bool has = false, has_v = false;
	double x = 0, y = 0, t = 0, vx = 0, vy = 0;

	void sample(double px, double py, double now)
	{
		if (has)
		{
			const double gap = now - t;
			if (gap <= 0)
				return;
			const double ux = (px - x) / gap, uy = (py - y) / gap;
			if (gap > GAP_MAX || ux * ux + uy * uy > JUMP_SPEED * JUMP_SPEED)
				has_v = false;
			else
			{
				const double k = std::min(1.0, gap * 20);
				if (!has_v)
					vx = ux, vy = uy, has_v = true;
				else
					vx += (ux - vx) * k, vy += (uy - vy) * k;
			}
		}
		x = px, y = py, t = now, has = true;
	}
	double speed() const { return has_v ? std::sqrt(vx * vx + vy * vy) : 0.0; }
};

inline double wrap180(double a)
{
	a = std::fmod(a + 180.0, 360.0);
	if (a < 0)
		a += 360.0;
	return a - 180.0;
}

/// Turn `from` toward `to` (degrees) by at most `step`.
inline double turn(double from, double to, double step)
{
	const double d = wrap180(to - from);
	if (std::fabs(d) <= step)
		return to;
	return from + (d > 0 ? step : -step);
}

inline double rand01(Her &s)
{
	uint32_t x = s.rng ? s.rng : 0x9E3779B9u;
	x ^= x << 13, x ^= x >> 17, x ^= x << 5;
	s.rng = x;
	return (x >> 8) * (1.0 / 16777216.0);
}
inline double range(Her &s, double a, double b) { return a + rand01(s) * (b - a); }

/// His pace (m/s), as step() last measured it.
inline double pace(const Her &s) { return std::hypot(s.pvx, s.pvy); }

/// The speed she slows into a stop `left` metres on at: ARRIVE's, begun her gait's own lag (SPEED_TAU) earlier - from
/// the plain ARRIVE law she still walked ~0.7 m/s where a stroll ended and ran 0.3-0.5 m past it (2026-12-06).
inline double arrive_speed(const Her &s, double left)
{
	return std::sqrt(2 * ARRIVE * std::max(0.0, left - s.speed * SPEED_TAU));
}

/// Where she appears beside him (Player::back, side on the side she was on).
inline void appear_spot(const Her &s, const Player &p, double &x, double &y)
{
	const double yr = p.yaw * PI / 180.0;
	const double fx = std::cos(yr), fy = std::sin(yr);
	const double rx = fy, ry = -fx; // right-handed, Z up: the right of (fx, fy)
	const double side = s.side < 0 ? -1.0 : 1.0;
	x = p.x - fx * p.back + rx * p.side * side;
	y = p.y - fy * p.back + ry * p.side * side;
}

/// His heading as she walks with him (unit): his eased pace's, or the last sample's while that is still small.
inline void his_heading(const Her &s, double &dx, double &dy)
{
	const double r = std::hypot(s.rvx, s.rvy), v = std::hypot(s.pvx, s.pvy);
	if (r > 0.3)
		dx = s.rvx / r, dy = s.rvy / r;
	else if (v > 1e-6)
		dx = s.pvx / v, dy = s.pvy / v;
	else
		dx = 1, dy = 0;
}

/// How near him she stops when he stands (just outside the place she keeps while walking with him).
inline double stop_at(const Her &s) { return s.trip_dist + 0.5; }

/// Her goal as the brain computes it from what it knew last frame (before the game's free-spot word): a caller that
/// asks the game whether the spot is free asks about this one. Standing about, it is where she stands.
inline void nominal_spot(const Her &s, const Player &p, double &x, double &y)
{
	if (!s.placed || (s.vanish_left > 0 && s.tele_appear))
	{
		appear_spot(s, p, x, y);
		return;
	}
	switch (s.mode)
	{
	case Mode::Follow:
	{
		const double v = pace(s);
		if (v >= WALKING)
		{
			// beside him: his heading turned by the trip's angle toward her side (+: his right, clockwise from above)
			const double a = -s.side * s.trip_angle * PI / 180.0, c = std::cos(a), sn = std::sin(a);
			double dx, dy;
			his_heading(s, dx, dy);
			x = s.hx + (dx * c - dy * sn) * s.trip_dist;
			y = s.hy + (dx * sn + dy * c) * s.trip_dist;
			return;
		}
		if (s.beside)
		{
			x = s.beside_x, y = s.beside_y;
			return;
		}
		const double ox = s.x - p.x, oy = s.y - p.y, d = std::hypot(ox, oy);
		if (d < 1e-3)
		{
			appear_spot(s, p, x, y);
			return;
		}
		x = p.x + ox / d * stop_at(s), y = p.y + oy / d * stop_at(s);
		return;
	}
	case Mode::Roam:
		x = s.roam_x, y = s.roam_y;
		return;
	case Mode::Idle:
		break;
	}
	x = s.x, y = s.y;
}

/// For a game that can only say whether ONE spot is free (a car parked there, a wall): the nearest free spot around him
/// - her nominal offset turned by ±30°, ±60° ... 180° about him, at its own distance, then nearer, then further - the
/// first one `is_free(x, y)` accepts. false: none is (she keeps her nominal spot).
template <class Free>
inline bool free_spot_around(const Her &s, const Player &p, Free is_free, double &x, double &y)
{
	double nx, ny;
	nominal_spot(s, p, nx, ny);
	const double ox = nx - p.x, oy = ny - p.y;
	// a big Astra stands far off, and there is a wall before that place: the one of her usual size, on his side of it - one
	// behind it would send her the way round into the next room
	// (the first time she waits for room of her size, and then comes nearer only behind him, where she does not fill his view)
	if (!s.placed && s.arrives && p.wider > 1)
	{
		for (double t : { 180.0, 150.0, -150.0, 120.0, -120.0 })
		{
			const double a = (p.yaw + t) * PI / 180.0, d = std::hypot(ox, oy) / p.wider;
			if (s.waited >= ROOM_WAITS && is_free(p.x + std::cos(a) * d, p.y + std::sin(a) * d))
			{
				x = p.x + std::cos(a) * d, y = p.y + std::sin(a) * d;
				return true;
			}
		}
	}
	else if (p.wider > 1 && is_free(p.x + ox / p.wider, p.y + oy / p.wider))
	{
		x = p.x + ox / p.wider, y = p.y + oy / p.wider;
		return true;
	}
	static const double kTurns[] = { 0, 30, -30, 60, -60, 90, -90, 120, -120, 150, -150, 180 };
	static const double kScales[] = { 1.0, 0.7, 1.4 };
	for (double t : kTurns)
	{
		const double r = t * PI / 180.0, c = std::cos(r), sn = std::sin(r);
		for (double sc : kScales)
		{
			if (t == 0 && sc == 1.0)
				continue; // the nominal spot itself: the caller found it blocked
			const double cx = p.x + (ox * c - oy * sn) * sc, cy = p.y + (ox * sn + oy * c) * sc;
			if (is_free(cx, cy))
			{
				x = cx, y = cy;
				return true;
			}
		}
	}
	return false;
}

/// She stops where she is and stands about (a car she got out of, a game's own pause of her).
inline void halt(Her &s)
{
	s.rest.drop();
	s.vx = s.vy = s.speed = 0;
	s.mode = Mode::Idle;
	s.turning = false;
	s.idle_left = range(s, ARRIVED_SHORTEST, ARRIVED_LONGEST);
	s.look_around_left = 0;
}

inline void begin_idle(Her &s, bool look_around)
{
	s.rest.drop();
	s.mode = Mode::Idle;
	s.turning = false;
	s.idle_left = range(s, STAND_SHORTEST, STAND_LONGEST);
	s.look_around_left = look_around ? range(s, 0.8, 2.5) : 0;
}

/// A new place beside him: 50° (a little ahead) to 105° (a little behind) off his heading, between her personal space
/// and 70% of the way to follow_start; kept 3 to 7 s.
inline void pick_trip(Her &s, const Player &p)
{
	const double nearer = std::max(p.keep * 1.15, 1.0);
	const double further = std::max(nearer + 0.3, p.keep + (p.follow_start - p.keep) * 0.7);
	s.trip_angle = range(s, 50, 105);
	s.trip_dist = range(s, nearer, further);
	s.trip_left = range(s, 3, 7);
}

/// A stroll's end the player sees, not behind his own back, its straight way not past the lens: in a game filmed from behind him, every sixth
/// moment of his standing she was out of the picture, strolled off behind the camera (The Witcher 3).
inline bool stroll_in_picture(const Her &s, const Player &p, double x, double y)
{
	const double lx = p.x - p.lens_x, ly = p.y - p.lens_y, l = std::hypot(lx, ly);
	if (!p.has_lens || l < LENS_CLEAR) // on his own eyes, or pressed to his back by a wall: nothing to go by
		return true;
	const double dx = x - p.lens_x, dy = y - p.lens_y, d = std::hypot(dx, dy);
	if (d < LENS_NEAR || (dx * lx + dy * ly) / (d * l) < std::cos(LENS_IN * PI / 180.0))
		return false;
	// (measured at his depth; she often stood where he hid her, The Witcher 3)
	const double along = (dx * lx + dy * ly) / l;
	if (along > l && std::fabs(dx * ly - dy * lx) / along < LENS_HIDES)
		return false;
	const double sx = x - s.x, sy = y - s.y;
	const double u = std::clamp(((p.lens_x - s.x) * sx + (p.lens_y - s.y) * sy) / std::max(sx * sx + sy * sy, 1e-6), 0.0, 1.0);
	return std::hypot(s.x + sx * u - p.lens_x, s.y + sy * u - p.lens_y) >=
		std::min(std::hypot(s.x - p.lens_x, s.y - p.lens_y), LENS_CLEAR) - 0.05;
}

/// How far to a side of his view she is in his picture, whole (degrees).
inline double picture_side(const Player &p)
{
	const double part = std::atan(rest::PICTURE * std::tan(std::min(p.half_wide, 85.0) * PI / 180.0)) * 180.0 / PI;
	return p.half_wide > 0 ? std::clamp(part, rest::PICTURE_LEAST, rest::PICTURE_MOST) : LENS_IN;
}

/// How far to a side of his view (x, y) is (degrees), through whosever eyes it is.
inline double off_view(const Player &p, double x, double y)
{
	return p.has_eye ? std::fabs(wrap180(std::atan2(y - p.eye_y, x - p.eye_x) * 180.0 / PI - p.view)) : 0;
}
inline bool in_picture(const Player &p, double x, double y) { return off_view(p, x, y) <= picture_side(p); }

/// She is not where he looks: half way from where her strolls end to the picture's edge (at one line, his breath moved it
/// past her and back).
inline bool off_picture(const Her &s, const Player &p)
{
	const double side = picture_side(p);
	return off_view(p, s.x, s.y) > std::max((side + p.half_wide) / 2, side + 2);
}
/// ...and he has stood so long, looking one way: she comes into it.
inline bool out_of_picture(const Her &s, const Player &p) { return s.rest.watched() && off_picture(s, p); }

/// She stands between the lens and him: every way into the picture leads through his personal space.
inline bool at_his_lens(const Her &s, const Player &p)
{
	return p.has_lens && std::hypot(s.x - p.lens_x, s.y - p.lens_y) < LENS_CLEAR && std::hypot(p.x - p.lens_x, p.y - p.lens_y) >= LENS_CLEAR;
}

/// (x, y) is a step toward his picture where none leads straight into it: nearer it, or, from before his lens, aside.
inline bool round_him(const Her &s, const Player &p, double x, double y)
{
	if (at_his_lens(s, p))
		return std::hypot(x - p.lens_x, y - p.lens_y) >= LENS_CLEAR && std::hypot(x - p.x, y - p.y) <= p.keep + 2;
	return off_view(p, x, y) <= off_view(p, s.x, s.y) - 20;
}

/// A spot to stroll to: around him, out of his personal space, within roam_radius, more often where he looks (60%:
/// within 75° of it), at least 1.5 m from where she stands, in the picture (stroll_in_picture). While he stands and looks
/// one way it is in his picture, from the first moment on: one begun before rest::WATCHES led her behind his back, and she
/// was out of it for 22 s. From there, with him in between, she comes round him first.
/// Whether it is free and how to get there is the game's word (has_free_spot, find_way) on the next frames, as for any
/// goal of hers.
inline bool pick_roam(Her &s, const Player &p)
{
	const double nearer = std::max(p.keep * 1.2, 1.0);
	if (p.roam_radius <= nearer)
		return false;
	const bool calm = s.rest.away_for > 0 && p.has_eye, out = calm && off_picture(s, p);
	s.rest.into = out_of_picture(s, p) ? s.rest.into + 1 : 0;
	const bool framed = calm && s.rest.into <= rest::PICTURE_TRIES;
	const bool stuck = (framed && out) || at_his_lens(s, p); // (or none in it she can walk straight to)
	const double side = picture_side(p);
	const int tries = stuck ? 200 : framed ? 80 : p.has_lens ? 40 : 12;
	for (int i = 0; i < tries; ++i)
	{
		const bool round = stuck && i >= tries / 2;
		const double a = framed && !p.has_lens && !round ? (p.view + range(s, -side, side)) * PI / 180.0 :
			(p.yaw + (rand01(s) < 0.6 ? range(s, -75, 75) : range(s, -180, 180))) * PI / 180.0;
		const double r = range(s, nearer, p.roam_radius);
		const double x = p.x + std::cos(a) * r, y = p.y + std::sin(a) * r;
		if (std::hypot(x - s.x, y - s.y) < 1.5)
			continue;
		// round him, not through him: a stroll whose straight way passes inside his personal space is another stroll
		// (Unity's capsule slid round his collider; here nothing stands for him)
		const double sx = x - s.x, sy = y - s.y, sl = sx * sx + sy * sy;
		const double u = std::clamp(((p.x - s.x) * sx + (p.y - s.y) * sy) / std::max(sl, 1e-6), 0.0, 1.0);
		if (std::hypot(s.x + sx * u - p.x, s.y + sy * u - p.y) < std::min(std::hypot(s.x - p.x, s.y - p.y), p.keep + STROLL_CLEAR) - 0.05)
			continue;
		if (round)
		{
			if (!round_him(s, p, x, y))
				continue;
		}
		else if (!stroll_in_picture(s, p, x, y) || (framed && !in_picture(p, x, y)))
			continue;
		s.roam_x = x, s.roam_y = y;
		s.roam_speed = range(s, STROLL_SLOWEST, STROLL_FASTEST) * p.pace_by;
		s.roam_left = std::max(10.0, 1.5 * std::hypot(x - s.x, y - s.y) / s.roam_speed + 4); // a long one ends there too
		return true;
	}
	return false;
}

/// She strolls off, or, with nowhere to go, stands on a little.
inline void stroll(Her &s, const Player &p)
{
	if (pick_roam(s, p))
		s.mode = Mode::Roam;
	else
		s.idle_left = range(s, 1, 2.5);
}

/// The game found her a place to rest at: she walks there.
inline void rest_take(Her &s, const Player &p, const rest::Place &to)
{
	rest::State &r = s.rest;
	if (r.phase != rest::Phase::Look)
		return;
	if (to.kind == rest::Kind::Camera)
		r.own = rest::OWN_EVERY / r.haste, r.visit_since = -1;
	r.to = to, r.phase = rest::Phase::Walk;
	s.mode = Mode::Roam;
	s.roam_x = to.round ? to.by_x : to.x, s.roam_y = to.round ? to.by_y : to.y;
	s.roam_speed = range(s, STROLL_SLOWEST, STROLL_FASTEST) * p.pace_by;
	const double way = std::hypot(s.roam_x - s.x, s.roam_y - s.y) + std::hypot(to.x - s.roam_x, to.y - s.roam_y);
	s.roam_left = (to.round ? 1.5 : 1.0) * way / s.roam_speed + 4;
}

/// There is none: she strolls.
inline void rest_none(Her &s, const Player &p)
{
	if (s.rest.phase != rest::Phase::Look)
		return;
	s.rest.phase = rest::Phase::None;
	stroll(s, p);
}

/// A stroll is due: what she takes up instead, if anything (AstraUE's pick_rest). True: no stroll now.
inline bool rest_due(Her &s, const Player &p, double dt)
{
	rest::State &r = s.rest;
	if (r.phase == rest::Phase::Look)
	{
		if ((r.away() || r.looks_for == rest::Kind::Stand) && p.rest_now && (r.left -= dt) > 0)
			return true; // the game has not answered yet
		r.phase = rest::Phase::None;
		return false;
	}
	if (!p.rests || !p.rest_now)
		return false;
	auto look = [&](rest::Kind what) {
		r.phase = rest::Phase::Look, r.looks_for = what, r.left = rest::LOOK_FOR, ++r.looks;
		return true;
	};
	const bool out = (out_of_picture(s, p) && r.into < rest::PICTURE_TRIES) || at_his_lens(s, p); // into his picture first
	if (r.off_map && (out || !r.away()))
		return r.off_map = false, look(rest::Kind::Stand);
	if (out || !r.away())
		return false;
	auto play = [&] {
		r.own = rest::OWN_EVERY / r.haste, r.visit_since = -1;
		r.say(rest::token(rest::Kind::Play));
		s.idle_left = r.playing = rest::PLAY_FOR;
		return true;
	};
	if (r.only != rest::Kind::None)
		return r.only == rest::Kind::Play ? play() : look(r.only == rest::Kind::Camera ? r.only : rest::Kind::Floor);
	const double roll = rand01(s);
	if (roll < rest::REST_CHANCE)
		return r.again <= 0 && look(rest::Kind::Floor);
	if (roll >= rest::REST_CHANCE + rest::OWN_CHANCE || r.away_for < rest::OWN_AFTER / r.haste || r.own > 0)
		return false;
	if (rand01(s) < rest::CAMERA_CHANCE && r.visit_since < 0)
		r.visit_since = r.away_for;
	if (r.visit_since >= 0 && r.away_for - r.visit_since <= rest::VISIT_WAITS / r.haste)
		return look(rest::Kind::Camera);
	return play();
}

/// One frame at her place: she steps into it and turns, is down, gets up. `leave`: he went off, or looks elsewhere;
/// `at_once`: he runs. Back while she knocks at his lens, he is waved to first (her engine's `player_back`).
inline void rest_frame(Her &s, const Player &p, double dt, bool leave, bool at_once, double &mx, double &my)
{
	rest::State &r = s.rest;
	const bool at_lens = r.to.kind == rest::Kind::Camera;
	const bool back = at_lens && !r.away(); // (there she is in his way as soon as he is)
	const bool too_far = std::hypot(p.x - s.x, p.y - s.y) > p.follow_start; // (she comes along, waving or not)
	const bool waves = back && p.waves && p.rest_now && !leave && !too_far;
	leave = leave || !p.rest_now || back;
	mx = my = 0;
	r.left -= dt;
	if (r.phase == rest::Phase::Back)
	{
		const double dx = r.to.x - s.x, dy = r.to.y - s.y, d = std::hypot(dx, dy);
		const double go = std::min(d, rest::STEP_BACK * p.pace_by * dt);
		if (d > 1e-6)
			mx = dx / d * go, my = dy / d * go;
		s.yaw = turn(s.yaw, r.to.yaw, rest::TURN_BACK * dt);
		const bool there = d - go < 0.005 && std::fabs(wrap180(r.to.yaw - s.yaw)) < 0.5;
		r.still = there ? r.still + dt : 0;
		if (leave || r.left <= 0)
			begin_idle(s, false);
		else if (r.still > rest::STILL)
		{
			r.phase = rest::Phase::Down;
			r.say(rest::token(r.to.kind));
			r.left = at_lens ? rest::VISIT_FOR : range(s, rest::SHORTEST, rest::LONGEST) / std::min(r.haste, 4.0);
			if (!at_lens)
				r.again = rest::EVERY / r.haste;
		}
	}
	else if (r.phase == rest::Phase::Down)
	{
		if (leave || r.left <= 0)
		{
			r.say(waves ? "player_back" : "rest_end");
			r.phase = rest::Phase::Up, r.waving = waves, r.left = at_once ? 0 : waves ? rest::WAVES_FOR : rest::gets_up(r.to.kind);
		}
	}
	else if (at_once || r.left <= 0 || (r.waving && (!p.rest_now || too_far)))
	{
		begin_idle(s, true);
		if (at_lens)
			s.idle_left = 0.3; // a stroll, out of his face
	}
	else if (r.waving && std::hypot(p.eye_x - s.x, p.eye_y - s.y) > 0.35)
		s.yaw = turn(s.yaw, std::atan2(p.eye_y - s.y, p.eye_x - s.x) * 180.0 / PI, rest::TURN_BACK * dt); // to his eyes
	s.speed = std::hypot(mx / dt, my / dt);
	s.acc = 0, s.heading = s.yaw * PI / 180.0;
	s.bracing = s.turning = false;
}

/// She is at (x, y) on height z now, facing him, standing.
inline void place(Her &s, const Player &p, double x, double y, double z)
{
	if (s.placed)
		s.teleports++;
	s.x = x, s.y = y, s.z = z;
	s.yaw = std::atan2(p.y - y, p.x - x) * 180.0 / PI;
	s.placed = true;
	s.headway.reset();
	s.goal_x = x, s.goal_y = y;
	s.look_x = p.x, s.look_y = p.y;
	begin_idle(s, false);
	s.idle_left = range(s, ARRIVED_SHORTEST, ARRIVED_LONGEST);
	s.floor_apart = 0;
	s.vx = s.vy = s.speed = 0;
	s.acc = 0, s.heading = s.yaw * PI / 180.0;
}

/// Put her there in her arriving puff.
inline void put(Her &s, const Player &p, double x, double y, double z)
{
	place(s, p, x, y, z);
	s.arrives = false, s.waited = s.floorless = s.barred_for = 0;
	s.vanish_left = s.looked = 0;
	s.puffs_in++, s.done_left = PUFF_DONE;
}

/// Somebody else had her (a game's mod walked her, sat her, climbed with her) and gives her back: she is at (x, y, z) in
/// the stride (vx, vy). Walking his way she goes on with him; walking away or standing she comes to stand where she is.
/// What she knew of his pace, of her way and of being held up is of another time.
inline void take_over(Her &s, const Player &p, double x, double y, double z, double yaw, double vx, double vy)
{
	if (!s.placed || std::hypot(x - s.x, y - s.y) > 0.5 || std::fabs(z - s.z) > 0.5)
		s.teleports++; // (what the game said of her place was said of another)
	s.placed = true;
	s.x = x, s.y = y, s.z = z, s.yaw = yaw;
	s.vx = vx, s.vy = vy, s.speed = std::hypot(vx, vy), s.acc = 0;
	s.heading = s.speed > 0.05 ? std::atan2(vy, vx) : yaw * PI / 180.0;
	s.goal_x = x, s.goal_y = y;
	s.has_sample = false, s.walking = s.floor_apart = 0;
	s.headway.reset();
	s.held = s.let_go = s.bracing = s.beside = s.put_running = s.trotting = false;
	s.tele_appear = true; // (taken while she vanished: she appears beside him as he is now)
	const bool rested = s.rest.resting() || s.rest.playing > 0;
	s.rest.drop(), s.rest.playing = 0; // (she sat: who had her has stood her up)
	if (s.speed > WALKING && vx * (p.x - x) + vy * (p.y - y) > 0)
	{
		s.mode = Mode::Follow;
		pick_trip(s, p);
	}
	else if (s.mode != Mode::Idle || rested) // (her body is getting up still: no stroll right away)
		begin_idle(s, false);
}

/// She is not in the world (he is in another level, the first time): she comes as soon as there is room for her.
inline void arrive_anew(Her &s)
{
	s.rest.drop(), s.rest.playing = 0;
	s.placed = false, s.arrives = true;
	s.teleports++; // (what the game said of her place was said of another)
	s.waited = s.floorless = s.looked = 0;
	s.vanish_left = s.done_left = 0;
	s.vx = s.vy = s.speed = s.acc = 0;
	s.has_sample = false, s.walking = s.floor_apart = s.barred_for = 0;
	s.held = s.let_go = s.bracing = s.beside = s.put_running = s.trotting = s.turning = false;
	s.headway.reset();
	s.mode = Mode::Idle;
}

/// The floor she stands on moved, before anything asks the brain: she, where she goes and, when `with_him`, all that is
/// known of where he was went along. So his pace is his own walk on it, and hers is hers. He is not on it: his pace is as
/// seen from where she stands, and a floor that takes her off is he who walks off.
inline void carry(Her &s, const Carry &by, bool with_him)
{
	const double was_x = s.x, was_y = s.y;
	by.point(s.x, s.y), s.z += by.dz;
	s.yaw += by.turn, s.heading = std::remainder(s.heading + by.turn * PI / 180.0, 2 * PI);
	by.way(s.vx, s.vy);
	by.point(s.goal_x, s.goal_y), by.point(s.roam_x, s.roam_y);
	by.point(s.rest.to.x, s.rest.to.y), by.point(s.rest.to.by_x, s.rest.to.by_y), s.rest.to.yaw += by.turn;
	if (!with_him)
	{
		if (s.rest.to.kind == rest::Kind::Camera && (s.rest.phase == rest::Phase::Walk || s.rest.resting()))
			begin_idle(s, false); // (off with her from before his lens)
		const double dx = s.x - was_x, dy = s.y - was_y;
		s.sample_x += dx, s.sample_y += dy, s.hx += dx, s.hy += dy;
		return;
	}
	by.point(s.sample_x, s.sample_y), by.point(s.look_x, s.look_y), by.point(s.hx, s.hy);
	by.way(s.pvx, s.pvy), by.way(s.rvx, s.rvy);
	by.point(s.rest.at_x, s.rest.at_y), s.rest.view += by.turn; // (he stands on it as he stood: he is away still)
	by.point(s.beside_x, s.beside_y), by.point(s.beside_him_x, s.beside_him_y);
	by.point(s.tele_x, s.tele_y), s.tele_z += by.dz;
}

/// A teleport begins: she stops and vanishes in a puff where she stands; VANISH later she is put at (x, y, z) - or, with
/// `appear`, at the appear spot beside him as he is then.
inline void begin_teleport(Her &s, bool appear, double x, double y, double z)
{
	s.rest.drop();
	s.puffs_out++;
	s.vanish_left = VANISH;
	s.done_left = 0; // an arrival still settling: its teleport_done would cut this vanishing puff short
	s.tele_appear = appear, s.tele_x = x, s.tele_y = y, s.tele_z = z;
	s.vx = s.vy = s.speed = 0, s.acc = 0;
}

/// Her arrival's puff let go PUFF_DONE after it (teleport_done), on the clock `dt` is from. step() counts it; a caller
/// that puts her somewhere itself instead of stepping her (Cyberpunk's car seat) counts it here, or her animation graph
/// waits in its arrival for a token that never comes: a save that starts in a car kept her graph in `teleport_in` - no
/// trail, no V-down glitch, none of her resting glitches - until V got out (live 2026-12-08).
inline void count_puffs(Her &s, double dt)
{
	if (s.done_left > 0 && (s.done_left -= dt) <= 0)
		s.puffs_done++;
}

// She gathers where her star flies: left behind by a running player she goes as a star beside him, her unseen body comes
// after on foot - and when he slowed, the star crossed over to that body, behind him. So her engine says where the star
// is (astra_provider_gather), and her body is put there at once. The numbers are astra-bepinex's GatherLaw.
constexpr double GATHER_SIDES[] = { 0, 20, -20, 40, -40, 60, -60 }; // degrees off the star's own direction from him
constexpr int GATHER_SPOTS = 8, GATHER_USUAL = 7; // ...and last of all her usual place beside him
constexpr int GATHER_LATE = 500;     // ms: her engine has given up waiting: her star went to her body as it stood
constexpr int GATHER_CHOOSE = 450;   // ms: what the game has answered by now is all there is to choose from
constexpr double GATHER_HOLD = 3.0;  // s: she stands there at most this long, should her engine never say she is whole
constexpr double GATHER_FLOOR = 1.0; // m: a floor this far over or under his feet is another floor
constexpr double GATHER_LEVEL = 0.3; // m: ...and up to this it is his own (past it a table, a step)
constexpr double GATHER_OFF = 2.0;   // m: further from the star her landing is seen as one more flight

/// One gathering, for a game that answers about one spot at a time. Each frame: gather_step(); while gather_spot()
/// names a place, the game is asked about it and gather_answer() hands its word over.
struct Gather
{
	unsigned seen = 0;    // the number of the last gathering she dealt with, or let pass
	bool looking = false; // for a place
	double left = 0;      // s she still stands where she was put
	double x[GATHER_SPOTS] = {}, y[GATHER_SPOTS] = {}, him_z = 0; // the places in question, the star's own direction first
	bool in_question[GATHER_SPOTS] = {};
	int next = 0;            // the one asked about
	double best = 1e9, best_x = 0, best_y = 0, best_z = 0;
	int chosen = -1;         // which place she was put at: GATHER_SIDES, GATHER_USUAL; -1: none was free
};

/// What a place is worth, the least taken: the farther round from the star the more, another height than his as two steps
/// round, the edge of a drop worse than anything.
inline double gather_cost(int i, bool firm, bool level)
{
	return (i == GATHER_USUAL ? 1000 : std::fabs(GATHER_SIDES[i]) / 20) + (level ? 0 : 2) + (firm ? 0 : 100);
}

/// The place the game is asked about now; false: none.
inline bool gather_spot(Gather &g, double &x, double &y)
{
	while (g.looking && g.next < GATHER_SPOTS && !g.in_question[g.next])
		++g.next;
	if (!g.looking || g.next >= GATHER_SPOTS || gather_cost(g.next, true, true) >= g.best)
		return false; // all asked, or no better one farther round
	x = g.x[g.next], y = g.y[g.next];
	return true;
}

/// The game's word on that place: free (no wall there nor between him and it, a floor found), the floor's height, and
/// whether there is ground a step off it on every side.
inline void gather_answer(Gather &g, bool free, double z, bool firm)
{
	double x, y;
	if (!gather_spot(g, x, y))
		return;
	const double off = std::fabs(z - g.him_z);
	if (free && off < GATHER_FLOOR)
	{
		const double cost = gather_cost(g.next, firm, off <= GATHER_LEVEL);
		if (cost < g.best)
			g.best = cost, g.best_x = x, g.best_y = y, g.best_z = z, g.chosen = g.next;
	}
	++g.next;
}

/// One frame, before step(). `n`, `age_ms`: her engine's gathering (0: none) and how long ago it was said; (sx, sy): her
/// star. `can`: false while he rides or sits - her star then goes to her as before, as it does when the game finds no
/// place with a floor at all. True: she was put this frame: the
/// caller says it is a cut, and does not step her in this frame.
inline bool gather_step(Gather &g, Her &s, const Player &p, unsigned n, int age_ms, double sx, double sy, bool can, double dt)
{
	if (n != g.seen)
	{
		g.seen = n;
		s.let_go = s.held && n == 0;
		g.left = 0, g.looking = false, s.held = false;
		if (n != 0 && can && s.placed && age_ms <= GATHER_LATE)
		{
			g.looking = true, g.next = 0, g.best = 1e9, g.chosen = -1, g.him_z = p.z;
			const double dx = sx - p.x, dy = sy - p.y, d = std::hypot(dx, dy);
			const double away = std::clamp(d, p.keep, std::max(p.keep, p.follow_start));
			for (int i = 0; i < GATHER_USUAL; ++i)
			{
				g.in_question[i] = d > 0.1;
				if (d <= 0.1)
					continue; // he stands in her star: no direction
				const double a = GATHER_SIDES[i] * PI / 180.0, c = std::cos(a), sn = std::sin(a);
				g.x[i] = p.x + (dx * c - dy * sn) / d * away, g.y[i] = p.y + (dx * sn + dy * c) / d * away;
				g.in_question[i] = std::hypot(g.x[i] - g.x[0], g.y[i] - g.y[0]) <= GATHER_OFF &&
					!(p.has_lens && std::hypot(p.x - p.lens_x, p.y - p.lens_y) >= LENS_CLEAR &&
						std::hypot(g.x[i] - p.lens_x, g.y[i] - p.lens_y) < LENS_CLEAR); // not into the camera
			}
			g.in_question[GATHER_USUAL] = true;
			appear_spot(s, p, g.x[GATHER_USUAL], g.y[GATHER_USUAL]);
			if (p.has_free_spot)
				g.x[GATHER_USUAL] = p.free_x, g.y[GATHER_USUAL] = p.free_y;
		}
	}
	else if (g.left > 0 && (!can || (g.left -= dt) <= 0))
		g.left = 0, s.held = false, s.let_go = true;
	if (!g.looking)
		return false;
	if (!can || age_ms > GATHER_LATE)
	{
		g.looking = false;
		return false;
	}
	double x, y;
	if ((age_ms < GATHER_CHOOSE && gather_spot(g, x, y)) || s.vanish_left > 0)
		return false; // the game has not said yet; or she is vanishing in a puff: put when that is over
	g.looking = false;
	if (g.chosen < 0)
		return false; // no floor for her anywhere: never into the air
	place(s, p, g.best_x, g.best_y, g.best_z);
	s.beside = s.put_running = s.bracing = false;
	s.held = true, g.left = GATHER_HOLD;
	return true;
}

/// The puff counts a caller has raised tokens for.
struct PuffsSeen
{
	int out = 0, in = 0, done = 0;
};

/// Raise, through `raise(token)`, the tokens her puffs ask for since the caller last looked - teleport_done,
/// teleport_out, teleport_in, in that order. Call it after step(), before her pose goes out: the add-on sends her pose
/// before the cues of a frame, so her puff in is thrown where she was put.
///
/// teleport_done FIRST: one in the same frame as a teleport_out is always the arrival BEFORE it letting go (a vanishing
/// cancels its own arrival's pending done, and the next arrival is VANISH later). Her engine folds a frame's tokens and
/// the last one wins, so a done raised after the out sent her graph back to rest and the vanishing never showed (seen
/// live in Cyberpunk 2026-12-06: 2 teleports in ~10 skipped it).
template <class Raise> inline void raise_puffs(const Her &s, PuffsSeen &seen, Raise raise)
{
	if (s.puffs_done != seen.done)
		seen.done = s.puffs_done, raise("teleport_done");
	if (s.puffs_out != seen.out)
		seen.out = s.puffs_out, raise("teleport_out");
	if (s.puffs_in != seen.in)
		seen.in = s.puffs_in, raise("teleport_in");
}

/// Her gait toward the velocity she wants (wx, wy): her heading turns at most LATERAL / speed (TURN_MAX from a stand),
/// she slows into a sharp turn, and her speed changes at most ACCEL up and BRAKE down, the change coming in at JERK.
/// Leaves her new speed in s.speed and heading in s.heading.
inline void gait(Her &s, double wx, double wy, double dt)
{
	const double want = std::hypot(wx, wy);
	// standing with nowhere to go, her heading is the way she faces: she sets off from there, turning on the spot first
	// (taken again every frame she meant to go, a stroll behind her never started: 7 of 60, 2026-12-06)
	if (s.speed < 0.05 && want <= SET_OFF)
		s.heading = s.yaw * PI / 180.0;
	double sp_want = 0;
	if (want > 1e-3)
	{
		double err = std::remainder(std::atan2(wy, wx) - s.heading, 2 * PI);
		const double rate = std::min(TURN_MAX, LATERAL / std::max(s.speed, 1e-3)) * dt;
		const double turn = std::clamp(err, -rate, rate);
		s.heading = std::remainder(s.heading + turn, 2 * PI);
		err -= turn;
		sp_want = want * std::clamp(std::cos(err), 0.0, 1.0);
	}
	const double a_want = std::clamp((sp_want - s.speed) / SPEED_TAU, -BRAKE, std::min(ACCEL_TOP, ACCEL + ACCEL_PER * sp_want));
	s.acc += std::clamp(a_want - s.acc, -JERK_DOWN * dt, JERK_UP * dt);
	double sp = s.speed + s.acc * dt;
	// never past the speed she wants on her way to it (the ramp's own lag)
	if ((s.acc > 0 && s.speed <= sp_want && sp > sp_want) || (s.acc < 0 && s.speed >= sp_want && sp < sp_want))
		sp = sp_want, s.acc = 0;
	if (sp <= 0)
		sp = 0, s.acc = std::max(s.acc, 0.0);
	// stopping, she stops: the ramp's tail alone crept on at millimetres a second for seconds
	if (sp_want <= 0 && sp < STOP_SNAP)
		sp = 0, s.acc = 0;
	s.speed = sp;
}

/// One step of a HALT: her speed comes down at BRAKE, that brake coming in at JERK_DOWN, her heading kept, to a stand:
/// 0.4 m in half a second from a walk. Not gait() wanting to stand: below BRAKE x SPEED_TAU its stop is a tail that
/// creeps on, her feet sliding.
inline void halt_step(double &speed, double &acc, double dt)
{
	acc = std::min(acc, 0.0);
	acc += std::clamp(-BRAKE - acc, -JERK_DOWN * dt, 0.0);
	speed += acc * dt;
	if (!(speed >= STOP_SNAP))
		speed = 0, acc = 0;
}

/// How far a halt takes her from `speed` with `acc` already in (frames of 1/60 s).
inline double halt_distance(double speed, double acc)
{
	double d = 0;
	for (int i = 0; i < 600 && speed > 0; ++i)
	{
		halt_step(speed, acc, 1.0 / 60);
		d += speed / 60;
	}
	return d;
}

/// He stands and she comes up to him to stop at (x, y): too near the camera, or he ran till now with her far behind, and
/// she has a place at his side instead (Her::beside), on the side she is on. A camera nearer him than LENS_CLEAR is his own
/// eyes: nothing changes.
inline void clear_of_lens(Her &s, const Player &p, double x, double y, double dt)
{
	if (s.beside && std::hypot(p.x - s.beside_him_x, p.y - s.beside_him_y) < 1.0)
	{
		s.beside_for += dt;
		return;
	}
	s.beside = false;
	const double lx = p.x - p.lens_x, ly = p.y - p.lens_y, l = std::hypot(lx, ly);
	const bool far_off = s.put_running && std::hypot(p.x - s.x, p.y - s.y) > LENS_FAR * p.wider;
	// a big one stops farther off him than the camera hangs: behind it, where nobody sees her
	const bool behind = p.wider > 1 && l > 0 && (x - p.lens_x) * lx + (y - p.lens_y) * ly < 0;
	if (!p.has_lens || l < LENS_CLEAR || (!far_off && !behind && std::hypot(x - p.lens_x, y - p.lens_y) >= LENS_CLEAR))
		return;
	const double fx = lx / l, fy = ly / l, rx = fy, ry = -fx;
	const double off = (s.x - p.x) * rx + (s.y - p.y) * ry;
	const double side = std::fabs(off) > 0.3 ? (off < 0 ? -1.0 : 1.0) : (s.side < 0 ? -1.0 : 1.0);
	const double a = LENS_SIDE * PI / 180.0, d = std::max(p.keep * 1.15, 1.0);
	s.beside_x = p.x + (fx * std::cos(a) + rx * side * std::sin(a)) * d;
	s.beside_y = p.y + (fy * std::cos(a) + ry * side * std::sin(a)) * d;
	s.beside_him_x = p.x, s.beside_him_y = p.y, s.beside_for = 0;
	s.beside = true;
}

/// Her line (vx, vy) and his personal space, he at (tx, ty) from her: how fast she closes on it and the room left along
/// her line. Passing by outside it, or going away: closing 0.
inline void line_ahead(double tx, double ty, double vx, double vy, double keep, double &closing, double &room)
{
	const double d = std::hypot(tx, ty), speed = std::hypot(vx, vy);
	room = d - keep, closing = 0;
	if (!(speed > 1e-4) || !(d > 1e-4))
		return;
	const double along = (tx * vx + ty * vy) / speed;
	if (!(along > 0))
		return;
	if (room <= 0)
	{
		closing = speed * along / d;
		return;
	}
	const double miss2 = d * d - along * along;
	if (!(miss2 < keep * keep))
		return;
	closing = speed, room = along - std::sqrt(keep * keep - miss2);
}

/// The fastest she nears him `room` metres outside his personal space, he going her way at `his`: should he stand, she
/// sees it a sample late and still stops at its edge.
inline double nearing_top(double room, double his, double speed)
{
	const double react = SAMPLE_EVERY;
	double lo = 0, hi = 2 * MAX_SPEED;
	if (!(room > 0))
		hi = 0;
	else if (halt_distance(hi, 0) + hi * react > room)
	{
		for (int i = 0; i < 14; ++i)
		{
			const double mid = 0.5 * (lo + hi);
			(halt_distance(mid, 0) + mid * react <= room ? lo : hi) = mid;
		}
		hi = lo;
	}
	if (!(his > 0) || !(hi > his))
		return hi;
	const double left = room - halt_distance(his, 0) - his * react, over = std::max(0.0, speed - his);
	return std::min(hi, his + std::sqrt(2 * ARRIVE * std::max(0.0, left - over * SPEED_TAU)));
}

/// One step of a halt nearing him: halt_step, or, where that would carry her more than SPACE_GIVE into his personal
/// space, a harder brake at once - never a stop dead in one frame.
inline void halt_short(double &speed, double &acc, double closing, double room, double dt)
{
	if (closing > 0 && speed > 0)
	{
		const double along = std::min(1.0, closing / speed), reach = room + SPACE_GIVE;
		if (halt_distance(speed, acc) * along > reach)
		{
			acc = -std::clamp(closing * closing / (2 * std::max(reach, 0.05)) / along, BRAKE, HARD_BRAKE);
			speed += acc * dt;
			if (!(speed >= STOP_SNAP))
				speed = 0, acc = 0;
			return;
		}
	}
	halt_step(speed, acc, dt);
}

/// What she wants of one frame: the brain says it (think), the game moves her its own way - sweeps her past what stands
/// there, stops her at an edge - and says how far she got (moved).
struct Want
{
	bool moves = false;   // false: she vanished, was put or has nothing to do with her feet this frame - no moved() either
	double x = 0, y = 0;  // her step, m
	double vx = 0, vy = 0; // the velocity she is after: which way she turns before she sets off
	bool resting = false; // at her place of rest: she faces as the rest has it
};

/// One frame of the follow brain, up to her step. `ground`: the height under her (NaN: the player's). It samples his
/// pace itself (Unity's FollowBrain: over SAMPLE_EVERY, never frame to frame).
inline Want think(Her &s, const Player &p, double dt, double ground = NAN)
{
	if (!(dt > 0))
		return {};
	dt = std::min(dt, 0.1);
	const double gz = std::isnan(ground) ? p.z : ground;
	double nx, ny;
	nominal_spot(s, p, nx, ny);
	const bool wait = p.looking && s.looked < LOOKS_MOST;
	if (!s.placed && s.arrives)
	{
		s.floorless = p.no_floor ? s.floorless + dt : 0;
		const bool last = s.waited >= ROOM_LAST || s.floorless >= FLOORLESS;
		if (!last && (p.looking || p.no_room || p.no_floor))
		{
			s.waited += dt;
			return {};
		}
		s.side = 1;
		const bool there = !p.looking && !p.no_room;
		put(s, p, !there ? p.x : p.has_free_spot ? p.free_x : nx, !there ? p.y : p.has_free_spot ? p.free_y : ny, p.z);
		s.has_sample = false;
		return {};
	}
	if (!s.placed)
	{
		if (wait)
		{
			s.looked += dt;
			return {};
		}
		s.side = 1;
		if (p.has_free_spot)
			nx = p.free_x, ny = p.free_y;
		put(s, p, nx, ny, p.z);
		s.has_sample = false;
		return {};
	}
	count_puffs(s, dt);
	if (s.vanish_left > 0)
	{
		// vanishing in her puff: she stands in it, then is put where she goes
		s.vx = s.vy = s.speed = 0;
		if (s.vanish_left > dt)
		{
			s.vanish_left -= dt;
			return {};
		}
		if (wait && s.tele_appear)
		{
			s.looked += dt;
			return {};
		}
		double x = s.tele_x, y = s.tele_y, z = s.tele_z;
		if (s.tele_appear)
		{
			// (a wall there: she appeared behind it, and was put beside him once more 2 s later)
			appear_spot(s, p, x, y), z = p.z;
			if (p.has_free_spot)
				x = p.free_x, y = p.free_y;
			else if (p.never_in_a_wall && p.no_room)
				x = p.x, y = p.y;
		}
		put(s, p, x, y, z);
		s.has_sample = false;
		return {};
	}

	// his pace, from where he was at least SAMPLE_EVERY ago (a body's centimetre jitter is no walk); a jump of his (a
	// fast travel, a load) starts it over
	if (!s.has_sample)
	{
		s.sample_x = p.x, s.sample_y = p.y, s.sample_age = 0, s.pvx = s.pvy = 0, s.walking = 0;
		s.rvx = s.rvy = 0, s.hx = p.x, s.hy = p.y;
		s.look_x = p.x, s.look_y = p.y;
		s.has_sample = true;
	}
	s.sample_age += dt;
	if (s.sample_age >= SAMPLE_EVERY)
	{
		const double ux = (p.x - s.sample_x) / s.sample_age, uy = (p.y - s.sample_y) / s.sample_age;
		if (ux * ux + uy * uy > 40.0 * 40.0)
			s.pvx = s.pvy = 0;
		else
			s.pvx += (ux - s.pvx) * 0.6, s.pvy += (uy - s.pvy) * 0.6;
		s.sample_x = p.x, s.sample_y = p.y, s.sample_age = 0;
	}
	const double k = 1 - std::exp(-dt * 3);
	s.look_x += (p.x - s.look_x) * k, s.look_y += (p.y - s.look_y) * k;
	const double kr = 1 - std::exp(-dt / PACE_TAU);
	s.rvx += (s.pvx - s.rvx) * kr, s.rvy += (s.pvy - s.rvy) * kr;
	s.hx += s.rvx * dt, s.hy += s.rvy * dt;
	const double kh = 1 - std::exp(-dt / SEE_TAU);
	s.hx += (p.x - s.hx) * kh, s.hy += (p.y - s.hy) * kh;
	if (std::hypot(p.x - s.hx, p.y - s.hy) > 2.0)
		s.hx = p.x, s.hy = p.y; // a jump of his
	const double v = pace(s);
	s.walking = v > WALKING ? s.walking + dt : 0;
	if (s.walking <= 0)
		s.trotting = false;

	const double tx = p.x - s.x, ty = p.y - s.y, flat = std::hypot(tx, ty);
	// too far, a floor apart: beside him again
	const double up = std::fabs(p.z - s.z);
	s.floor_apart = up > FLOOR_APART && flat < up && !p.off_ground ? s.floor_apart + dt : 0;
	// (the ground under her may still be the one she left for the frames the game takes to answer: read so on a slope, it
	// put her a second time 0.13 s after the first)
	const bool sunk = std::fabs(gz - s.z) > FLOOR_APART && s.done_left <= 0;
	const bool ran = std::hypot(s.rvx, s.rvy) > p.run_off;
	// he no longer runs and she is with him again: her stream, if she went as one, has gathered (his pace is measured
	// anew from the moment she is put: not while her arrival settles)
	if (!ran && flat < LENS_FAR * p.wider && s.done_left <= 0)
		s.put_running = false;
	// how far he is to walk to: round a wall he is as far as the way there, not as the line through it
	const double to_walk = s.mode != Mode::Follow ? flat : std::max(flat, v < WALKING ? p.round : p.way_left);
	s.barred_for = p.barred && s.mode == Mode::Follow ? s.barred_for + dt : 0;
	if (((to_walk > flat && to_walk > WAY_LONGER * p.teleport) || s.barred_for > STUCK_TIME) && s.done_left <= 0)
	{
		s.put_running = ran, s.barred_for = 0;
		begin_teleport(s, true, 0, 0, 0);
		return {};
	}
	if (flat > p.teleport || sunk || up > (p.off_ground ? std::max(p.teleport, FLOORS_APART) : FLOORS_APART) || s.floor_apart > FLOOR_FOR)
	{
		s.put_running = ran;
		begin_teleport(s, true, 0, 0, 0);
		return {};
	}
	s.rest.watch(dt, v <= WALKING && p.rest_now, p.view, p.tilt, p.x, p.y);
	const bool going_away = s.walking > WALKING_FOR && (s.pvx * tx + s.pvy * ty) > 0;
	double leash = std::max(p.follow_start, p.roam_radius + 1);
	if (s.rest.phase == rest::Phase::Walk || s.rest.resting())
		leash = std::max(leash, (rest::FAR_OFF + 1) * p.wider); // (a rest may be farther off than her strolls)
	const bool runs_off = going_away && std::hypot(s.rvx, s.rvy) > p.run_off;
	if (s.held)
		s.rest.drop();
	if (s.rest.resting())
	{
		Want w;
		w.moves = w.resting = true;
		rest_frame(s, p, dt, runs_off || flat > (going_away ? p.follow_start : leash) || out_of_picture(s, p), runs_off, w.x, w.y);
		return w;
	}
	if (s.rest.phase == rest::Phase::Walk && (!p.rest_now || (s.rest.visiting() && !s.rest.away())))
		begin_idle(s, false); // something goes on; or he is back, and she was on her way into his face
	if (s.rest.playing > 0)
	{
		s.rest.playing = s.mode == Mode::Idle ? s.rest.playing - dt : 0;
		if (!p.rest_now && s.rest.playing > 0)
			s.rest.playing = 0, s.idle_left = 1.5, s.rest.say("rest_end");
	}
	// on her way to a rest the game has said that her way is clear; and before his lens she is in his personal space of her
	// own will: he is not there
	const bool her_blocked = p.her_blocked && s.rest.phase != rest::Phase::Walk;
	const bool visiting = s.rest.visiting();
	// (and the search felt that very way line by line: the game's map of ways may not know the place - ground at a fence
	// that it leaves out is no way in or out by it, and there she stayed after her first rest)
	const bool felt_way = s.rest.phase == rest::Phase::Walk;

	// no way to her goal for STUCK_TIME (or none out of the car or wall she stands in): put at it - the free spot the
	// game found - or a stroll just ends. Not while her arrival settles (PUFF_DONE): what the game says of a blocked
	// spot then may still be of the place she left - read so, it put her elsewhere again 2-4 times in half a second,
	// each in a puff of its own, and each new puff out cut the one before short (Cyberpunk, 2026-12-06)
	const double metre = std::min(1.0, p.pace_by);
	const bool held = s.headway.held_up(STUCK_TIME, metre);
	if (s.mode == Mode::Roam && s.headway.held_up(STROLL_ENDS, metre))
		s.roam_left = std::min(s.roam_left, 0.0);
	// a stroll opens no door, and goes no long way round
	if (s.mode == Mode::Roam && (p.barred || p.way_left > WAY_LONGER * std::min(p.teleport, std::hypot(s.goal_x - s.x, s.goal_y - s.y) + 0.5)))
		s.roam_left = std::min(s.roam_left, 0.0);
	if ((p.way_stuck || (held && s.mode == Mode::Follow)) && !felt_way && s.done_left <= 0)
	{
		if (s.mode == Mode::Roam && !her_blocked)
			begin_idle(s, false), s.rest.off_map = true;
		else if (s.mode != Mode::Idle || her_blocked)
		{
			s.put_running = ran;
			if (p.has_free_spot)
				begin_teleport(s, false, p.free_x, p.free_y, p.z);
			else
				begin_teleport(s, her_blocked || p.never_in_a_wall, nx, ny, p.z); // (nobody was asked about here)
			return {};
		}
	}

	// she comes along when he WALKS AWAY past follow_start; while he stands she may be as far as her strolls take her
	// (plus a step) before she comes back
	if (s.held)
	{
		// gathering: she stands and turns to him, whatever he does
		if (s.mode != Mode::Idle)
			begin_idle(s, false);
		s.idle_left = std::max(s.idle_left, 1.0);
	}
	else if (s.mode != Mode::Follow && !her_blocked &&
		((s.mode == Mode::Idle && v < WALKING && p.round > std::max(p.follow_start, flat + 1)) || // (near him only through a wall)
			runs_off || (s.let_go && s.walking > WALKING_FOR) || flat > (going_away ? p.follow_start : leash)))
	{
		s.rest.drop();
		s.mode = Mode::Follow;
		s.headway.reset();
		pick_trip(s, p);
	}
	s.let_go = false;

	double wx = 0, wy = 0; // the velocity she wants
	double gx = s.x, gy = s.y; // where she heads (s.goal_x/y for the caller's way search)
	const double ux = flat > 1e-3 ? tx / flat : 0, uy = flat > 1e-3 ? ty / flat : 0; // toward him
	if (her_blocked)
	{
		// standing in a car or a wall: out to the nearest free spot the game found (else where she would appear)
		if (p.has_out)
			gx = p.out_x, gy = p.out_y;
		else if (p.has_free_spot)
			gx = p.free_x, gy = p.free_y;
		else
			appear_spot(s, p, gx, gy);
		const double dx = gx - s.x, dy = gy - s.y, d = std::hypot(dx, dy);
		if (d > 0.05)
			wx = dx / d * std::min(1.4 * p.pace_by, 0.4 + d * 2), wy = dy / d * std::min(1.4 * p.pace_by, 0.4 + d * 2);
		if (s.mode != Mode::Idle)
			begin_idle(s, false);
	}
	else if (s.mode == Mode::Follow)
	{
		s.trip_left -= dt;
		if (s.trip_left <= 0)
			pick_trip(s, p);
		if (v < WALKING)
		{
			// he stopped: she walks up to about where she would walk beside him and stops there, wherever around him
			// that is - no place that turns with his look
			const double at = stop_at(s);
			const bool round = p.round > flat, unsure = p.has_map && !p.round_known;
			if (!round && !unsure)
				clear_of_lens(s, p, flat <= at ? s.x : nx, flat <= at ? s.y : ny, dt);
			if (round || unsure)
			{
				// the way to him bends: she walks it till what is left of it is that near
				s.beside = false;
				gx = p.x, gy = p.y;
				if (round && to_walk <= at)
					begin_idle(s, false), gx = s.x, gy = s.y;
				else if (to_walk > at)
				{
					const double left = to_walk - at;
					double sp = std::min(walk_up(left) * p.pace_by, p.max_speed);
					sp = std::min(sp, arrive_speed(s, left) + 0.3);
					wx = ux * sp, wy = uy * sp;
				}
			}
			else if (s.beside)
			{
				// out of the camera's way: on to his side, round his personal space - or put there, when he ran till now
				gx = p.has_free_spot ? p.free_x : s.beside_x, gy = p.has_free_spot ? p.free_y : s.beside_y;
				const double dx = gx - s.x, dy = gy - s.y, left = std::hypot(dx, dy);
				if (left < 0.3)
				{
					begin_idle(s, false);
					s.beside = s.put_running = false;
				}
				else if (s.put_running && flat > LENS_FAR * p.wider)
				{
					if (s.beside_for > LENS_SETTLE)
					{
						s.put_running = false;
						begin_teleport(s, false, gx, gy, p.z);
						return {};
					}
				}
				else
				{
					double sp = std::min(walk_up(left) * p.pace_by, p.max_speed);
					sp = std::min(sp, arrive_speed(s, left) + 0.2);
					const double to_him = std::atan2(uy, ux);
					double turned = std::remainder(std::atan2(dy, dx) - to_him, 2 * PI);
					const double round = flat > p.keep + 0.1 ? std::asin((p.keep + 0.1) / flat) : PI / 2;
					if (std::fabs(turned) < round)
					{
						// round him, the shorter side first; a wall there (the game is asked about the step round him, not the
						// line through him): the other
						if (!s.round_by)
							s.round_by = turned < 0 ? -1 : 1, s.round_for = 0, s.round_turned = false;
						s.round_for += dt;
						if (p.has_way && !s.round_turned && s.round_for > ROUND_LOOK)
							s.round_by = -s.round_by, s.round_for = 0, s.round_turned = true;
						if (s.round_turned && s.round_for <= ROUND_LOOK)
							sp = 0;
						turned = s.round_by * round;
						// up to his side: a step ahead of her only, she never saw the fence between him and her
						const double step = std::min(left, std::max(ROUND_STEP, flat * std::cos(round)));
						gx = s.x + std::cos(to_him + turned) * step;
						gy = s.y + std::sin(to_him + turned) * step;
					}
					else
						s.round_by = 0;
					wx = std::cos(to_him + turned) * sp, wy = std::sin(to_him + turned) * sp;
				}
			}
			else if (flat <= at)
				begin_idle(s, false);
			else
			{
				gx = p.has_free_spot ? p.free_x : nx, gy = p.has_free_spot ? p.free_y : ny;
				const double left = flat - at;
				double sp = std::min(walk_up(left) * p.pace_by, p.max_speed);
				sp = std::min(sp, arrive_speed(s, left) + 0.3);
				wx = ux * sp, wy = uy * sp;
			}
		}
		else
		{
			s.beside = false;
			// he walks: she keeps her place beside him, on the side she is on (switching only once she is clearly on
			// the other - he turned round), pacing him and closing the gap
			double dx, dy;
			his_heading(s, dx, dy);
			const double rx = dy, ry = -dx;
			if ((-tx * rx - ty * ry) * s.side < -0.5)
				s.side = -s.side;
			nominal_spot(s, p, nx, ny);
			gx = p.has_free_spot ? p.free_x : nx, gy = p.has_free_spot ? p.free_y : ny;
			// his pace along his heading, a little faster while she is behind her place (a little slower ahead of it),
			// and across toward it - her gait does the rest
			const double rv = std::hypot(s.rvx, s.rvy);
			const double along = (gx - s.x) * dx + (gy - s.y) * dy, across = (gx - s.x) * rx + (gy - s.y) * ry;
			const double most = std::min(CATCH_UP_TOP, CATCH_UP_BASE + CATCH_UP_PER_PACE * rv + CATCH_UP_PER_M * std::max(0.0, along - 3));
			const double fwd = std::max(0.0, rv + std::clamp(along * CATCH_UP, -0.4 * rv, most));
			const double sideways = std::clamp(across * 0.8, -std::max(0.8, 0.5 * rv), std::max(0.8, 0.5 * rv));
			wx = dx * fwd + rx * sideways, wy = dy * fwd + ry * sideways;
			// a free spot well aside of her: the game was asked about the line to it, and pacing him she would walk another
			// - along a wall on its wrong side, when the spot is on the other side of the wall's end, up against the end of
			// it over and over while he walked off
			if (p.has_free_spot && std::fabs(across) > ACROSS && std::hypot(gx - p.x, gy - p.y) < BESIDE_HIM * s.trip_dist)
			{
				const double w = std::hypot(fwd, sideways), d = std::hypot(gx - s.x, gy - s.y);
				wx = (gx - s.x) / d * w, wy = (gy - s.y) / d * w;
			}
			// never faster than her top speed - unless he is: then a little faster than him, so he does not leave her
			// behind for good (a horse, a car: she is put beside him in her puff once he is TELEPORT away)
			const double top = std::max(p.max_speed, std::min(rv + 1.0, p.max_speed * p.over)), w = std::hypot(wx, wy);
			if (runs_off || flat > p.calm_far || s.walking > p.calm_for)
				s.trotting = true;
			double most_now = top;
			if (p.jog > 0 && rv <= p.run_off && flat <= p.far_off)
				most_now = std::min(top, p.jog);
			if (p.calm > 0 && !s.trotting)
				most_now = std::min(top, p.calm);
			if (w > most_now)
				wx *= most_now / w, wy *= most_now / w;
		}
	}
	else if (s.mode == Mode::Roam)
	{
		s.roam_left -= dt;
		const bool to_rest = s.rest.phase == rest::Phase::Walk; // (a wall's foot is no free spot, and hers now)
		if (to_rest && s.rest.to.round && std::hypot(s.roam_x - s.x, s.roam_y - s.y) < 0.8)
			s.rest.to.round = false, s.roam_x = s.rest.to.x, s.roam_y = s.rest.to.y; // past him: on to it, not stopping
		gx = p.has_free_spot && !to_rest ? p.free_x : s.roam_x, gy = p.has_free_spot && !to_rest ? p.free_y : s.roam_y;
		const double dx = gx - s.x, dy = gy - s.y, d = std::hypot(dx, dy);
		if (to_rest && d < 0.3 && s.rest.to.kind != rest::Kind::Stand)
		{
			s.mode = Mode::Idle;
			s.rest.phase = rest::Phase::Back, s.rest.left = rest::STEP_BACK_FOR, s.rest.still = 0;
			gx = s.x, gy = s.y;
		}
		else if (d < 0.3 || s.roam_left <= 0)
		{
			begin_idle(s, true);
			gx = s.x, gy = s.y;
		}
		else
		{
			const double sp = std::min(s.roam_speed, arrive_speed(s, d) + 0.2);
			wx = dx / d * sp, wy = dy / d * sp;
		}
	}
	else
	{
		// standing about: now and then a stroll, never while he walks about within her leash
		s.look_around_left -= dt;
		if (p.roam_radius > 0)
		{
			if (v > WALKING)
				s.idle_left = std::max(s.idle_left, 1.5);
			s.idle_left -= dt;
			if (s.rest.into <= rest::PICTURE_TRIES && s.rest.playing <= 0 && out_of_picture(s, p))
				s.idle_left = std::min(s.idle_left, 1.0);
			if (s.idle_left <= 0 && s.since_turned < LOOK_BEFORE_STROLL)
				s.idle_left = LOOK_BEFORE_STROLL - s.since_turned; // just turned to him: she looks at him a moment first
			if (s.idle_left <= 0 && !rest_due(s, p, dt))
				stroll(s, p);
		}
	}
	s.goal_x = gx, s.goal_y = gy;
	// inside his personal space she never heads toward him, whatever she is doing: round him, not through him
	if (!her_blocked && !visiting && to_walk < p.keep && flat > 1e-3)
	{
		const double closer = wx * ux + wy * uy;
		if (closer > 0)
			wx -= ux * closer, wy -= uy * closer;
	}

	// the straight way is blocked (a fence, a car): she heads for the game's way point instead, as fast as she wanted
	// to go, never past it (no way found: the point is where she stands, and she waits)
	double reach = 1e9;
	if (p.held && !her_blocked)
	{
		// the game has her at a door: to the place before it, and there she stands
		const double dx = p.hold_x - s.x, dy = p.hold_y - s.y, d = std::hypot(dx, dy);
		const double w = d > HOLD_AT ? std::min(std::hypot(wx, wy), arrive_speed(s, d) + 0.2) : 0;
		wx = d > HOLD_AT ? dx / d * w : 0, wy = d > HOLD_AT ? dy / d * w : 0, reach = d;
	}
	else if (p.has_way && !felt_way)
	{
		const double dx = p.way_x - s.x, dy = p.way_y - s.y, d = std::hypot(dx, dy);
		const double ahead = std::cos(s.heading) * dx + std::sin(s.heading) * dy;
		if (const double w = std::hypot(wx, wy); w > 0)
		{
			if (d > 1e-3)
				wx = dx / d * w, wy = dy / d * w, reach = d;
			else
				wx = wy = 0, reach = 0; // no way: she waits where she stands
		}
		// ...at once, or before she turns back: no coasting on into what blocks her, halting beside him neither
		if (d <= 1e-3 || (p.way_back && ahead < 0))
			s.speed = 0, s.acc = 0;
		else
		{
			// a point inside the circle she turns in at this speed (a little wider than that: she is not on it yet): she
			// brakes, or her arc goes through what it leads round; one behind her, down to a walk before she turns to it: her
			// arc took her into a door's post
			const double aside = std::sqrt(std::max(0.0, d * d - ahead * ahead)), across = 2 * s.speed * s.speed / LATERAL;
			if ((ahead < 0 && s.speed > TURN_BACK_AT) || (ahead < 0 ? 1.6 : 0.6) * d * d < across * aside)
				s.speed = std::max(0.0, s.speed - WAY_BRAKE * dt), s.acc = std::min(s.acc, 0.0);
		}
	}

	// coming along, she nears him no faster than she can stop short of him should he stand
	double closing = 0, room = 0;
	auto ahead_of_her = [&](double vx, double vy) {
		if (to_walk > flat) // round a wall, as near as the way's length
			closing = std::max(0.0, vx * ux + vy * uy), room = to_walk - p.keep;
		else
			line_ahead(tx, ty, vx, vy, p.keep, closing, room);
	};
	if (s.mode == Mode::Follow && !her_blocked)
	{
		const double w = std::hypot(wx, wy);
		ahead_of_her(wx, wy);
		if (w > 1e-4 && closing > 0 && room > 0)
		{
			const double most = nearing_top(room, std::max(0.0, (s.rvx * wx + s.rvy * wy) / w), s.speed);
			if (closing > most)
				wx *= most / closing, wy *= most / closing;
		}
	}
	// her gait carries her toward the velocity she wants; standing about with her stride still on, or up at his personal
	// space while he stands, she halts as a person does
	ahead_of_her(std::cos(s.heading) * s.speed, std::sin(s.heading) * s.speed);
	if (s.bracing && (s.speed <= 0 || (closing <= 0.05 && closing < 0.5 * s.speed) || s.mode == Mode::Roam || her_blocked))
		s.bracing = false;
	if (!s.bracing && s.mode != Mode::Roam && !her_blocked && v < WALKING && closing > 0 && s.speed > 0 &&
		halt_distance(s.speed, s.acc) * (closing / s.speed) + closing * dt >= room)
		s.bracing = true;
	const bool braking = !her_blocked && ((s.mode == Mode::Idle && s.speed > 0) || s.bracing);
	if (braking)
		halt_short(s.speed, s.acc, closing, room, dt);
	else
		gait(s, wx, wy, dt);
	double mx = std::cos(s.heading) * s.speed * dt, my = std::sin(s.heading) * s.speed * dt;
	const double md = std::hypot(mx, my);
	if (md > reach)
		mx *= reach / md, my *= reach / md;
	// inside his personal space no step of hers takes her nearer him (her gait may still be turning away; a halt may
	// carry her SPACE_GIVE in): what is left is her speed
	if (!her_blocked && !visiting && to_walk < p.keep - SPACE_GIVE && flat > 1e-3)
	{
		const double closer = mx * ux + my * uy;
		if (closer > 0)
		{
			mx -= ux * closer, my -= uy * closer;
			s.speed = std::hypot(mx, my) / dt, s.acc = std::min(s.acc, 0.0);
		}
	}
	return { true, mx, my, wx, wy };
}

/// ...and the rest of it: she went (x, y) of the step she wanted.
inline void moved(Her &s, const Player &p, const Want &w, double x, double y, double dt)
{
	const double wx = w.vx, wy = w.vy, flat = std::hypot(p.x - s.x, p.y - s.y);
	if (!p.carried && !p.held)
		s.headway.add(dt, std::hypot(wx, wy), w.x, w.y, x, y, std::min(1.0, p.pace_by));
	s.x += x, s.y += y;
	// up against something her stride is what it lets through and a lean: no speed builds up into a wall
	if (const double step = std::hypot(w.x, w.y), went = std::hypot(x, y); step > Headway::LEAN * dt && went < 0.1 * step)
		s.speed = std::min(s.speed, went / dt + Headway::LEAN), s.acc = std::min(s.acc, 0.0);
	// her speed is her gait's (a way point reached mid-frame shortens the step, not her stride)
	s.vx = x / dt, s.vy = y / dt;
	if (w.resting)
	{
		s.goal_x = s.x, s.goal_y = s.y;
		return;
	}

	// facing: where she goes; standing, she turns to him - from a little way off once he is well to her side, close by
	// (he came up to her) to his face almost at once - and then all the way round, toward his smoothed position (turning
	// only past 35° and stopping AT 35° made her twitch left and right, PEAK 2026-12-02). After a stroll she looks around
	// a moment first, unless he is near.
	const double lx = s.look_x - s.x, ly = s.look_y - s.y;
	const bool moving = s.speed > 0.3;
	// setting off: she turns the way she will go (her gait's heading) before she walks
	const bool setting_off = !moving && std::hypot(wx, wy) > SET_OFF;
	const double fx = moving ? s.vx : setting_off ? std::cos(s.heading) : lx;
	const double fy = moving ? s.vy : setting_off ? std::sin(s.heading) : ly;
	const bool near_him = flat < std::max(2.5, p.keep * 1.5);
	if (near_him)
		s.look_around_left = 0;
	if (moving || setting_off)
		s.turning = false;
	else if (std::hypot(lx, ly) < 0.35)
		s.turning = false; // he stands in her: no bearing to keep
	else
	{
		const double off = std::fabs(wrap180(std::atan2(fy, fx) * 180.0 / PI - s.yaw));
		if (!s.turning && off > (near_him ? 12 : 35) && s.look_around_left <= 0)
			s.turning = true;
		else if (s.turning && off < 3)
			s.turning = false;
	}
	s.since_turned = s.turning ? 0 : s.since_turned + dt;
	if (std::hypot(fx, fy) > 1e-2 && (moving || setting_off || s.turning))
		s.yaw = turn(s.yaw, std::atan2(fy, fx) * 180.0 / PI, (near_him ? 200.0 : 270.0) * dt);
}

/// Both, for a game with nothing to sweep her against: she goes as far as she wants, on the ground it knows under her.
/// `stops(x, y)`: her step (x, y) of this frame would take her over an edge: she stays where she is.
template <class Stops> inline void step(Her &s, const Player &p, double dt, double ground, Stops stops)
{
	dt = std::min(dt, 0.1);
	const Want w = think(s, p, dt, ground);
	if (!w.moves)
		return;
	const bool stopped = stops(w.x, w.y);
	moved(s, p, w, stopped ? 0 : w.x, stopped ? 0 : w.y, dt);
	s.z += ((std::isnan(ground) ? p.z : ground) - s.z) * std::min(1.0, dt * 8);
}

inline void step(Her &s, const Player &p, const Motion &, double dt, double ground = NAN)
{
	step(s, p, dt, ground, [](double, double) { return false; });
}

// ---- her size as the player set it (astra_provider_size): 0.5 to 2 ----
// The laws are astra-bepinex's (GaitLaw.PaceAt, RoomLaw, HurryLaw), so that she walks alike in every game. At 1 every
// number of the brain stays exactly as it is.
constexpr double SIZE_EASE = 1.5;    // 1/s: a change comes in at this much a second at most while she is on the screen
constexpr double SIZE_OF_FAR = 0.7;  // she comes along at most this part of the way to TELEPORT
constexpr double HURRY = 1.5;        // left behind, a small one runs at most this much faster than her own run...
constexpr double HURRY_EASE = 0.4;   // 1/s: ...coming and going by this much a second
constexpr double HURRY_GAINS = 0.1;  // m/s: ...and only when it gets her there: this much faster than he goes

/// Her own paces. Smaller: by as much, her legs go as often as ever and her steps are short. Bigger: by its root, a big
/// body's steps are longer and rarer.
inline double pace_at(double size)
{
	return !(size > 0) || std::isinf(size) ? 1.0 : size < 1 ? size : std::sqrt(size);
}

/// How much farther off a big one stands, or at twice her size she fills his view. Never under 1.
inline double wider_at(double size, double start, double far_off)
{
	if (!(size > 1) || std::isinf(size))
		return 1;
	if (start > 0 && start * size > SIZE_OF_FAR * far_off)
		size = SIZE_OF_FAR * far_off / start;
	return std::max(size, 1.0);
}

/// Her size now, and the brain's numbers fitted to it.
struct Sized
{
	double now = 1; // of the player's setting: what her body is drawn at, times the game's own size of her
	bool known = false;
	double hurry = 1;
	bool after = false;

	/// One frame, before anything asks the brain with `p`. `own`: the game's own size of her; `set`: the player's;
	/// `seen`: she is on the screen - else a change is taken at once.
	void fit(Player &p, const Her &s, double own, double set, bool seen, double dt)
	{
		if (!(set > 0) || std::isinf(set))
			set = 1;
		if (!(own > 0) || std::isinf(own))
			own = 1;
		const double by = SIZE_EASE * std::max(dt, 0.0);
		if (!known || !seen || !s.placed || s.vanish_left > 0 || std::fabs(set - now) <= by)
			now = set, known = true;
		else
			now += set > now ? by : -by;

		const double run = p.max_speed * own * pace_at(now); // (jog is her pace beside him, not the run she catches up at)
		const double trot = p.jog > 0 ? p.jog * own : p.max_speed * own; // at her usual size
		catch_up(p, s, run, trot * pace_at(now), dt);
		const double wide = wider_at(now, p.follow_start, p.teleport);
		if (p.roam_radius > 0)
			p.roam_radius += p.keep * (wide - 1); // as wide a ground to stroll on as ever
		p.keep *= wide, p.follow_start *= wide, p.back *= wide, p.side *= wide;
		p.calm_far *= wide, p.far_off *= wide;
		p.wider = wide;
		p.her_scale = own * now;
		p.pace_by = own * pace_at(now);
		p.max_speed *= p.pace_by, p.jog *= p.pace_by, p.calm *= p.pace_by;
		if (hurry > 1)
			p.max_speed = run * hurry, p.jog = p.jog > 0 ? std::max(p.jog, after ? run * hurry : std::min(run * hurry, trot)) : 0;
	}

private:
	/// A small one's run is slow and he is as fast as ever: she hurries far behind him, till she is with him again, and
	/// while he goes on faster than she trots - else she would drop behind, hurry and drop behind again, over and over.
	/// Only when that keeps her with him: after one who runs faster still she keeps her own pace, and is put beside him
	/// past TELEPORT.
	void catch_up(const Player &p, const Her &s, double run, double trot, double dt)
	{
		double want = 1;
		if (now < 1 && s.placed && run > 0)
		{
			const double most = std::min(HURRY, 1 / now), apart = std::hypot(p.x - s.x, p.y - s.y);
			if (apart > std::min(2 * p.follow_start, p.teleport / 2))
				after = true;
			else if (!(apart > p.follow_start))
				after = false;
			const double his = std::hypot(s.rvx, s.rvy);
			if ((after || his > 0.85 * trot) && his < run * most - HURRY_GAINS)
				want = most;
		}
		else
			after = false;
		const double by = HURRY_EASE * std::max(dt, 0.0);
		hurry += std::clamp(want - hurry, -by, by);
	}
};
} // namespace astra::follow
