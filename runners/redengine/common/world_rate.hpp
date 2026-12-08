// world_rate.hpp - how fast a game's WORLD runs against the wall clock, read off its simulation clock (Cyberpunk's
// GetSimTime): the scale a REDengine provider tells the add-on (astra_provider_time), so her body slows with a
// Sandevistan, a scanner's slow-down, a bullet time (her engine's `time` message; her voice does not slow).
//
// Measured 2026-12-08 in Cyberpunk: the simulation clock runs 10 M ticks a second in play, 0.15-0.41 of that while the
// scanner is up (0.15 with a gang member under it, 13:10), and stops on a loading screen and in a pause menu.
//
// Fed every provider tick with the wall clock and the simulation clock (seconds). The rate is taken over the last
// kWindow of the wall (one tick's step is noise: the simulation advances in the game's own steps), rounded to kStep,
// and held inside a dead band, so a rate at a step's edge is not said again every tick. Near 1 is the world's own rate
// (NaN). A world that stands still - a pause, a load, the photo mode - is no rate either (NaN): the provider hides
// her there or lets her pose, it never freezes her. A slow-down from the world's own rate is said only once it has
// lasted kSettle: the photo mode runs the world down to a stop (0.9 to 0.2 in 0.2 s, then still - live 2026-12-08), and
// said at once that ramp flashed her pack's slow-world trail as the photo mode began. Portable C++
// (tests/world_rate_tests.cpp).
#pragma once

#include <cmath>
#include <cstddef>
#include <limits>

namespace astra::world_rate
{
class Rate
{
public:
	static constexpr double kWindow = 0.25;  // s of the wall the rate is measured over
	static constexpr double kStep = 0.05;    // the rate is said in steps of this
	static constexpr double kNear = 0.07;    // within this of 1: the world's own rate
	static constexpr double kStill = 0.02;   // below this the world stands still (a pause): no rate
	static constexpr double kMax = 4.0;      // her engine's bound (MAX_WORLD_TIME)
	static constexpr double kSettle = 0.5;   // s a change from the world's own rate must last before it is said

	/// One tick: `wall`, `sim` in seconds (any origin; each increasing), `shown`: she is in the world this tick (not
	/// hidden by a menu, a load, a pause). The scale to say - NaN: the world's own rate.
	float tick(double wall, double sim, bool shown)
	{
		if (!shown || !(wall == wall) || !(sim == sim))
		{
			m_n = 0;
			m_said = kOwn;
			m_since = -1;
			return m_said;
		}
		// a clock that went back (a new session, a load) starts the history over
		if (m_n && (wall < m_wall[newest()] || sim < m_sim[newest()]))
			m_n = 0, m_since = -1;
		push(wall, sim);
		// the newest sample at least kWindow old, if the history reaches that far
		for (size_t back = 1; back < m_n; ++back)
		{
			const size_t i = (m_head + kRing - 1 - back) % kRing;
			const double span = wall - m_wall[i];
			if (span < kWindow)
				continue;
			const double rate = (sim - m_sim[i]) / span;
			m_said = settle(decide(rate, m_said), wall);
			return m_said;
		}
		return m_said;
	}

	/// The scale held for `rate` given the one said before (`said`, NaN: own) - the rounding and the dead band.
	static float decide(double rate, float said)
	{
		if (!(rate >= kStill) || std::fabs(rate - 1.0) <= kNear)
			return kOwn;
		if (said == said && std::fabs(rate - double(said)) < kStep * 0.75)
			return said;
		const double q = std::round(rate / kStep) * kStep;
		return float(q < kStep ? kStep : (q > kMax ? kMax : q));
	}

	static constexpr float kOwn = std::numeric_limits<float>::quiet_NaN();

private:
	/// `next` as it may be said at `wall`: its own rate (or a still world) and a step of a change already said at once;
	/// a change from the world's own rate only once it has lasted kSettle (a world that runs down to a stop within it -
	/// the photo mode - never was one).
	float settle(float next, double wall)
	{
		if (!(next == next) || m_said == m_said)
		{
			m_since = -1;
			return next;
		}
		if (m_since < 0)
			m_since = wall;
		return wall - m_since >= kSettle ? next : kOwn;
	}

	static constexpr size_t kRing = 256; // ticks: 0.25 s at up to ~1000 ticks a second
	double m_wall[kRing] = {}, m_sim[kRing] = {};
	size_t m_head = 0, m_n = 0;
	float m_said = kOwn;
	double m_since = -1; // wall when a change from the world's own rate began (-1: none pending)

	size_t newest() const { return (m_head + kRing - 1) % kRing; }
	void push(double wall, double sim)
	{
		m_wall[m_head] = wall, m_sim[m_head] = sim;
		m_head = (m_head + 1) % kRing;
		if (m_n < kRing)
			++m_n;
	}
};
} // namespace astra::world_rate
