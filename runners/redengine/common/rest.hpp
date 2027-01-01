// rest.hpp - what she does while her player is away from the keyboard: he stands, and his view with him. Now and then,
// instead of a stroll, she sits down (on open floor, by a wall, against it), lies down, comes up to his lens and knocks on
// it, or warms up where she stands. The law and its numbers are astra-bepinex's RestLaw (v0.11.6) and AstraUE's: she rests
// alike in every game. Here is when and how long; WHERE is rest_places.hpp's, what it looks like is her animation set's
// (the tokens rest_*, include/astra_provider.h), and follow.hpp walks her there.
#pragma once

#include <algorithm>
#include <cmath>

namespace astra::rest
{
constexpr double AFTER = 45.0;    // s he has stood without moving his view: he is away
constexpr double TURNED = 5.0;    // degrees, to a side or up and down: his view moved
constexpr double STEPPED = 0.15;  // m: he moved from where he stood, too slowly for a walk by its pace
constexpr double REST_CHANCE = 0.21, OWN_CHANCE = 0.55; // each time a stroll is due: a rest, or something of her own
constexpr double EVERY = 240.0;   // s from one rest's beginning to the next at least...
constexpr double SHORTEST = 45.0, LONGEST = 130.0; // ...and how long one lasts
constexpr double OWN_AFTER = 60.0, OWN_EVERY = 600.0; // s: something of her own not before he has been away this long, and
                                  // this long from one to the next, whether he was back meanwhile or not
constexpr double CAMERA_CHANCE = 0.6; // it is a visit to his lens this often, else the warm-up
constexpr double VISIT_WAITS = 120.0; // s: no place before it: she tries again from elsewhere this long, then warms up
constexpr double PLAY_FOR = 20.5, VISIT_FOR = 12.0; // s she stands for the warm-up, and before his lens
constexpr double LIE_CHANCE = 0.15, WALL_CHANCE = 0.65, LEAN_CHANCE = 0.4;
constexpr double STILL = 0.5;     // s she has stood before she sits: her set takes a rest only from standing
constexpr double GET_UP = 2.2, GET_UP_LYING = 3.7, LEAVE_LENS = 0.6; // s she gets up before she walks (he runs off: at once)
constexpr double FAR_OFF = 10.0;  // m: the farthest from him she rests
constexpr double STEP_BACK = 0.45, STEP_BACK_FOR = 4.0; // m/s: she steps back to her place, turning; s: at most so long
constexpr double TURN_BACK = 160.0; // degrees/s
constexpr double LOOK_FOR = 6.0;  // s the game may take to answer about places
constexpr double WAVES_FOR = 4.8; // s: he came back while she knocked, and does not go: she waves to him, then steps aside

// He stands this long without moving his view: she is where he sees her, and comes into his picture when she is not. Her
// rests end in it - in this part of its half width, no less and no more than so many degrees to a side - and her strolls,
// these from the moment he stands still.
constexpr double WATCHES = 10.0, PICTURE = 0.8, PICTURE_LEAST = 15.0, PICTURE_MOST = 45.0;
constexpr int PICTURE_TRIES = 6; // no way into it after so many strolls (he faces a wall): strolls as ever, until he looks elsewhere

// Before a lens (at her usual size): this far from it, a step farther where there is no room, or farther where a lens over her would see nothing of her - her feet
// stay on the ground, so the top of her head is no lower than so many degrees under the middle of its picture.
constexpr double LENS_OFF = 0.4, LENS_STEP = 0.05, LENS_FAR = 0.75, LENS_TILT = 35.0, LENS_LOW = 1.1, CROWN = 1.3, LENS_SEES = 27.0;
// Where the game says how much its lens sees, her face is in the picture, not the top of her head alone: V's eyes and the
// camera behind Geralt are so high over her (1.6 and 1.9 m) that the law above showed her hair or had no place at all.
// But no farther than she knocks: her engine lifts her hand to a lens within 1.25 m of her right shoulder, and one farther
// she only looks at. There her eyes have to be in the picture still.
constexpr double FACE = 1.1, EYES = 1.2, EYES_IN = 1.0; // m over her ground; degrees inside the picture's lower edge
constexpr double SHOULDER = 1.07, KNOCKS = 1.2;          // m over her ground; m from it to the lens

/// How far from a lens `up` over her ground, looking `pitch` degrees up (down: negative), she stands to be seen by it.
/// `half`: degrees from the middle of its picture to the lower edge, 0: not known. `nearest`: no nearer than this. 0: there
/// is no place before it.
inline double lens_away(double up, double pitch, double scale, double half = 0, double nearest = LENS_OFF)
{
	constexpr double RAD = 3.14159265358979323846 / 180.0;
	if (!(std::fabs(pitch) <= LENS_TILT) || !(scale > 0))
		return 0;
	up /= scale;
	if (!(up + std::tan(pitch * RAD) * LENS_OFF >= LENS_LOW))
		return 0;
	const double sees = std::tan((LENS_SEES - pitch) * RAD), under = up - CROWN;
	if (half > 0)
	{
		// how far the lower edge falls in a metre (below 0: a lens looking up may have it over the level)
		const auto edge = [&](double in) { return std::tan(std::min(half - in - pitch, 80.0) * RAD); };
		const auto shows = [&](double tall, double in, double off) { return up - tall <= off * edge(in); };
		const double most = std::sqrt(std::max(0.0, KNOCKS * KNOCKS - (up - SHOULDER) * (up - SHOULDER)));
		double off = sees > 0 ? std::max(nearest, under / sees) : nearest;
		// farther shows more of her only under a lower edge that goes down
		if (edge(0) > 0 && (off > std::max(nearest, LENS_FAR) || !shows(FACE, 0, off)))
			off = std::max(off, (up - FACE) / edge(0));
		off = std::min(off, most);
		return off >= LENS_OFF && shows(EYES, EYES_IN, off) ? off * scale : 0;
	}
	if (under <= sees * nearest)
		return nearest * scale;
	return under <= sees * LENS_FAR ? under / sees * scale : 0;
}

enum class Kind
{
	None,
	Floor,
	Lie,
	Wall,
	Lean,
	Camera,
	Play,
	Stand, // no rest: a stroll, its way felt as a rest's is
};

inline const char *token(Kind k)
{
	switch (k)
	{
	case Kind::Floor: return "rest_floor";
	case Kind::Lie: return "rest_lie";
	case Kind::Wall: return "rest_wall";
	case Kind::Lean: return "rest_lean";
	case Kind::Camera: return "rest_camera";
	case Kind::Play: return "rest_play";
	case Kind::Stand:
	case Kind::None: break;
	}
	return "";
}

/// A debug setting's number: 1 floor, 2 lie, 3 wall, 4 lean, 5 camera, 6 play; anything else: none.
inline Kind kind_of(int n) { return n >= 1 && n <= 6 ? static_cast<Kind>(n) : Kind::None; }

inline double gets_up(Kind k) { return k == Kind::Lie ? GET_UP_LYING : k == Kind::Camera ? LEAVE_LENS : GET_UP; }

/// A place to rest at: her feet, the way she faces there (degrees), what she does.
struct Place
{
	double x = 0, y = 0, z = 0, yaw = 0;
	Kind kind = Kind::None;
	// the way there goes round him: by here first
	bool round = false;
	double by_x = 0, by_y = 0;
};

enum class Phase
{
	None,
	Look, // a rest is due: the caller looks for a place (follow.hpp rest_take, rest_none)
	Walk, // she walks there
	Back, // she steps into it and turns
	Down, // she rests
	Up,   // she gets up
};

struct State
{
	double away_for = 0, view = 0, tilt = 0, at_x = 0, at_y = 0;
	bool known = false;
	double again = 0, own = 0; // s until the next rest, the next thing of her own
	double visit_since = -1;   // she means to visit his lens: since he had been away this long
	int into = 0;              // her strolls into his picture that have not brought her there
	bool off_map = false;      // the game knew no way for her last stroll: the next is felt out line by line
	bool waving = false;       // Up: she waves to him before she goes
	Phase phase = Phase::None;
	Kind looks_for = Kind::None; // Look: Camera, Stand, or any rest (Floor)
	int looks = 0;               // counts them: a new one is a new search
	Place to;
	double left = 0, still = 0, playing = 0;
	// debug: her waits this many times shorter; one kind only, each time a stroll is due
	double haste = 1;
	Kind only = Kind::None;
	// the tokens to raise, in order (raise_rests)
	const char *said[4] = {};
	int says = 0;

