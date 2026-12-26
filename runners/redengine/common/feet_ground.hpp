// Her feet on the game's ground (provider API 6): the half every REDengine provider shares. Which of her feet gets a
// ray, the ground that cannot be under her foot, the hand-off to the add-on in glTF, the debug step, its pace and its
// log line. Each game finds the ground its own way: Cyberpunk casts a physics ray at once (cyberpunk/src/core.cpp
// trace_foot); The Witcher 3 reads its script's answer about the foot point the provider wrote a tick before
// (witcher3/src/astra_w3.cpp, the script's [64..85]).
#pragma once

#include <cmath>

namespace astra::feet
{
/// A foot farther than this from her placement (across or up) is from a picture before a teleport: no ray under it.
constexpr double kNearM = 1.0;
/// Ground more than this above her placement is not under her foot: a railing, a bench, a car's bonnet.
constexpr double kAboveHerM = 0.6;
/// The hand-off's pace: about 30 a second.
constexpr unsigned long long kEveryMs = 33;
/// The log line's pace, while some ground is found.
constexpr unsigned long long kSayEveryMs = 10000;

/// A point or a direction in the game's world (x, y, z up).
struct Game
{
	double x = 0, y = 0, z = 0;
};

/// The ground under one foot: a point on it and its up.
struct Ground
{
	Game at;
	Game up{ 0, 0, 1 };
};

/// glTF (x, y up, z) back to the game's (x, y, z up): the providers' to_gl, inverted.
inline Game from_gl(const double g[3])
{
	return { g[0], -g[2], g[1] };
}
inline void to_gl(const Game &p, double out[3])
{
	out[0] = p.x, out[1] = p.z, out[2] = -p.y;
}

/// Is a foot at `f` one of hers now, beside her placement? `size`: a big one's stride is longer.
inline bool near_her(const Game &f, const Game &her, double size = 1.0)
{
	const double near_m = kNearM * std::fmax(size, 1.0);
	return std::hypot(f.x - her.x, f.y - her.y) <= near_m && std::fabs(f.z - her.z) <= near_m;
}

/// Can ground at height `z` be under her foot, with her placed at `her_z`?
inline bool under_her(double z, double her_z)
{
	return z <= her_z + kAboveHerM;
}

/// The pace of one provider's hand-off and of its log line.
struct Pace
{
	unsigned long long next = 0, said = 0;
};

/// One hand-off of the ground under her feet, when it is time (else -1, nothing called).
/// - `feet(left, right)`: her feet as her picture last showed them, glTF; bit 0 left, bit 1 right known
///   (the add-on's astra_provider_feet).
/// - `find(k, foot, ground)`: the game's ground under foot k (0 left, 1 right) at `foot`; false: none.
/// - `send(left, right, mask)`: to the add-on (astra_provider_ground), every time - a zero mask too, so ground that is
///   gone is dropped at once.
/// - `say(fmt, ...)`: the log line, every 10 s while some ground is found.
/// `size`: hers now. `lift` raises the ground under her left foot ([debug] FootLift: a step where there is none). Returns the mask sent.
template <class Feet, class Find, class Send, class Say>
int hand_off(Pace &pace, unsigned long long now_ms, const Game &her, double size, double lift, Feet &&feet, Find &&find, Send &&send,
	Say &&say)
{
	if (now_ms < pace.next)
		return -1;
	pace.next = now_ms + kEveryMs;
	double gl[2][3] = {};
	const int known = feet(gl[0], gl[1]);
	double out[2][6] = {};
	int mask = 0;
	for (int k = 0; k < 2; ++k)
	{
		if (!(known & (1 << k)))
			continue;
		const Game f = from_gl(gl[k]);
		if (!near_her(f, her, size))
			continue;
		Ground g;
		if (!find(k, f, g) || !under_her(g.at.z, her.z))
			continue;
		if (k == 0)
			g.at.z += lift;
		to_gl(g.at, out[k]);
		to_gl(g.up, out[k] + 3);
		mask |= 1 << k;
	}
	send(out[0], out[1], mask);
	if (mask != 0 && now_ms >= pace.said)
	{
		pace.said = now_ms + kSayEveryMs;
		say("her feet's ground: left %s %.2f, right %s %.2f (her placement %.2f)", (mask & 1) ? "at" : "none", out[0][1],
			(mask & 2) ? "at" : "none", out[1][1], her.z);
	}
	return mask;
}
} // namespace astra::feet
