// common/world_rate.hpp (how fast a REDengine game's world runs): a world at its own rate says nothing; the scanner's
// slow-down (0.30-0.41 of the simulation clock, measured in Cyberpunk 2026-12-08) is said once it has lasted
// Rate::kSettle and held through its wobble; a world that runs down to a stop (the photo mode) says nothing on its way; a
// pause, a load or a hidden tick hands her own time back - never a frozen body.
#include "../runners/redengine/common/world_rate.hpp"

#include <cmath>
#include <cstdio>

using astra::world_rate::Rate;

static int fails = 0;
static void expect(bool ok, const char *what)
{
	if (!ok)
		++fails, std::printf("FAIL: %s\n", what);
}

/// Runs `seconds` of ticks at `fps` with the world at `rate` (a wobble of +-`wobble` from tick to tick); the scale said
/// at the end, and how many times it changed.
static float run(Rate &r, double &wall, double &sim, double seconds, double rate, double wobble, int &changes, bool shown = true)
{
	const double dt = 1.0 / 144.0;
	float last = r.tick(wall, sim, shown);
	changes = 0;
	for (int i = 0; i < int(seconds / dt); ++i)
	{
		wall += dt;
		sim += dt * (rate + ((i % 2) ? wobble : -wobble));
		const float s = r.tick(wall, sim, shown);
		const bool same = (s != s && last != last) || s == last;
		changes += !same;
		last = s;
	}
	return last;
}

int main()
{
	Rate r;
	double wall = 100.0, sim = 5000.0;
	int changes = 0;
	expect(std::isnan(run(r, wall, sim, 2.0, 1.0, 0.04, changes)), "its own rate says nothing");
	expect(changes == 0, "nothing said at its own rate");
	// the scanner: about a third, wobbling - said as a short ramp down over the window (a slow-down, not a jump),
	// then held through its wobble
	run(r, wall, sim, 0.7, 0.35, 0.03, changes); // kSettle, then the ramp
	expect(changes <= 16, "a short ramp down");
	const float scan = run(r, wall, sim, 1.0, 0.35, 0.03, changes);
	expect(std::fabs(scan - 0.35f) < 0.051f, "the scanner's slow-down is said");
	expect(changes == 0, "and held through its wobble");
	// said once it has lasted kSettle (0.5 s: a ramp to a stop over 0.2 s reads as no rate only after the 0.25 s window),
	// and not before
	{
		Rate q;
		double w = 0.0, s = 0.0;
		run(q, w, s, 1.0, 1.0, 0.0, changes);
		const float early = run(q, w, s, 0.48, 0.3, 0.0, changes);
		const float soon = run(q, w, s, 0.1, 0.3, 0.0, changes);
		expect(std::isnan(early), "nothing said before kSettle");
		expect(std::fabs(soon - 0.3f) < 0.01f, "said by 0.6 s");
	}
	// the photo mode: the world runs down from 0.9 to 0.2 in 0.2 s, then stands still - nothing is said on its way (said,
	// the ramp flashed her slow-world trail as the photo mode began, live 2026-12-08), and nothing while it stands
	{
		Rate q;
		double w = 0.0, s = 0.0;
		run(q, w, s, 1.0, 1.0, 0.0, changes);
		const double dt = 1.0 / 144.0;
		bool said = false;
		for (int i = 0; i < 144 * 2; ++i)
		{
			const double t = i * dt;
			const double rate = t < 0.2 ? 0.9 - 3.5 * t : 0.0;
			w += dt, s += dt * rate;
			said = said || !std::isnan(q.tick(w, s, true));
		}
		expect(!said, "a world running down to a stop says nothing");
	}
	// back to its own rate
	expect(std::isnan(run(r, wall, sim, 1.0, 1.0, 0.0, changes)), "its own rate again");
	// a pause (the clock stops): no rate, not a frozen body
	expect(std::isnan(run(r, wall, sim, 1.0, 0.0, 0.0, changes)), "a pause is no rate");
	// hidden: her own time at once
	run(r, wall, sim, 1.0, 0.3, 0.0, changes);
	expect(std::isnan(r.tick(wall + 0.01, sim + 0.003, false)), "hidden: her own time");
	// a clock that went back (a load) starts over instead of a negative rate
	expect(std::isnan(r.tick(wall + 0.02, 1.0, true)), "a clock that went back");
	// a fast-forward is bounded
	expect(Rate::decide(9.0, Rate::kOwn) == float(Rate::kMax), "bounded");
	expect(std::fabs(Rate::decide(0.001 + Rate::kStill, Rate::kOwn) - float(Rate::kStep)) < 1e-6f, "the slowest said is a step");
	std::printf("world_rate: %s\n", fails ? "FAILED" : "ok");
	return fails ? 1 : 0;
}