	void say(const char *t)
	{
		if (says < 4)
			said[says++] = t;
	}
	double after() const { return AFTER / haste; }
	bool away() const { return away_for >= after(); }
	bool watched() const { return away_for >= WATCHES; }
	/// She is at her place: follow.hpp does not walk her.
	bool resting() const { return phase == Phase::Back || phase == Phase::Down || phase == Phase::Up; }
	bool visiting() const { return phase == Phase::Walk && to.kind == Kind::Camera; }

	/// One frame: whether he `stands` (nothing else of the game's going on), the way his view goes, where he is.
	void watch(double dt, bool stands, double view_now, double tilt_now, double x, double y)
	{
		again = std::max(0.0, again - dt), own = std::max(0.0, own - dt);
		if (!away())
			visit_since = -1;
		if (!stands || !known || std::fabs(std::remainder(view_now - view, 360.0)) > TURNED ||
			std::fabs(tilt_now - tilt) > TURNED || std::hypot(x - at_x, y - at_y) > STEPPED)
			away_for = 0, into = 0, view = view_now, tilt = tilt_now, at_x = x, at_y = y, known = true;
		else
			away_for += dt;
	}

	/// Whatever puts her elsewhere or sends her off ends it.
	void drop()
	{
		if (phase == Phase::Down)
			say("rest_end");
		phase = Phase::None;
	}
};

/// Raise, through `raise(token)`, what her rest said since the last call. Before raise_puffs(): of a frame's tokens the
/// last one wins, and a puff is it.
template <class Raise> inline void raise_rests(State &r, Raise raise)
{
	for (int i = 0; i < r.says; ++i)
		raise(r.said[i]);
	r.says = 0;
}
} // namespace astra::rest
