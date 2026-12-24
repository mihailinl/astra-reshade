// tests/follow_tests.cpp - her walk beside the player (runners/redengine/common/follow.hpp), played through: a slow
// stroll about a player who stands, a walk after one who has only just set off, a trot after one who goes on, a run
// only after one who runs, and a stop short of his personal space.
#include "../runners/redengine/common/follow.hpp"

#include <cstdio>
#include <cstdlib>

using namespace astra::follow;

static int g_fail = 0;
#define CHECK(c, ...)                                                                                                  \
	do                                                                                                                 \
	{                                                                                                                  \
		if (!(c))                                                                                                      \
		{                                                                                                              \
			std::printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #c);                                                   \
			std::printf(__VA_ARGS__);                                                                                  \
			std::printf("\n");                                                                                         \
			++g_fail;                                                                                                  \
		}                                                                                                              \
	} while (0)

struct World
{
	Player p;
	Her s;
	Motion m;
	double dt, t = 0;
	double fastest = 0, nearest = 1e9, farthest = 0, went_at = -1, worst_change = 0;

	World(const Player &like, double hz, uint32_t seed) : p(like), dt(1 / hz)
	{
		s.rng = seed;
		run(0, 0.5);
		clear();
	}
	void clear() { fastest = farthest = worst_change = 0, nearest = 1e9, went_at = -1, t = 0; }
	/// He goes along +x at `speed` for `seconds`.
	void run(double speed, double seconds)
	{
		for (double left = seconds; left > 1e-9; left -= dt)
		{
			p.x += speed * dt, t += dt;
			const double was = s.speed;
			step(s, p, m, dt);
			const double apart = std::hypot(p.x - s.x, p.y - s.y);
			fastest = std::max(fastest, s.speed), nearest = std::min(nearest, apart), farthest = std::max(farthest, apart);
			worst_change = std::max(worst_change, std::fabs(s.speed - was) / dt);
			if (went_at < 0 && s.speed > 0.3)
				went_at = t;
		}
	}
};

int main()
{
	Player cp; // Cyberpunk's numbers (core.cpp)
	cp.roam_radius = 4, cp.max_speed = 5.2, cp.over = 1, cp.run_off = 4.5, cp.calm = 1.6, cp.jog = 4.0;
	Player w3 = cp; // The Witcher 3's (astra_w3.cpp)
	w3.roam_radius = 5;
	Player plain; // the common ones
	const double kJog = 3.5, kSprint = 6.5;
	for (double hz : { 30.0, 60.0, 144.0 })
		for (uint32_t seed = 1; seed <= 40; ++seed)
		{
			for (const Player &like : { cp, w3, plain })
			{
				World w(like, hz, seed * 7919);
				w.run(0, 60);
				CHECK(w.fastest <= STROLL_FASTEST + 1e-6, "he stands: a stroll at %.2f m/s", w.fastest);
				CHECK(w.nearest >= like.keep - SPACE_GIVE - 0.05, "he stands: she came within %.2f m", w.nearest);
			}
			for (double pace : { 2.0, 3.5, 6.5, 8.0 }) // Geralt walks, jogs, runs, sprints
			{
				World w(w3, hz, seed * 7919);
				w.run(pace, 25);
				const double top = pace > w3.run_off ? w3.max_speed : w.farthest > w3.far_off ? w3.max_speed : w3.jog;
				CHECK(w.fastest <= top + 1e-6, "W3, he goes at %.1f m/s: she goes at %.2f", pace, w.fastest);
			}
			// he steps off a little way at his ordinary pace, and stands: a walk, never a run
			for (double metres : { 2.0, 4.0, 5.5 })
			{
				World w(cp, hz, seed * 7919);
				w.run(kJog, metres / kJog);
				w.run(0, 12);
				CHECK(w.fastest <= 2.7, "he went %.1f m: she ran at %.2f m/s", metres, w.fastest);
				CHECK(w.nearest >= cp.keep - SPACE_GIVE - 0.05, "he went %.1f m: she came within %.2f m", metres, w.nearest);
			}
			{
				World w(cp, hz, seed * 7919);
				w.run(kJog, 20); // he goes on: she keeps up at a trot
				const double apart = std::hypot(w.p.x - w.s.x, w.p.y - w.s.y);
				CHECK(w.fastest <= 4.0 + 1e-6, "he goes on, no run: she ran at %.2f m/s", w.fastest);
				CHECK(apart < 5, "he goes on: %.1f m behind him", apart);
				CHECK(w.farthest < 14, "he goes on: %.1f m off at most", w.farthest);
				w.run(0, 10);
				CHECK(w.nearest >= cp.keep - SPACE_GIVE - 0.05, "he stopped: she came within %.2f m", w.nearest);
				CHECK(w.s.speed <= STROLL_FASTEST + 1e-6 && w.worst_change <= HARD_BRAKE + 0.1, "he stopped: a change of %.1f m/s2", w.worst_change);
			}
			{
				World w(cp, hz, seed * 7919);
				w.run(kSprint, 5); // he runs off: she runs at once
				CHECK(w.fastest > 4.8 && w.fastest <= 5.2 + 1e-6, "he sprints: she runs at %.2f m/s", w.fastest);
			}
			{
				Player low = cp; // he sneaks: never faster than her crouched walk carries her, and she keeps up
				low.max_speed = 2.0;
				World w(low, hz, seed * 7919);
				w.run(1.5, 20);
				CHECK(w.fastest <= 2.0 + 1e-6, "he sneaks: she goes at %.2f m/s", w.fastest);
				CHECK(std::hypot(w.p.x - w.s.x, w.p.y - w.s.y) < 4.5, "he sneaks: she fell behind");
			}
		}
	// a stair, up and down, he at his ordinary pace: she walks after him, never put beside him in a puff; carried a floor
	// up in a lift, she is
	for (double hz : { 30.0, 60.0, 144.0 })
		for (uint32_t seed = 1; seed <= 40; ++seed)
			for (double rise : { 0.7, -0.7, 0.0 })
			{
				Player p = cp;
				Her s;
				s.rng = seed * 7919;
				Motion m;
				const double dt = 1 / hz;
				auto height = [&](double x) { return rise * std::clamp(x, 0.0, 14.0); };
				step(s, p, m, dt, 0);
				const int put = s.teleports;
				for (double t = 0; t < 12; t += dt)
				{
					if (rise != 0)
						p.x += kJog * dt, p.z = height(p.x);
					else
						p.z = std::min(4.0, t * 2);
					step(s, p, m, dt, height(s.x));
				}
				CHECK((s.teleports > put) == (rise == 0), "rise %.1f: put %d times", rise, s.teleports - put);
			}
	std::printf(g_fail ? "follow tests: %d bad\n" : "follow tests: ok, %d bad\n", g_fail);
	return g_fail ? 1 : 0;
}
