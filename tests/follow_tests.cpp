// tests/follow_tests.cpp - her walk beside the player (runners/redengine/common/follow.hpp), played through: a slow
// stroll about a player who stands, a walk after one who has only just set off, a trot after one who goes on, a run
// only after one who runs, and a stop short of his personal space.
#include "../behaviour/astra_behaviour.cpp"
#include "../runners/redengine/common/asks.hpp"
#include "../runners/redengine/common/floor_line.hpp"
#include "../runners/redengine/common/rest_places.hpp"

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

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
			p.lens_x = p.x - 2.8, p.lens_y = p.y; // the camera behind him (read only with has_lens)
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

/// A parked car between them, asked about as the games are asked (common/asks.hpp).
struct Yard
{
	double cx = 0, cy = 0, hx = 1.0, hy = 2.35; // the car: its middle, its half sizes
	Asks asks;
	double t = 0;
	mutable int lines = 0;
	int most = 0; // line tests in one frame

	bool car(double x, double y, double round) const { return std::fabs(x - cx) < hx + round && std::fabs(y - cy) < hy + round; }
	bool knows(double, double, double) const { return true; }
	bool free(double x, double y, double, bool) const { return !car(x, y, 0.3); }
	In in(double x, double y, double, bool walks, bool) const { return car(x, y, walks ? 0.1 : 0.3) ? In::Body : In::Nothing; }
	/// The straight line at the height of her knees and chest: the car is 1.5 m high.
	bool clear(double x0, double y0, double z0, double x1, double y1, double z1) const
	{
		++lines;
		for (int i = 0; i <= 400; ++i)
		{
			const double k = i / 400.0;
			if (car(x0 + (x1 - x0) * k, y0 + (y1 - y0) * k, 0) && z0 + (z1 - z0) * k + 0.5 < 1.5)
				return false;
		}
		return true;
	}
	/// One frame of hers here.
	void walk(Her &s, const Player &p, const Motion &m, double dt)
	{
		Player now = p; // the game's answers are this frame's
		t += dt, lines = 0;
		asks.ask(s, now, dt, static_cast<uint64_t>(std::llround((t + 1) * 1000)), *this);
		most = std::max(most, lines);
		step(s, now, m, dt, 0);
	}
};

/// She gathers where her star flies: he ran along +x and slows, her body 6 m behind him, her star ahead at his side.
struct Gathering
{
	World w;
	Gather g;
	double star_x, star_y;
	bool cut = false, can = true;
	int asked = 0, age = 0;

	static Player him()
	{
		Player p;
		p.has_lens = true, p.back = 0.2, p.side = 1.1;
		return p;
	}
	Gathering(double ahead, double aside) : w(him(), 60, 7)
	{
		w.run(5, 4);
		star_x = w.p.x + ahead, star_y = w.p.y + aside;
	}
	/// Up to `seconds` of number `n`, the game answering each question at the next frame by `game(x, y, z, firm)` -> free.
	template <class Game>
	void go(unsigned n, double seconds, Game game, bool silent = false)
	{
		for (double t = 0; t < seconds && !cut; t += w.dt, age += 16)
		{
			double x, y, z = 0;
			bool firm = true;
			if (!silent && gather_spot(g, x, y))
			{
				const bool free = game(x, y, z, firm);
				gather_answer(g, free, z, firm), ++asked;
			}
			cut = gather_step(g, w.s, w.p, n, age, star_x, star_y, can, w.dt);
			if (!cut)
				step(w.s, w.p, w.m, w.dt);
		}
	}
	double off_star() const { return std::hypot(w.s.x - star_x, w.s.y - star_y); }
	double apart() const { return std::hypot(w.s.x - w.p.x, w.s.y - w.p.y); }
	bool faces_him() const
	{
		return std::fabs(wrap180(std::atan2(w.p.y - w.s.y, w.p.x - w.s.x) * 180 / PI - w.s.yaw)) < 1;
	}
};

static void gathers()
{
	const auto open = [](double, double, double &, bool &) { return true; };
	{
		Gathering a(1.5, 2.0);
		const int out = a.w.s.puffs_out, in = a.w.s.puffs_in;
		a.go(1, 1, open);
		CHECK(a.cut && a.off_star() < 0.01 && a.faces_him() && a.asked == 1, "%.2f m off her star, %d asked", a.off_star(), a.asked);
		CHECK(a.w.s.puffs_out == out && a.w.s.puffs_in == in && a.w.s.speed == 0, "a cut throws no puff");
		// she stands there while the number stays, he walking off; let go, she comes along
		const double x = a.w.s.x, y = a.w.s.y;
		for (int i = 0; i < 90; ++i)
			a.w.p.x += 2 * a.w.dt, gather_step(a.g, a.w.s, a.w.p, 1, 2000, a.star_x, a.star_y, true, a.w.dt), step(a.w.s, a.w.p, a.w.m, a.w.dt);
		CHECK(std::hypot(a.w.s.x - x, a.w.s.y - y) < 1e-6, "held, she went %.2f m", std::hypot(a.w.s.x - x, a.w.s.y - y));
		for (int i = 0; i < 180; ++i)
			a.w.p.x += 2 * a.w.dt, gather_step(a.g, a.w.s, a.w.p, 0, 0, 0, 0, true, a.w.dt), step(a.w.s, a.w.p, a.w.m, a.w.dt);
		CHECK(std::hypot(a.w.s.x - x, a.w.s.y - y) > 1, "let go, she stayed behind");
		// ...at once, though he has gone no farther than 1.7 m from her
		Gathering b(0, 1.65);
		b.go(1, 1, open);
		for (int i = 0; i < 60; ++i)
			b.w.p.x += 1.4 * b.w.dt, gather_step(b.g, b.w.s, b.w.p, i < 40 ? 1 : 0, 2000, 0, 0, true, b.w.dt), step(b.w.s, b.w.p, b.w.m, b.w.dt);
		CHECK(b.apart() < b.w.p.follow_start && b.w.s.mode == Mode::Follow, "let go %.2f m off, he walking: she stood on", b.apart());
	}
	{
		// her engine never says it is over: 3 s and she goes about again
		Gathering a(1.5, 2.0);
		a.go(1, 1, open);
		double t = 0;
		for (; a.w.s.held && t < 5; t += a.w.dt)
			gather_step(a.g, a.w.s, a.w.p, 1, 2000, a.star_x, a.star_y, true, a.w.dt), step(a.w.s, a.w.p, a.w.m, a.w.dt);
		CHECK(std::fabs(t - GATHER_HOLD) < 0.05, "held %.2f s", t);
	}
	for (double far_off : { 0.4, 2.5, 8.0 })
	{
		Gathering a(0, far_off);
		a.go(1, 1, open);
		const double want = std::clamp(far_off, a.w.p.keep, a.w.p.follow_start);
		CHECK(a.cut && std::fabs(a.apart() - want) < 0.01, "her star %.1f m from him: put %.2f m from him", far_off, a.apart());
	}
	{
		// a wall on the star's side: the nearest free place to a side, by the star still
		Gathering a(0, 2.0);
		const double mx = a.w.p.x;
		a.go(1, 1, [&](double x, double, double &, bool &) { return x < mx - 0.5; });
		CHECK(a.cut && a.g.chosen >= 0 && std::fabs(GATHER_SIDES[a.g.chosen]) == 20 && a.off_star() < 0.8, "place %d, %.2f m off", a.g.chosen, a.off_star());
	}
	{
		// the edge of a drop only when there is nothing else; another floor never; a table after the floor beside it
		Gathering a(0, 2.0), b(0, 2.0), c(0, 2.0), d(0, 2.0);
		const double mx = a.w.p.x;
		a.go(1, 1, [&](double x, double, double &, bool &firm) { return firm = x > mx + 1.0, true; });
		CHECK(a.g.chosen >= 0 && std::fabs(GATHER_SIDES[a.g.chosen]) == 40, "by a drop: place %d", a.g.chosen);
		b.go(1, 1, [&](double, double, double &, bool &firm) { return firm = false, true; });
		CHECK(b.cut && b.g.chosen == 0, "drops all round: place %d", b.g.chosen);
		c.go(1, 1, [&](double, double, double &z, bool &) { return z = 1.2, true; });
		CHECK(!c.cut && !c.w.s.held && c.w.s.z == 0, "another floor all round: put at place %d", c.g.chosen);
		d.go(1, 1, [&](double x, double, double &z, bool &) { return z = std::fabs(x - mx) < 0.1 ? 0.8 : 0, true; });
		CHECK(d.g.chosen == 1 && d.w.s.z == 0, "a table: place %d at %.1f", d.g.chosen, d.w.s.z);
	}
	{
		// he stands on the brink, no floor on her star's side: her usual place, where there is one; the game silent: nothing
		Gathering e(0, 2.0);
		const double my = e.w.p.y;
		e.w.s.side = 1;
		e.go(1, 1, [&](double, double y, double &, bool &) { return y < my; });
		CHECK(e.cut && e.g.chosen == GATHER_USUAL && e.w.s.y < my && e.faces_him(), "on the brink: place %d", e.g.chosen);
		// said too long ago, or on a horse: nothing
		Gathering a(0, 2.0), b(0, 2.0), c(0, 2.0), d(-2.8, 0.2);
		a.go(1, 1, open, true);
		CHECK(!a.cut && !a.g.looking && !a.w.s.held, "a silent game: she was put");
		b.age = 600, b.go(1, 1, open);
		CHECK(!b.cut && !b.w.s.held, "a late point was acted on");
		c.can = false, c.go(1, 1, open);
		CHECK(!c.cut, "put on a horse");
		// her star at the camera: not into the lens
		d.go(1, 1, open);
		CHECK(d.cut && std::hypot(d.w.s.x - d.w.p.lens_x, d.w.s.y - d.w.p.lens_y) >= LENS_CLEAR, "into the camera");
	}
	{
		// vanishing in a puff as it comes: put once the puff has brought her, and that arrival's end is still said
		Gathering a(1.5, 2.0);
		begin_teleport(a.w.s, true, 0, 0, 0);
		const int in = a.w.s.puffs_in;
		a.go(1, 1, open);
		CHECK(a.cut && a.off_star() < 0.01 && a.w.s.puffs_in == in + 1 && a.w.s.done_left > 0, "a puff under way");
	}
}

/// He goes as he goes with a player's setting of her size in front of the brain, as the providers put it there.
struct Sizing
{
	Player like; // the game's own numbers
	World w;
	Sized z;
	double set = 1;
	bool seen = true;

	Sizing(const Player &p, double hz, uint32_t seed, double k) : like(p), w(p, hz, seed), set(k) { run(0, 0.1); }
	void run(double speed, double seconds)
	{
		for (double left = seconds; left > 1e-9; left -= w.dt)
		{
			Player p = like; // built anew every frame from the ini
			p.x = w.p.x, p.y = w.p.y, p.z = w.p.z, p.yaw = w.p.yaw;
			z.fit(p, w.s, 1, set, seen, w.dt);
			w.p = p;
			w.run(speed, w.dt);
		}
	}
	double apart() const { return std::hypot(w.p.x - w.s.x, w.p.y - w.s.y); }
};

/// Her size as the player set it: at 1 not a bit of her walk changes; smaller her paces shrink with her, bigger she
/// stands farther off; a change while they play comes in smoothly and moves her nowhere.
static void sizes(const Player &cp, const Player &w3)
{
	for (const Player &game : { cp, w3 })
	{
		// at 1 the brain is given the same numbers, to the bit, and she walks the same way
		for (double hz : { 40.0, 60.0, 144.0 })
			for (uint32_t seed = 1; seed <= 12; ++seed)
			{
				World a(game, hz, seed * 7919), b(game, hz, seed * 7919);
				Sized z;
				uint32_t rng = seed * 48271;
				bool same = true;
				double speed = 0, yaw = 0;
				for (int i = 0; i < int(hz * 90) && same; ++i)
				{
					if (i % int(hz * 3) == 0)
					{
						const double paces[] = { 0, 1.5, 3.5, 6.7, 0, 5.0, 0.6 };
						rng = rng * 1103515245u + 12345u, speed = paces[(rng >> 16) % 7], yaw = double((rng >> 8) % 360);
					}
					a.p.yaw = b.p.yaw = yaw;
					Player p = game;
					p.x = b.p.x, p.y = b.p.y, p.z = b.p.z, p.yaw = b.p.yaw;
					z.fit(p, b.s, 1, 1, i % 7 != 0, b.dt);
					b.p = p;
					a.run(speed, a.dt), b.run(speed, b.dt);
					same = a.s.x == b.s.x && a.s.y == b.s.y && a.s.yaw == b.s.yaw && a.s.speed == b.s.speed && a.s.rng == b.s.rng &&
						a.s.mode == b.s.mode && a.p.keep == b.p.keep && a.p.back == b.p.back && a.p.roam_radius == b.p.roam_radius &&
						a.p.jog == b.p.jog && a.p.max_speed == b.p.max_speed && a.p.calm == b.p.calm;
				}
				CHECK(same, "at 100%% her walk is another");
			}
		// in proportion: he walks, he stands
		for (double k : { 0.5, 0.75, 1.0, 1.5, 2.0 })
		{
			const double wide = std::max(k, 1.0), pace = k < 1 ? k : std::sqrt(k);
			double strolls = 0;
			for (uint32_t seed = 1; seed <= 8; ++seed)
			{
				Sizing a(game, 60, seed * 7919, k);
				a.run(0, 2), a.w.clear();
				a.run(1.5, 25);
				CHECK(a.w.s.teleports == 0 || k < 1, "%.0f%%: put beside a walking man", k * 100);
				CHECK(a.w.fastest <= game.max_speed * pace * (k < 1 ? HURRY : 1) + 1e-6, "%.0f%%: %.2f m/s", k * 100, a.w.fastest);
				if (k >= 0.75)
					CHECK(a.apart() < (game.follow_start + 1.5) * wide, "%.0f%%: %.1f m behind a walking man", k * 100, a.apart());
				a.run(0, 12);
				CHECK(a.apart() > game.keep * wide - SPACE_GIVE - 0.05, "%.0f%%: she stopped %.2f m from him", k * 100, a.apart());
				a.w.clear();
				a.run(0, 120);
				strolls = std::max(strolls, a.w.fastest);
				CHECK(a.w.nearest > game.keep * wide - SPACE_GIVE - 0.05 && a.w.farthest < (game.roam_radius + game.keep * (wide - 1)) + 1.6,
					"%.0f%%: strolled %.2f to %.2f m from him", k * 100, a.w.nearest, a.w.farthest);
			}
			CHECK(strolls > 0.5 * pace && strolls <= STROLL_FASTEST * pace + 1.0 * (pace > 1 ? pace - 1 : 0) + 0.65, "%.0f%%: a stroll at %.2f m/s", k * 100, strolls);
		}
		// a change while they play: never a jump of hers, her size there within a second and never past it
		for (double from : { 0.5, 1.0, 2.0 })
			for (double to : { 0.5, 1.0, 2.0 })
				for (double speed : { 0.0, 1.5 })
				{
					Sizing a(game, 60, 5, from);
					a.run(speed, 6);
					const int puts = a.w.s.teleports;
					a.set = to;
					double was = a.z.now;
					for (int i = 0; i < 600; ++i)
					{
						const double x = a.w.s.x, y = a.w.s.y;
						a.run(speed, a.w.dt);
						const double went = std::hypot(a.w.s.x - x, a.w.s.y - y) / a.w.dt;
						if (a.w.s.teleports == puts)
							CHECK(went <= a.w.p.max_speed * 1.5 + 1, "%.1f -> %.1f: she went %.1f m/s in one frame", from, to, went);
						CHECK(std::fabs(a.z.now - was) <= SIZE_EASE * a.w.dt + 1e-9, "%.1f -> %.1f: her size jumped", from, to);
						CHECK(a.z.now >= std::min(from, to) - 1e-9 && a.z.now <= std::max(from, to) + 1e-9, "past it: %.3f", a.z.now);
						was = a.z.now;
					}
					CHECK(a.z.now == to && (a.w.s.teleports == puts || to < 1 || from < 1), "%.1f -> %.1f: her size %.3f", from, to, a.z.now);
				}
		// nobody sees her: at once. The first time too
		Sizing b(game, 60, 5, 2);
		CHECK(b.z.now == 2, "her first size is %.2f", b.z.now);
		b.seen = false, b.set = 0.5;
		b.run(0, b.w.dt);
		CHECK(b.z.now == 0.5, "unseen, her size is %.2f", b.z.now);
		for (double no : { 0.0, -1.0, double(NAN), double(INFINITY) })
		{
			b.set = no, b.run(0, b.w.dt);
			CHECK(b.z.now == 1, "a size of %.1f is %.2f", no, b.z.now);
		}
	}
	// a small one far behind: she hurries when that brings her back, and only then
	{
		Sizing a(cp, 60, 3, 0.7);
		a.run(0, 1);
		a.w.p.x += 12;
		a.run(0.0, 0.2);
		a.w.clear();
		a.run(2.6, 14); // her own run at 70% is 2.8
		CHECK(a.w.s.teleports == 0 && a.apart() < cp.follow_start + 1, "70%%: %.1f m behind after 14 s", a.apart());
		CHECK(a.w.fastest > cp.jog * 0.7 && a.w.fastest <= cp.max_speed + 1e-6, "70%%: she hurries at %.2f m/s", a.w.fastest);
		a.run(0, 6);
		CHECK(a.z.hurry == 1, "with him again she still hurries");
		Sizing b(cp, 60, 3, 0.5);
		b.run(0, 1);
		b.run(6, 2.5); // he runs off for good
		CHECK(b.z.hurry == 1, "she hurries after one she cannot catch");
		// the smallest one after a player at his ordinary pace: she lags, hurries, is with him again, and is never put there
		for (const Player &game : { cp, w3 })
			for (uint32_t seed = 1; seed <= 20; ++seed)
			{
				Sizing c(game, 60, seed * 7919, 0.5);
				c.run(0, 1), c.w.clear();
				c.run(3.5, 120);
				CHECK(c.w.s.teleports == 0 && c.w.farthest < 12, "50%%: put beside a walking man %d times, %.1f m behind", c.w.s.teleports, c.w.farthest);
				CHECK(c.w.fastest <= game.max_speed * 0.5 * HURRY + 1e-6 && c.w.worst_change < BRAKE + 0.5, "50%%: %.2f m/s, %.1f m/s2", c.w.fastest,
					c.w.worst_change);
				// ...and evenly: beside him at every ordinary pace of his, not falling behind and hurrying by turns
				for (double k : { 0.5, 0.7, 0.85 })
					for (double his : { 2.0, 2.5, 3.0, 3.5 })
					{
						Sizing e(game, 60, seed * 7919, k);
						e.run(0, 1), e.run(his, 20);
						double far = 0;
						for (int i = 0; i < 60 * 30; ++i)
							e.run(his, e.w.dt), far = std::max(far, e.apart());
						CHECK(far < 3.5, "%.0f%%, he goes at %.1f m/s: she fell %.1f m behind", k * 100, his, far);
					}
				Sizing d(game, 60, seed * 7919, 0.5);
				d.run(0, 1);
				for (int i = 0; i < 60 * 12; ++i) // faster than she can hurry: her legs no quicker than ever
				{
					d.run(4.2, d.w.dt);
					CHECK(d.z.hurry < (i < 60 * 3 ? 1.35 : 1.01), // while he sets off she cannot know yet
						"50%%: hurry x%.2f after a man at 4.2 m/s", d.z.hurry);
				}
			}
	}
	// a wall between her far place and him: the near one, on his side of it
	{
		Player p = cp;
		Her s;
		Sized z;
		z.fit(p, s, 1, 2, true, 0.016);
		s.placed = true, s.mode = Mode::Follow, s.trip_dist = 3.7, s.x = 5, s.y = 0;
		double nx, ny, x = 0, y = 0;
		nominal_spot(s, p, nx, ny);
		CHECK(std::hypot(nx, ny) > 3.6 && free_spot_around(s, p, [](double a, double b) { return std::hypot(a, b) < 2.5; }, x, y), "no place");
		CHECK(std::fabs(x * ny - y * nx) < 1e-9 && std::fabs(std::hypot(x, y) - std::hypot(nx, ny) / 2) < 1e-9, "her near place is (%.2f %.2f)", x, y);
	}
	// The Witcher 3, his camera behind him: a big one that comes up from behind does not stop behind the camera
	{
		Player filmed = w3;
		filmed.has_lens = true;
		int hidden = 0, runs = 0;
		for (uint32_t seed = 1; seed <= 40; ++seed)
			for (double seconds : { 3.0, 8.0, 20.0 })
			{
				Sizing a(filmed, 60, seed * 7919, 2);
				a.run(1.7, seconds);
				a.run(0, 9);
				const double ahead = a.w.s.x - a.w.p.lens_x;
				++runs, hidden += ahead < 0;
			}
		std::printf("200%%: behind the camera 9 s after he stopped in %d of %d\n", hidden, runs);
		CHECK(hidden * 20 <= runs, "behind the camera in %d of %d", hidden, runs);
	}
}

/// A room to rest in: walls as boxes, the floor at 0 but where a pit is. A game that casts lines at once, or a few a frame.
struct Room
{
	struct Box
	{
		double x0, y0, x1, y1, top;
	};
	std::vector<Box> boxes;
	double pit_x = 1e9; // no floor past it
	struct Step
	{
		double x, z; // nearer him than x the ground is at z: the last one that holds
	};
	std::vector<Step> steps;
	int a_frame = 64;
	size_t cast = 0;

	double ground_at(double x) const
	{
		double ground = 0;
		for (const Step &t : steps)
			ground = x < t.x ? t.z : ground;
		return ground;
	}
	astra::rest::Hit meet(const astra::rest::Ray &r) const
	{
		astra::rest::Hit h;
		const double dx = r.bx - r.ax, dy = r.by - r.ay, dz = r.bz - r.az;
		const int n = std::max(1, int(std::sqrt(dx * dx + dy * dy + dz * dz) / 0.002));
		for (int i = 0; i <= n; ++i)
		{
			const double k = double(i) / n, x = r.ax + dx * k, y = r.ay + dy * k, z = r.az + dz * k;
			bool in = z <= ground_at(x) && x < pit_x;
			for (const Box &b : boxes)
				in = in || (x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1 && z <= b.top);
			if (in)
				return { true, x, y, z };
		}
		return h;
	}
	void answer(astra::rest::Finder &f, Her &s, const Player &p)
	{
		for (int left = a_frame; left > 0 && f.wants(s, p);)
		{
			std::vector<astra::rest::Hit> h;
			for (const auto &r : f.search().asked())
				if (left-- > 0)
					h.push_back(meet(r));
			cast += h.size();
			f.search().answer(h.data(), h.size());
		}
	}
};

/// He is away: what she says to her set, frame by frame.
struct Away
{
	Player p;
	Her s;
	Motion m;
	Room room;
	astra::rest::Finder finder;
	std::vector<std::string> said;
	double t = 0, dt = 1 / 60.0;
	double moved_down = 0; // m she went between a rest's token and its end
	double nearest = 1e9;
	bool down = false;
	bool follows_ground = false; // she stands on the room's own ground, not at 0

	Away(const Player &like, uint32_t seed) : p(like)
	{
		p.rests = true;
		p.has_eye = true;
		s.rng = seed;
	}
	void frame()
	{
		t += dt;
		p.lens_x = p.eye_x, p.lens_y = p.eye_y;
		room.answer(finder, s, p);
		const double x = s.x, y = s.y;
		const bool placed = s.placed;
		step(s, p, m, dt, follows_ground ? room.ground_at(s.x) : 0);
		astra::rest::raise_rests(s.rest, [&](const char *token) {
			said.push_back(token);
			down = said.back() != "rest_end" && said.back() != "rest_play";
		});
		if (placed && down && s.vanish_left <= 0)
			moved_down += std::hypot(s.x - x, s.y - y);
		nearest = std::min(nearest, std::hypot(p.x - s.x, p.y - s.y));
	}
	void run(double seconds)
	{
		for (double end = t + seconds; t < end;)
			frame();
	}
	bool until(const char *token, double seconds)
	{
		for (double end = t + seconds; t < end;)
		{
			frame();
			if (!said.empty() && said.back() == token)
				return true;
		}
		return false;
	}
	void walk(double speed, double seconds)
	{
		for (double end = t + seconds; t < end;)
			p.x += speed * dt, p.eye_x += speed * dt, frame();
	}
};

/// He looks `view` degrees round now, his camera `back` metres behind him (0: his own eyes).
static void looks(Player &p, double view, double back)
{
	p.view = p.yaw = view;
	p.eye_x = p.x - std::cos(view * PI / 180) * back, p.eye_y = p.y - std::sin(view * PI / 180) * back;
}

/// He stands and looks one way: she is in his picture, wherever she stood and wherever he turns, and stays in it. He is
/// back while she knocks: she waves to him before she goes.
static void watched(const Player &cp, const Player &w3)
{
	struct View
	{
		const char *name;
		const Player &like;
		double back;
	};
	for (const View &v : { View{ "his eyes", cp, 0 }, View{ "from behind", w3, 2.5 }, View{ "a camera pressed to his back", w3, 0.8 } })
		for (bool off_map : { false, true })
			for (double haste : { 1.0, 12.0 })
			{
				double out = 0, all = 0, longest = 0;
				for (uint32_t seed = 1; seed <= 24; ++seed)
				{
					Away a(v.like, seed * 7127u);
					a.p.waves = true, a.s.rest.haste = haste;
					looks(a.p, 0, v.back);
					a.run(3);
					double stuck = 0, away = 0, now = 0;
					for (int turn = 0; turn < 6; ++turn)
					{
						looks(a.p, turn * 137.0 + seed * 15, v.back);
						for (double t = 0; t < 240; t += a.dt)
						{
							// nothing her last stroll could be told a way to
							stuck = off_map && std::hypot(a.s.goal_x - a.s.x, a.s.goal_y - a.s.y) > 0.3 ? stuck + a.dt : 0;
							a.p.has_way = off_map, a.p.way_x = a.s.x, a.p.way_y = a.s.y, a.p.way_stuck = stuck > 2;
							if (a.p.way_stuck)
								stuck = 0;
							a.frame();
							const bool off = off_view(a.p, a.s.x, a.s.y) > v.like.half_wide;
							now = off ? now + a.dt : 0;
							if (t > 30)
								all += a.dt, out += off ? a.dt : 0, longest = std::max(longest, now), away += off;
						}
					}
				}
				std::printf("he stands, %s%s, x%.0f: out of the picture %.2f%% of the time from 30 s on, %.0f s at most\n", v.name, off_map ? ", no way known" : "", haste, 100 * out / all, longest);
				CHECK(out < all * (haste > 1 ? 0.07 : 0.02), "%s: out of his picture %.1f%% of the time", v.name, 100 * out / all);
			}
	// the ground before his lens is not the one she comes from: how far off she stands goes by the ground there
	for (const Player &like : { cp, w3 })
		for (double rise : { -0.12, -0.04, 0.04, 0.12 })
			for (bool step : { true, false })
			{
				int stood = 0;
				for (uint32_t seed = 1; seed <= 8; ++seed)
				{
					Away a(like, seed * 7177u);
					a.s.rest.only = astra::rest::Kind::Camera;
					a.p.eye_z = like.has_lens ? 1.92 : 1.6, a.p.tilt = like.has_lens ? -9.8 : -12;
					// up (or down) to it from 1.6 m before his eyes on, a step or a slope of 1 in 10
					const double from = a.p.eye_x + 1.6;
					for (int i = 0; i < (step ? 1 : 12); ++i)
						a.room.steps.push_back({ step ? from : from - 0.1 * i, step ? rise : rise / 12 * (i + 1) });
					while (a.t < 200 && a.s.rest.phase != astra::rest::Phase::Down)
						a.frame();
					if (a.s.rest.to.kind != astra::rest::Kind::Camera || a.s.rest.phase != astra::rest::Phase::Down)
						continue;
					++stood;
					const double off = std::hypot(a.s.x - a.p.eye_x, a.s.y - a.p.eye_y), ground = a.s.rest.to.z;
					const double right = astra::rest::lens_away(a.p.eye_z - ground, a.p.tilt, 1, a.p.half_tall);
					CHECK(std::fabs(off - right) < 0.012, "%s, a %s of %.2f m: %.3f m from his lens, %.3f from the ground there", like.has_lens ? "w3" : "cp", step ? "step" : "slope", rise, off, right);
				}
				std::printf("before his lens, %s, a %s of %+.2f m: %d of 8 stood there\n", like.has_lens ? "w3" : "cp", step ? "step" : "slope", rise, stood);
				CHECK(stood == 8 || (like.has_lens && rise < 0), "%d of 8", stood); // (lower still under that lens her hand does not reach it)
			}
	// she strolls on lower ground before him than the one before his lens (The Witcher 3's camera has 3 cm to spare on
	// level ground): it is the ground at the lens that says whether she is seen there. A crate at the lens is no ground
	for (const Player &like : { cp, w3 })
		for (double low : { -0.03, -0.1, -0.4, 0.0 })
		{
			int stood = 0;
			for (uint32_t seed = 1; seed <= 8; ++seed)
			{
				Away a(like, seed * 7177u);
				a.s.rest.only = astra::rest::Kind::Camera, a.follows_ground = true;
				a.p.eye_z = like.has_lens ? 1.92 : 1.6, a.p.tilt = like.has_lens ? -9.8 : -12;
				const double place = a.p.eye_x + astra::rest::lens_away(a.p.eye_z, a.p.tilt, 1, a.p.half_tall);
				if (low == 0)
					a.room.boxes = { { a.p.eye_x + 0.1, -0.8, place + 0.6, 0.8, 0.45 } };
				else
					a.room.steps = { { 1e9, low }, { place + 0.5, 0 } };
				while (a.t < 200 && a.s.rest.phase != astra::rest::Phase::Down)
					a.frame();
				stood += a.s.rest.phase == astra::rest::Phase::Down && a.s.rest.to.kind == astra::rest::Kind::Camera;
			}
			std::printf("before his lens, %s, %s: %d of 8 stood there\n", like.has_lens ? "w3" : "cp", low == 0 ? "a crate there" : "she comes from lower ground", stood);
			CHECK(stood == (low == 0 ? 0 : 8), "%.2f m: %d of 8", low, stood);
		}
	// he faces a wall a metre off and she is behind him: a few tries, then strolls as seldom as ever - and into his picture
	// once he turns to where there is a way
	{
		int begun = 0, turned_to = 0;
		const int runs = 24;
		for (uint32_t seed = 1; seed <= runs; ++seed)
		{
			Away a(cp, seed * 7127u);
			a.room.boxes = { { 1.0, -50, 1.2, 50, 3 } };
			a.s.placed = true, a.s.x = -2.2, a.s.y = 0.3, a.s.yaw = 0;
			double stuck = 0;
			Mode was = a.s.mode;
			const auto live = [&](double seconds, bool count) {
				for (double end = a.t + seconds; a.t < end;)
				{
					const bool blocked = a.s.goal_x > 0.8 && std::hypot(a.s.goal_x - a.s.x, a.s.goal_y - a.s.y) > 0.3;
					stuck = blocked ? stuck + a.dt : 0;
					a.p.has_way = blocked, a.p.way_x = a.s.x, a.p.way_y = a.s.y, a.p.way_stuck = stuck > 2;
					if (a.p.way_stuck)
						stuck = 0;
					a.frame();
					begun += count && a.s.mode == Mode::Roam && was != Mode::Roam;
					was = a.s.mode;
				}
			};
			looks(a.p, 0, 0);
			live(60, false);
			live(240, true);
			looks(a.p, 120, 0);
			live(40, false);
			turned_to += in_picture(a.p, a.s.x, a.s.y);
		}
		std::printf("he faces a wall: %.1f strolls a minute after the first; %d of %d in his picture 40 s after he turned\n", begun / (runs * 4.0), turned_to, runs);
		CHECK(begun < runs * 4 * 5, "she paces behind him: %.1f strolls a minute", begun / (runs * 4.0));
		CHECK(turned_to >= runs - 3, "%d of %d", turned_to, runs);
	}
	// back at the lens: he turns his view, runs off, walks off past where she comes along, or her engine knows no wave
	for (const Player &like : { cp, w3 })
		for (int what = 0; what < 4; ++what)
			for (uint32_t seed = 1; seed <= 10; ++seed)
			{
				Away a(like, seed * 3571u);
				a.p.waves = what != 3;
				a.s.rest.only = astra::rest::Kind::Camera, a.s.rest.haste = 10;
				CHECK(a.until("rest_camera", 120), "never at his lens");
				a.run(2);
				a.s.rest.haste = 1; // (no second visit in this run)
				const double x = a.s.x, y = a.s.y;
				if (what == 1)
					a.walk(6, 0.6);
				else if (what == 2)
					a.p.view += 20, a.run(0.2), a.walk(1.5, 3.2);
				else
					a.p.view += 20, a.run(0.2);
				const char *const want = what == 3 ? "rest_end" : "player_back"; // (that he runs is known a moment after he moved)
				CHECK(a.said.back() == want, "way %d: said %s", what, a.said.back().c_str());
				if (what == 1)
					a.walk(6, 1.3);
				if (what == 0)
				{
					a.run(4.4);
					CHECK(std::hypot(a.s.x - x, a.s.y - y) < 1e-6 && a.s.speed == 0, "she went off waving: %.2f m", std::hypot(a.s.x - x, a.s.y - y));
					CHECK(std::fabs(wrap180(std::atan2(a.p.eye_y - a.s.y, a.p.eye_x - a.s.x) * 180 / PI - a.s.yaw)) < 2, "she waves past him");
					a.run(6);
				}
				else if (what == 2)
					a.run(4); // (she has to get up first)
				CHECK(std::hypot(a.s.x - x, a.s.y - y) > 0.3 || what == 3, "way %d: she stays: %.2f m", what, std::hypot(a.s.x - x, a.s.y - y));
				CHECK(a.said.back() == want, "way %d: then %s", what, a.said.back().c_str());
			}
}

static double off_angle(double a, double b) { return std::fabs(wrap180(a - b)); }

/// Where a stroll of hers ends, by what he does: he stands and looks one way, he walks or turns, he faces a wall.
static void strolls_end(const Player &cp, const Player &w3)
{
	for (const Player *like : { &cp, &w3 })
		for (double off : { 0.0, 100.0, 180.0 }) // she stands so far off the middle of his view
		{
			const double back = like->has_lens ? 2.5 : 0;
			int in[4] = {}, picked[4] = {};
			for (uint32_t seed = 1; seed <= 400; ++seed)
				for (int how = 0; how < 4; ++how)
				{
					Player p = *like;
					p.has_eye = true;
					looks(p, 0, back);
					Her s;
					s.rng = seed * 7127u, s.placed = true;
					s.x = p.x + std::cos(off * PI / 180) * 2.6, s.y = p.y + std::sin(off * PI / 180) * 2.6;
					// he walks or turns his view; has only just stopped; has stood; and has, but nothing in his picture was free
					s.rest.away_for = how == 0 ? 0 : how == 1 ? 0.1 : 20, s.rest.into = how == 3 ? astra::rest::PICTURE_TRIES : 0;
					if (pick_roam(s, p))
						++picked[how], in[how] += in_picture(p, s.roam_x, s.roam_y);
				}
			CHECK(picked[0] > 300 && in[0] < picked[0] * 0.95, "%.0f: he walks: %d of %d strolls in his picture", off, in[0], picked[0]);
			if (off < 1)
				CHECK(picked[1] > 100 && in[1] == picked[1], "he stops, she in his picture: %d of %d strolls stay in it", in[1], picked[1]);
			else // (else on her way round him)
				CHECK(in[1] > in[0] || off > 150, "%.0f: he stops: %d of %d strolls lead into his picture", off, in[1], picked[1]);
			CHECK(in[1] == in[2] && picked[1] == picked[2], "%.0f: a moment or 20 s: %d and %d", off, in[1], in[2]);
			CHECK(off < 1 || (picked[3] > 300 && in[3] < picked[3] * 0.95), "%.0f: nothing free in it: %d of %d", off, in[3], picked[3]);
		}
}

/// He has turned and stands: she is in his picture from 10 s on, soon and on a short way, wherever the turn left her - on
/// open ground, facing a wall, with a wall to one side. Shut in with nowhere to stand in it, she does not pace about.
static void turned(const Player &cp, const Player &w3)
{
	struct Scene
	{
		const char *name;
		double ahead, left; // m from him to a wall across his view, and to one along it (his view after the turn)
	};
	for (const Player *like : { &cp, &w3 })
		for (const Scene &c : { Scene{ "open ground", 1e9, 1e9 }, Scene{ "a wall 3 m ahead", 3, 1e9 }, Scene{ "a wall 1 m ahead", 1, 1e9 }, Scene{ "a wall to his left", 1e9, 1.2 }, Scene{ "a corner", 1, 1.2 } })
			for (double by : { 90.0, -90.0, 180.0 })
			{
				const double back = like->has_lens ? 2.5 : 0, dt = 1 / 60.0;
				double out = 0, all = 0, longest = 0, came = 0, nearest = 1e9, whole = 0;
				int strolls = 0, never = 0, late = 0;
				const int runs = 60;
				const auto free = [&](double x, double y) { return x < c.ahead - 0.4 && y < c.left - 0.4; };
				for (uint32_t seed = 1; seed <= runs; ++seed)
				{
					Away a(*like, seed * 7127u);
					a.p.waves = true, a.dt = dt;
					Mode was = a.s.mode;
					const auto live = [&](double seconds, bool count) {
						double now = 0, in_at = -1;
						for (double t = 0; t < seconds; t += dt)
						{
							// a goal in a wall: the nearest free place to it (the navmesh), or one round him (a parked car's law)
							double x = 0, y = 0;
							nominal_spot(a.s, a.p, x, y);
							a.p.has_free_spot = false;
							if (!free(x, y) && like->has_lens)
								a.p.has_free_spot = true, a.p.free_x = std::min(x, c.ahead - 0.45), a.p.free_y = std::min(y, c.left - 0.45);
							else if (!free(x, y))
								a.p.has_free_spot = free_spot_around(a.s, a.p, free, a.p.free_x, a.p.free_y);
							a.frame();
							if (!count)
								continue;
							strolls += a.s.mode == Mode::Roam && was != Mode::Roam, was = a.s.mode;
							nearest = std::min(nearest, std::hypot(a.s.x - a.p.x, a.s.y - a.p.y));
							const bool off = off_view(a.p, a.s.x, a.s.y) > like->half_wide;
							in_at = in_at < 0 && !off ? t : in_at, whole += off ? dt : 0;
							if (t < 10)
								continue;
							all += dt, out += off ? dt : 0, now = off ? now + dt : 0, longest = std::max(longest, now);
						}
						if (count)
							came += in_at < 0 ? seconds : in_at, never += in_at < 0, late += in_at > 18;
					};
					if (c.ahead < 1e8)
						a.room.boxes.push_back({ c.ahead, -50, c.ahead + 1, 50, 3 });
					if (c.left < 1e8)
						a.room.boxes.push_back({ -50, c.left, 50, c.left + 1, 3 });
					looks(a.p, by, back), live(25 + seed * 0.37, false);
					looks(a.p, 0, back), live(40, true);
				}
				std::printf("he turned %4.0f, %s, %-18s: out of the picture %4.1f%% of 40 s, %4.1f%% of the time from 10 s on, %4.1f s at most; in it after %4.1f s, after 18 s in %d of %d, never in %d; %.1f strolls a minute, %.2f m from him at least\n",
					by, like->has_lens ? "w3" : "cp", c.name, 100 * whole / (runs * 40.0), 100 * out / all, longest, came / runs, late, runs, never, strolls * 60.0 / 40 / runs, nearest);
				if (c.ahead > 1.5 && c.left > 1e8)
				{
					CHECK(never == 0, "she never came into his picture");
					CHECK(std::fabs(by) > 90 || longest < 8, "out of it for %.1f s, he looking one way for 10 s and more", longest);
				}
				CHECK(nearest > 0.9, "%.2f m from him", nearest);
			}
}

/// While he is away from the keyboard: what, where, how often, and what ends it. `cp`: through his own eyes; `w3`: from
/// behind him.
static void rests(Player cp, Player w3)
{
	using astra::rest::Kind;
	cp.eye_z = 1.59, cp.view = cp.yaw = 0, cp.tilt = 0, cp.half_tall = 25.5, cp.half_wide = 40.3;
	w3.has_lens = true, w3.eye_x = -2.5, w3.eye_z = 1.92, w3.view = w3.yaw = 0, w3.tilt = -9.8, w3.half_tall = 33.5, w3.half_wide = 49.6;
	int bad = 0;
	// the place before a lens (RestLaw.LensAway's own cases)
	CHECK(astra::rest::lens_away(1.0, 0, 1) == 0, "a lens under her chest has a place");
	CHECK(astra::rest::lens_away(1.6, -40, 1) == 0 && astra::rest::lens_away(1.6, 40, 1) == 0, "a tilted one has");
	CHECK(astra::rest::lens_away(1.4, 0, 1) == 0.4 && std::fabs(astra::rest::lens_away(2.8, 0, 2) - 0.8) < 1e-9, "before his eyes");
	CHECK(std::fabs(astra::rest::lens_away(1.9, -12, 1) - 0.6 / std::tan(39 * PI / 180)) < 1e-9, "from behind him: %.2f", astra::rest::lens_away(1.9, -12, 1));
	// a lens whose picture is known has her face in it: V's eyes, the camera behind Geralt, a wide and a narrow one
	struct Lens
	{
		double up, pitch, half;
	};
	for (const Lens &l : { Lens{ 1.59, 0.0, 25.5 }, Lens{ 1.92, -9.8, 33.5 }, Lens{ 1.59, -15.0, 25.5 }, Lens{ 1.59, 0.0, 40.0 } })
	{
		const double off = astra::rest::lens_away(l.up, l.pitch, 1, l.half), reach = std::hypot(off, l.up - 1.07);
		const auto under = [&](double tall) { return l.half - l.pitch - std::atan((l.up - tall) / off) * 180 / PI; }; // degrees over the lower edge
		CHECK(off >= 0.4 && reach < 1.21 && under(1.2) >= 0.99 && (under(1.1) > -0.01 || reach > 1.19), "from %.2f m over her: %.2f m off, %.2f m from her shoulder, face %.1f, eyes %.1f degrees in", l.up,
			off, reach, under(1.1), under(1.2));
	}
	CHECK(astra::rest::lens_away(1.59, 0, 1, 10) == 0 && astra::rest::lens_away(1.92, -5, 1, 33.5) == 0 && astra::rest::lens_away(1.0, 0, 1, 30) == 0, "a scope, a lens far over her that looks level, or one under her chest has a place");
	CHECK(astra::rest::lens_away(1.4, -10, 1, 40) == 0.4 && astra::rest::lens_away(1.4, 0, 1, 40) == 0.4 && std::fabs(astra::rest::lens_away(3.18, 0, 2, 25.5) - 2 * astra::rest::lens_away(1.59, 0, 1, 25.5)) < 1e-9, "near enough, and as she grows");
	// a lens looking up: its lower edge over the level is no reason to stand far off, or not to come
	CHECK(astra::rest::lens_away(1.1, 28, 1, 33.7) == 0.4 && astra::rest::lens_away(1.1, 28, 1, 27) == 0.4 && astra::rest::lens_away(1.1, 34, 1, 20) == 0, "a lens looking up: %.2f, %.2f, %.2f m",
		astra::rest::lens_away(1.1, 28, 1, 33.7), astra::rest::lens_away(1.1, 28, 1, 27), astra::rest::lens_away(1.1, 34, 1, 20));
	CHECK(std::fabs(astra::rest::lens_away(1.59, 0, 1, 25.5) - 1.027) < 0.002 && std::fabs(astra::rest::lens_away(1.92, -9.8, 1, 33.5) - 0.847) < 0.002, "V's eyes, the camera behind Geralt: %.3f, %.3f m",
		astra::rest::lens_away(1.59, 0, 1, 25.5), astra::rest::lens_away(1.92, -9.8, 1, 33.5));

	// how often, over an hour each
	int sat = 0, own = 0, hours = 0, early = 0;
	for (const Player &like : { cp, w3 })
		for (uint32_t seed = 1; seed <= 12; ++seed)
		{
			Away a(like, seed * 7919u);
			a.room.a_frame = like.has_lens ? 8 : 64;
			double last_rest = -1e9;
			size_t seen = 0;
			for (int i = 0; i < 3600 * 60; ++i)
			{
				a.frame();
				for (; seen < a.said.size(); ++seen)
				{
					const std::string &w = a.said[seen];
					early += a.t < astra::rest::AFTER;
					if (w == "rest_camera" || w == "rest_play")
						++own;
					else if (w != "rest_end")
					{
						++sat;
						CHECK(a.t - last_rest >= astra::rest::EVERY - 0.1, "a rest %.0f s after the one before", a.t - last_rest);
						last_rest = a.t;
					}
				}
			}
			++hours;
			CHECK(a.moved_down < 1e-6, "she slid %.3f m while down", a.moved_down);
		}
	std::printf("away: %d hours, %.1f rests and %.1f things of her own an hour\n", hours, double(sat) / hours, double(own) / hours);
	CHECK(early == 0, "%d before he was away", early);
	CHECK(sat > hours * 4 && own > hours * 2, "too seldom: %d and %d in %d hours", sat, own, hours);

	// each kind, in a room with a wall on every side and a box in it
	for (const Player &like : { cp, w3 })
		for (Kind k : { Kind::Floor, Kind::Lie, Kind::Wall, Kind::Lean, Kind::Camera, Kind::Play })
			for (uint32_t seed = 1; seed <= 20; ++seed)
			{
				Away a(like, seed * 104729u);
				a.room.boxes = { { -6, 5, 6, 5.3, 3 }, { -6, -5.3, 6, -5, 3 }, { 6, -5.3, 6.3, 5.3, 3 }, { -6.3, -5.3, -6, 5.3, 3 }, { 2, 2, 3, 3, 0.6 } };
				a.room.a_frame = like.has_lens ? 8 : 64;
				a.s.rest.only = k, a.s.rest.haste = 10;
				const char *const word = astra::rest::token(k);
				if (!a.until(word, 120))
				{
					++bad;
					CHECK(false, "%s %u: never (filmed %d): %d looks, phase %d mode %d her (%.2f %.2f) to (%.2f %.2f) for %.1f", word, seed, like.has_lens, a.s.rest.looks,
						int(a.s.rest.phase), int(a.s.mode), a.s.x, a.s.y, a.s.rest.to.x, a.s.rest.to.y, a.s.rest.away_for);
					continue;
				}
				const auto &to = a.s.rest.to;
				if (k == Kind::Wall || k == Kind::Lean)
				{
					const double left = std::min({ 5 - std::fabs(a.s.y), 6 - std::fabs(a.s.x) });
					CHECK(std::fabs(left - 0.36) < 0.02, "%s %u: her feet %.2f m from the wall", word, seed, left);
					const double away_yaw = 5 - std::fabs(a.s.y) < 6 - std::fabs(a.s.x) ? (a.s.y > 0 ? -90 : 90) : (a.s.x > 0 ? 180 : 0);
					CHECK(off_angle(a.s.yaw, away_yaw) < 2, "%s %u: she faces %.0f, the wall is behind %.0f", word, seed, a.s.yaw, away_yaw);
				}
				if (k == Kind::Camera)
				{
					const double off = std::hypot(a.s.x - a.p.eye_x, a.s.y - a.p.eye_y);
					CHECK(std::fabs(off - astra::rest::lens_away(a.p.eye_z, a.p.tilt, 1, a.p.half_tall)) < 0.02 && off >= 0.39, "before his lens %.2f m off", off);
					CHECK(off_angle(a.s.yaw, 180) < 1, "she looks past it: %.0f", a.s.yaw);
					CHECK(!like.has_lens || (a.s.x < a.p.x - 0.25 && a.nearest > 0.6), "through him: %.2f m", a.nearest);
				}
				if (k != Kind::Play)
				{
					CHECK(std::hypot(a.s.x - to.x, a.s.y - to.y) < 0.01 && a.s.speed == 0, "not at her place");
					CHECK(!(a.s.x > 1.7 && a.s.x < 3.3 && a.s.y > 1.7 && a.s.y < 3.3), "%s in the box", word);
				}
				a.run(1);
				const size_t before = a.said.size();
				const uint32_t what = seed % 4;
				if (what == 0) // he walks off
					a.walk(1.5, 11);
				else if (what == 1) // he runs off
					a.walk(6, 4);
				else if (what == 2) // a fight
					a.p.rest_now = false, a.run(6);
				else // he turns his head
					a.p.view += 20, a.p.eye_x += 0, a.run(3);
				const bool ends = k == Kind::Play ? what == 2 : (what != 3 || k == Kind::Camera);
				CHECK(!ends || (a.said.size() > before && a.said[before] == "rest_end" && !a.s.rest.resting()), "%s %u: way %u did not end it (%s, phase %d, %.1f m)", word, seed, what,
					a.said.back().c_str(), int(a.s.rest.phase), std::hypot(a.p.x - a.s.x, a.p.y - a.s.y));
				CHECK(ends || k == Kind::Play || a.s.rest.phase == astra::rest::Phase::Down, "%s %u: a look of his ended it", word, seed);
				if (what < 2)
					a.run(12);
				if (what < 2)
					CHECK(std::hypot(a.p.x - a.s.x, a.p.y - a.s.y) < 12, "%s %u: she stayed behind, %.1f m", word, seed, std::hypot(a.p.x - a.s.x, a.p.y - a.s.y));
				CHECK(a.moved_down < 1e-6, "%s %u: she slid %.3f m", word, seed, a.moved_down);
			}
	// (boards all of one height, 0.35 m apart, would be a floor to the rays: these are not level)
	// nowhere: a floor with a pit all round, clutter everywhere, a lens in a corner - she strolls as ever, and says nothing
	for (uint32_t seed = 1; seed <= 10; ++seed)
	{
		Away a(cp, seed * 31u);
		for (int i = -16; i <= 16; ++i)
			a.room.boxes.push_back({ i * 0.35, -6, i * 0.35 + 0.1, 6, 0.4 + 0.11 * ((i + 16) * 3 % 5) }); // (no two lids near at one height: a comb of two passed for a floor in one run of nine)
		a.s.rest.only = seed % 2 ? Kind::Floor : Kind::Lie, a.s.rest.haste = 10;
		a.run(120);
		CHECK(a.said.empty(), "she sat down among the boxes");
		CHECK(a.s.rest.looks > 2, "she did not look");
	}
	// her engine does not take them: never asked, and she walks as ever
	{
		Away a(cp, 5);
		a.p.rests = false;
		World w(cp, 60, 5);
		a.run(600);
		CHECK(a.said.empty() && a.s.rest.looks == 0, "asked an engine that has none");
	}
	// the game's map of ways knows no way from where she stands (a place at a fence): she walks to her rest all the same
	for (const Player &like : { cp, w3 })
		for (Kind k : { Kind::Floor, Kind::Camera })
			for (uint32_t seed = 1; seed <= 10; ++seed)
			{
				Away a(like, seed * 613u);
				a.s.rest.only = k, a.s.rest.haste = 10;
				double stuck = 0;
				for (int i = 0; i < 120 * 60 && !a.s.rest.resting(); ++i)
				{
					stuck = std::hypot(a.s.goal_x - a.s.x, a.s.goal_y - a.s.y) > 0.3 ? stuck + 1.0 / 60 : 0;
					a.p.has_way = true, a.p.way_x = a.s.x, a.p.way_y = a.s.y, a.p.way_stuck = stuck > 2;
					if (a.p.way_stuck)
						stuck = 0;
					a.run(1.0 / 60);
				}
				CHECK(a.s.rest.resting(), "%s %u: she did not get there (filmed %d)", astra::rest::token(k), seed, like.has_lens);
			}
	// a pit two metres off: nobody sits over it
	for (uint32_t seed = 1; seed <= 20; ++seed)
	{
		Away a(cp, seed * 977u);
		a.room.pit_x = 2.0;
		a.s.rest.only = seed % 2 ? Kind::Floor : Kind::Lie, a.s.rest.haste = 10;
		if (a.until(astra::rest::token(a.s.rest.only), 120))
			CHECK(a.s.x < 2.0 - 0.35, "she sat at the pit's edge: %.2f", a.s.x);
	}
	// she is put elsewhere while down: her rest ends first
	{
		Away a(cp, 3);
		a.s.rest.only = Kind::Floor, a.s.rest.haste = 10;
		CHECK(a.until("rest_floor", 120), "never");
		a.p.x += 60, a.p.eye_x += 60;
		a.run(2);
		CHECK(a.said.back() == "rest_end" && std::hypot(a.p.x - a.s.x, a.p.y - a.s.y) < 6, "carried off sitting");
	}
	(void)bad;
	watched(cp, w3);
	strolls_end(cp, w3);
	turned(cp, w3);
}

// a mod had her and gives her back (take_over): in her stride toward him she goes on with him, any other way she comes to
// stand where she is; and the game's own numbers for being put beside him
static void given_back(const Player &cp)
{
	const double dt = 1 / 60.0;
	for (double way : { 0.0, 180.0 }) // toward him, away
		for (double pace : { 0.0, 1.4, 3.0 })
		{
			Her s;
			Motion m;
			Player p = cp;
			for (int i = 0; i < 60; ++i)
				step(s, p, m, dt);
			p.x = 40; // meanwhile he has gone on, and she with the mod
			const double x = 34, vx = pace * std::cos(way * PI / 180);
			take_over(s, p, x, 0, 0, way, vx, 0);
			const int puts = s.puffs_out;
			double jolt = 0, was = pace, went = 0;
			for (int i = 0; i < 180; ++i)
			{
				step(s, p, m, dt);
				jolt = std::max(jolt, std::fabs(s.speed - was)), was = s.speed;
				if (i < 60)
					went = s.x - x;
			}
			CHECK(s.puffs_out == puts, "given back at %.1f m/s, %.0f deg: put elsewhere", pace, way);
			CHECK(jolt < 0.2, "given back at %.1f m/s, %.0f deg: her pace jumped by %.2f", pace, way, jolt);
			CHECK(way != 0 || pace == 0 || went > 0.8, "given back at %.1f m/s toward him: %.2f m in a second", pace, went);
			CHECK(way == 0 || std::fabs(went) < 2, "given back at %.1f m/s away from him: %.2f m on", pace, went);
		}
	// 25 m off: put beside him where the game says 20, not where it says 60; and not for how high he is while he climbs
	for (double teleport : { 20.0, 60.0 })
		for (bool climbs : { false, true })
		{
			Her s;
			Motion m;
			Player p = cp;
			p.teleport = teleport;
			for (int i = 0; i < 60; ++i)
				step(s, p, m, dt);
			const int puts = s.puffs_out;
			(climbs ? p.z : p.x) = climbs ? 12 : 25, p.off_ground = climbs;
			for (int i = 0; i < 120; ++i)
				step(s, p, m, dt, 0);
			CHECK((s.puffs_out > puts) == (!climbs && teleport < 25), "%s, put beside him past %.0f m: %d times", climbs ? "he climbs 12 m" : "25 m off", teleport, s.puffs_out - puts);
		}
}

/// The highest floor at (x, y) between two heights, in a world given by its height at each x.
template <class Height> static double look(Height height, double x, double top, double bottom)
{
	const double z = height(x);
	return z <= top && z >= bottom ? z : NAN;
}

static void floors()
{
	const auto goes_on = [](auto height, double x0, double x1) {
		return floor_goes_on(x0, 0, height(x0), x1, 0, [&](double x, double, double top, double bottom) { return look(height, x, top, bottom); });
	};
	CHECK(goes_on([](double) { return 0.0; }, 0, 20), "level ground is a way");
	CHECK(goes_on([](double x) { return -0.5 * x; }, 0, 20), "...a slope down");
	CHECK(goes_on([](double x) { return 0.2 * std::floor(x / 0.25); }, 0, 8), "...a steep stair up");
	CHECK(goes_on([](double x) { return -0.2 * std::floor(x / 0.25); }, 0, 8), "...and down");
	CHECK(goes_on([](double x) { return x > 3 ? -0.9 : 0.0; }, 0, 8), "...a high kerb down");
	CHECK(goes_on([](double x) { return x > 3 && x < 3.3 ? NAN : 0.0; }, 0, 8), "...a crack");
	CHECK(!goes_on([](double x) { return x > 3 ? -2.0 : 0.0; }, 0, 8), "no way over a drop of two metres");
	CHECK(!goes_on([](double x) { return x > 3 ? NAN : 0.0; }, 0, 8), "...nor over an edge with nothing under it");
	CHECK(!goes_on([](double x) { return x > 3 && x < 4.5 ? NAN : 0.0; }, 0, 8), "...nor over a gap");
	CHECK(!goes_on([](double x) { return x > 3 ? NAN : 0.0; }, 0, 3.2), "...nor to a place just past the edge");
	CHECK(goes_on([](double) { return NAN; }, 0, 8), "no floor known under her: as if nobody had asked");

	// he runs along a roof, jumps over a gap (0) or walks off its edge onto a street 4 m down (1), or there is neither (2):
	// she stops before it and is put near him
	for (int what = 0; what < 3; ++what)
		for (double pace : { 1.5, 3.4, 6.0 })
		{
			if (what == 0 && pace < 3)
				continue; // no jump over 3 m at a walk
			const auto ground = [&](double x) { return what == 0 && x > 10 && x < 13 ? NAN : what == 1 && x > 10 ? -4.0 : 0.0; };
			struct World
			{
				const decltype(ground) &height;
				double floor(double x, double top, double bottom) const { return look(height, x, top, bottom); }
				bool knows(double, double, double) const { return false; }
				bool free(double, double, double, bool) const { return true; }
				In in(double, double, double, bool, bool) const { return In::Nothing; }
				bool clear(double x0, double y0, double z0, double x1, double y1, double) const
				{
					return floor_goes_on(x0, y0, z0, x1, y1, [&](double x, double, double top, double bottom) { return floor(x, top, bottom); });
				}
			} world{ ground };
			Her s;
			Asks asks;
			Motion motion;
			Player p;
			double over = 0, x = 0, z = 0, high = NAN;
			int slid = 0;
			const double dt = 1 / 60.0;
			for (double t = 0; t < 25; t += dt)
			{
				x = std::min(20.0, x + pace * dt);
				const double g = ground(x);
				z = std::isnan(g) ? 1.0 * std::sin(PI * (x - 10) / 3) : std::max(g, z - 6 * dt);
				p = {}; // each frame's own answers
				p.x = x, p.y = 0, p.z = z;
				motion.sample(p.x, p.y, t);
				asks.ask(s, p, dt, static_cast<uint64_t>(t * 1000) + 1, world);
				if (const double h = world.floor(s.x, std::max(s.z, z) + 1, std::min(s.z, z) - 3); s.placed && !std::isnan(h))
					high = h;
				const double was = s.x;
				const int puts = Asks::placings(s);
				step(s, p, dt, high, [&](double dx, double dy) {
					return at_edge(s.x, s.y, s.z, dx, dy, [&](double at, double, double top, double bottom) { return world.floor(at, top, bottom); });
				});
				if (s.placed && s.vanish_left <= 0 && std::isnan(ground(s.x)))
					over += dt;
				slid += what == 1 && puts == Asks::placings(s) && was <= 10 && s.x > 10;
			}
			const double off = std::hypot(s.x - p.x, s.y - p.y);
			CHECK(over < 0.05, "case %d, pace %.1f: she was over the gap for %.2f s", what, pace, over);
			CHECK(slid == 0, "case %d, pace %.1f: she walked over the edge %d times", what, pace, slid);
			CHECK(off < ROUND_FAR, "case %d, pace %.1f: she ended %.1f m from him", what, pace, off);
			CHECK(what < 2 || s.teleports == 0, "pace %.1f, level ground: she was put near him %d times", pace, s.teleports);
		}
}

/// The nearest two lines come to each other, m (0: they cross).
static double apart(const double (&a)[4], const double (&b)[4])
{
	const auto side = [](const double (&l)[4], double x, double y) { return (l[2] - l[0]) * (y - l[1]) - (l[3] - l[1]) * (x - l[0]); };
	if (side(a, b[0], b[1]) * side(a, b[2], b[3]) < 0 && side(b, a[0], a[1]) * side(b, a[2], a[3]) < 0)
		return 0;
	const auto off = [](const double (&l)[4], double x, double y) {
		const double dx = l[2] - l[0], dy = l[3] - l[1], d = dx * dx + dy * dy;
		const double k = d < 1e-12 ? 0 : std::clamp(((x - l[0]) * dx + (y - l[1]) * dy) / d, 0.0, 1.0);
		return std::hypot(x - l[0] - dx * k, y - l[1] - dy * k);
	};
	return std::min({ off(a, b[0], b[1]), off(a, b[2], b[3]), off(b, a[0], a[1]), off(b, a[2], a[3]) });
}

/// A gate in a long fence, and the player gone through it at a slant and standing 9 m on. A game's line is as wide as she
/// is: from where she turns the way just passes the gate's post, and a hand's breadth off that line it does not. `lens`: the
/// game is filmed from behind him.
static void gates(bool lens)
{
	int walks = 0, wide = 0, out = 0;
	double longest = 0;
	for (double gap : { 0.7, 0.8, 1.0, 1.2, 1.6 })
		for (double slant : { -65, -50, -35, -20, 0, 20, 35, 50, 65 })
			for (double pace : { 1.5, 3.4, 5.5 })
				for (double beside : { -0.6, 0.0, 0.6 })
				{
					struct World
					{
						double fence[2][4];
						bool knows(double, double, double) const { return true; }
						bool clear(double x0, double y0, double, double x1, double y1, double) const
						{
							const double way[4] = { x0, y0, x1, y1 };
							return apart(way, fence[0]) >= 0.3 && apart(way, fence[1]) >= 0.3;
						}
						bool free(double x, double y, double z, bool) const { return clear(x, y, z, x, y, z); }
						In in(double, double, double, bool, bool) const { return In::Nothing; }
					} world{ { { 0, gap / 2, 0, 60 }, { 0, -gap / 2, 0, -60 } } };
					const double c = std::cos(slant * PI / 180), n = std::sin(slant * PI / 180);
					// he goes through the middle of the gate, at right angles for the last metre each side of it
					const double way[5][2] = { { -1 - 12 * c, -12 * n - beside }, { -1, 0 }, { 1, 0 }, { 1 + 9 * c, 9 * n }, { 1 + 9 * c, 9 * n } };
					Her s;
					Asks asks;
					Motion motion;
					Player p;
					double x = way[0][0], y = way[0][1], left = 0;
					const double dt = 1 / 60.0;
					int to = 1, puts = 0;
					for (double t = 0; t < 40; t += dt)
					{
						if (to < 4 && t > 2)
						{
							const double dx = way[to][0] - x, dy = way[to][1] - y, d = std::hypot(dx, dy), go = std::min(d, pace * dt);
							if (d > 1e-9)
								x += dx / d * go, y += dy / d * go;
							if (d <= pace * dt)
								++to;
						}
						p = {};
						p.x = x, p.y = y;
						if (lens) // his camera, behind him: she goes round to his side
						{
							const int leg = std::min(to, 3);
							const double lx = way[leg][0] - way[leg - 1][0], ly = way[leg][1] - way[leg - 1][1], l = std::hypot(lx, ly);
							p.has_lens = true, p.lens_x = x - 2.8 * lx / l, p.lens_y = y - 2.8 * ly / l;
						}
						motion.sample(p.x, p.y, t);
						asks.ask(s, p, dt, static_cast<uint64_t>(t * 1000) + 1, world);
						step(s, p, motion, dt, 0);
						if (to < 4)
							puts = s.teleports;
						else if (std::hypot(s.x - x, s.y - y) > ROUND_FAR)
							left += dt;
					}
					++walks, wide += gap >= 1, longest = std::max(longest, left), out += gap >= 1 && s.teleports > puts;
				}
	std::printf("he went on through a gate%s: %d walks, longest left behind it %.1f s; a metre wide or more: put near him in %d of %d\n", lens ? ", filmed from behind" : "", walks, longest, out, wide);
	CHECK(longest < 10, "through a gate: left behind it for %.1f s", longest);
	// (a narrower one leaves her a hand's breadth: there she may be put near him instead)
	CHECK(out <= wide / 50, "through a gate a metre wide or more: put near him in %d of %d walks", out, wide);
}

/// What a game with a map of ways, doors and moving floors says through the C face (behaviour/astra_behaviour.h): a wall
/// across the way from y = -60 to 6 at x = 5, and she gets round it at its upper end.
struct FromTheGame
{
	astra_behaviour *b;
	astra_behaviour_facts f{};
	astra_behaviour_her her{};
	int late, wait = 0, asked_path = 0;
	int way = 2;          // what the map says of a way through the wall
	double longer = 0;    // ...and how much longer it says it is
	bool wall = true, room = true;
	double most_apart = 0;
	int through = 0, rests = 0;
	std::vector<astra_behaviour_question> out;
	// her rests: the room they are in, and the floor under it when it goes (Carry: from where it stood)
	Room rest_room;
	Carry floor;
	bool sees_lines = true;
	int lines = 0, most_lines = 0;
	std::vector<int> said;
	std::vector<astra_behaviour_answer_t> met;
	// another world than that wall: where nobody stands or walks (a wall, no ground)
	std::function<bool(double, double)> shut;
	std::function<int(const astra_behaviour_question &)> says; // ...or all it says of a place, of her in it and of a line
	int puts = 0, hidden = 0, in_wall = 0; // ...she was put, out of his sight, where nobody stands

	astra_behaviour_game g{};

	FromTheGame(uint32_t waits, int frames_late, uint32_t seed) : late(frames_late)
	{
		g.chance = seed * 2654435761u, g.waits = waits;
		b = astra_behaviour_new(&g);
		f.dt = 1 / 60.0, f.clock = 1, f.size = f.own_size = 1, f.seen = 1;
	}
	FromTheGame(const FromTheGame &) = delete;
	~FromTheGame() { astra_behaviour_free(b); }

	bool clear(double x0, double y0, double x1, double y1) const
	{
		if (shut)
		{
			const int n = 2 + static_cast<int>(std::hypot(x1 - x0, y1 - y0) / 0.1);
			for (int i = 0; i <= n; ++i)
				if (shut(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n))
					return false;
			return true;
		}
		return !wall || (x0 < 5) == (x1 < 5) || y0 + (y1 - y0) * (5 - x0) / (x1 - x0) > 6;
	}
	double apart() const { return std::hypot(her.x - f.x, her.y - f.y); }
	astra_behaviour_answer_t line(const astra_behaviour_question &q) const
	{
		if (!sees_lines)
			return { q.number, -1, 0, 0, 0, 0 };
		rest::Ray r{ static_cast<rest::Ray::What>(q.line), q.x, q.y, q.z, q.to_x, q.to_y, q.to_z };
		floor.back(r.ax, r.ay), floor.back(r.bx, r.by);
		rest::Hit h = rest_room.meet(r);
		floor.point(h.x, h.y);
		return { q.number, h.hit, h.x, h.y, 0, h.z };
	}
	void frame()
	{
		f.clock += f.dt, lines = 0;
		while (out.empty() || wait-- <= 0)
		{
			for (size_t i = 0; i < out.size(); ++i)
			{
				const auto &q = out[i];
				astra_behaviour_answer_t a{ q.number, 1, 0, 0, 0, 0 };
				if (q.what == ASTRA_ASK_LINE)
					a = met[i];
				else if (says && q.what != ASTRA_ASK_PATH)
					a.says = says(q);
				else if (q.what == ASTRA_ASK_FREE)
					a.says = room && !(shut && shut(q.x, q.y));
				else if (q.what == ASTRA_ASK_IN)
					a.says = 0;
				else if (q.what == ASTRA_ASK_CLEAR)
					a.says = clear(q.x, q.y, q.to_x, q.to_y);
				else if (q.what == ASTRA_ASK_PATH)
				{
					++asked_path;
					if (!clear(q.x, q.y, q.to_x, q.to_y))
						a.says = way, a.x = 5, a.y = 6.6, a.left = std::hypot(5 - q.x, 6.6 - q.y) + std::hypot(5 - q.to_x, 6.6 - q.to_y) + longer;
				}
				astra_behaviour_answer(b, &a, 1);
			}
			out.resize(16);
			out.resize(static_cast<size_t>(astra_behaviour_ask(b, &f, out.data(), 16)));
			met.clear();
			for (const auto &q : out)
				met.push_back(q.what == ASTRA_ASK_LINE ? line(q) : astra_behaviour_answer_t{}), lines += q.what == ASTRA_ASK_LINE;
			wait = late;
			if (out.empty())
				break;
		}
		astra_behaviour_question none;
		astra_behaviour_ask(b, &f, &none, 0);
		astra_behaviour_want w;
		astra_behaviour_think(b, &w);
		if (w.put && shut)
			++puts, in_wall += shut(w.x, w.y), hidden += !clear(f.x, f.y, w.x, w.y);
		const astra_behaviour_went went{ w.x + w.step_x, w.y + w.step_y, w.z };
		through += !w.put && w.moves && !clear(w.x, w.y, went.x, went.y);
		astra_behaviour_moved(b, &went, &her);
		for (int k : her.said)
			if (k)
				said.push_back(k);
		rests = w.rests, most_lines = std::max(most_lines, lines);
		if (her.placed)
			most_apart = std::max(most_apart, apart());
	}
	void run(double seconds)
	{
		for (double t = 0; t < seconds; t += f.dt)
			frame();
	}
};

/// Put beside him, she appears where the game was asked about and nowhere else, however he turned or went on while she
/// vanished; and with no room beside him where he is, not over the drop round him.
static void put_where_asked()
{
	// a town of rooms 7 m wide, a doorway in every other wall
	auto odd = [](int a, int b, int c) {
		unsigned v = a * 73856093u ^ b * 19349663u ^ c * 83492791u;
		v ^= v >> 13, v *= 0x5bd1e995;
		return ((v ^ v >> 15) & 1) != 0;
	};
	auto rooms = [&](double x, double y) {
		const int i = static_cast<int>(std::floor(x / 7)), j = static_cast<int>(std::floor(y / 7));
		const double rx = x - i * 7, ry = y - j * 7;
		return rx < 0.3 ? !(odd(i, j, 1) && ry > 3 && ry < 4.4) : ry < 0.3 && !(odd(i, j, 2) && rx > 3 && rx < 4.4);
	};
	for (int late : { 0, 3 })
		for (double pace : { 0.0, 5.0 })
		{
			int puts = 0, in_wall = 0, hidden = 0;
			for (uint32_t seed = 1; seed <= 20; ++seed)
			{
				FromTheGame g(1, late, seed);
				g.shut = rooms;
				uint32_t dice = seed * 7919;
				auto u = [&] { return (dice = dice * 1664525u + 1013904223u) / 4294967296.0; };
				double to = 0, way = 0;
				g.f.x = g.f.y = 3.5;
				for (int trip = 0; trip < 20; ++trip)
				{
					if (trip) // a lift, a ladder: he is in another room at once
						do
							g.f.x = 400 * u(), g.f.y = 400 * u();
						while (rooms(g.f.x, g.f.y));
					for (int i = 0; i < 300; ++i)
					{ // he looks about, a turn of a mouse at a time, and runs from wall to wall
						if (u() < 0.025)
							to = 360 * u();
						g.f.yaw += std::clamp(to - g.f.yaw, -6.0, 6.0);
						if (u() < 0.011)
							way = 2 * PI * u();
						const double x = g.f.x + pace * g.f.dt * std::cos(way), y = g.f.y + pace * g.f.dt * std::sin(way);
						if (rooms(x, y))
							way = 2 * PI * u();
						else
							g.f.x = x, g.f.y = y;
						g.frame();
					}
				}
				puts += g.puts, in_wall += g.in_wall, hidden += g.hidden;
			}
			CHECK(puts > 250 && !in_wall, "late %d, he goes at %.0f m/s: put in a wall %d times of %d", late, pace, in_wall, puts);
			// (running, he may be round a corner by the time she has vanished; late, by the time he is answered)
			CHECK(late || hidden <= (pace > 0 ? puts / 100 : 0), "he goes at %.0f m/s: put where he does not see her %d times of %d", pace, hidden, puts);
		}
	// he is on a rock of 1.2 m over a drop, she on the edge he came from
	for (int late : { 0, 3 })
		for (double gap : { 7.0, 10.0 })
		{
			FromTheGame g(1, late, 7);
			bool rock = false;
			g.shut = [&](double x, double y) { return !(x < 3 || (rock && std::hypot(x - 3 - gap, y) < 1.2)); };
			g.run(3);
			rock = true, g.f.x = 3 + gap;
			g.puts = 0;
			g.run(20);
			CHECK(g.puts == 1 && !g.in_wall && g.apart() < 1.2, "late %d, a rock %.0f m off: put %d times, %d of them over the drop, %.1f m off", late, gap, g.puts, g.in_wall, g.apart());
		}
}

/// He walks on along a wall that begins beside him, on her side: she goes round its end and keeps with him, be the answers
/// this frame's or three frames old. (Up at the wall's end she set off so slowly that she was taken for one standing in it
/// and called back; and with a free spot beyond it she walked along his line, not to the spot: to and fro there for up to
/// ten seconds, 25 m behind him.)
static void past_a_wall_end()
{
	for (int late : { 0, 3 })
	{
		double most = 0, stood = 0;
		int puts = 0;
		for (uint32_t seed = 1; seed <= 80; ++seed)
			for (int side : { -1, 1 })
			{
				FromTheGame g(1, late, seed);
				const auto inside = [&](double x, double y, double round) { // 0.4 m thick, its near face 1 m off his line
					return x > 10 - round && x < 60 + round && y * side > 1 - round && y * side < 1.4 + round;
				};
				g.says = [&](const astra_behaviour_question &q) -> int {
					if (q.what == ASTRA_ASK_FREE)
						return !inside(q.x, q.y, 0.3);
					if (q.what == ASTRA_ASK_IN)
						return static_cast<int>(inside(q.x, q.y, q.walks ? 0.1 : 0.3) ? In::Wall : In::Nothing);
					const int n = 2 + static_cast<int>(std::hypot(q.to_x - q.x, q.to_y - q.y) / 0.1);
					for (int i = 0; i <= n; ++i)
						if (q.what == ASTRA_ASK_CLEAR && inside(q.x + (q.to_x - q.x) * i / n, q.y + (q.to_y - q.y) * i / n, 0))
							return 0;
					return 1;
				};
				g.run(1);
				const int before = g.her.appeared;
				double still = 0;
				for (double t = 0; t < 21; t += g.f.dt)
				{
					const double x = g.her.x, y = g.her.y;
					g.f.x += 2 * g.f.dt;
					g.frame();
					// left behind, she hardly gets on
					still = g.apart() > 5 && std::hypot(g.her.x - x, g.her.y - y) < 0.3 * g.f.dt ? still + g.f.dt : 0;
					most = std::max(most, g.apart()), stood = std::max(stood, still);
				}
				puts += g.her.appeared - before;
			}
		std::printf("past a wall's end, answers %d frames late: %.1f m behind him at most, she stood %.1f s at most\n", late, most, stood);
		CHECK(most < 9 && !puts, "past a wall's end, answers %d frames late: %.1f m behind him, put near him %d times", late, most, puts);
	}
}

/// He gets over a wall she finds no way round, and goes on: she is put beside him, and never into a wall.
static void put_past_a_wall()
{
	auto rooms = [](double x, double y) { return x - std::floor(x / 7) * 7 < 0.3 || y - std::floor(y / 7) * 7 < 0.3; }; // (no doorway)
	for (double pace : { 0.0, 1.6, 5.0 })
	{
		int puts = 0, in_wall = 0, hidden = 0;
		for (uint32_t seed = 1; seed <= 30; ++seed)
		{
			FromTheGame g(1, 0, seed);
			g.shut = rooms;
			uint32_t dice = seed * 7919;
			auto u = [&] { return (dice = dice * 1664525u + 1013904223u) / 4294967296.0; };
			double way = 0;
			g.f.x = g.f.y = 3.5;
			g.run(2);
			for (int trip = 0; trip < 15; ++trip)
			{
				const double side = PI / 2 * std::floor(4 * u());
				g.f.x += 7 * std::round(std::cos(side)), g.f.y += 7 * std::round(std::sin(side));
				for (int i = 0; i < 400; ++i)
				{
					const double x = g.f.x + pace * g.f.dt * std::cos(way), y = g.f.y + pace * g.f.dt * std::sin(way);
					if (rooms(x, y) || u() < 0.011)
						way = 2 * PI * u();
					else
						g.f.x = x, g.f.y = y;
					g.frame();
				}
			}
			puts += g.puts, in_wall += g.in_wall, hidden += g.hidden;
		}
		CHECK(puts > 250 && !in_wall && hidden * 50 <= puts, "over a wall, %.1f m/s: put in a wall %d times, where he does not see her %d times of %d", pace, in_wall, hidden, puts);
	}
}

/// The game's numbers told anew every frame change nothing by themselves; others take hold as she goes, and neither her
/// rest nor her puff is cut short by them.
static void numbers_as_she_goes()
{
	auto resting = [](FromTheGame &g) { // he stands by a long wall and is away
		g.wall = false;
		g.rest_room.boxes.push_back({ -20, 4, 200, 4.3, 3 });
		g.f.rests = 1, g.f.has_eye = 2, g.f.eye_z = 1.6, g.f.half_tall = 30, g.f.half_wide = 45, g.f.haste = 10;
	};
	for (int late : { 0, 3 })
	{
		FromTheGame one(1, late, 5), two(1, late, 5);
		resting(one), resting(two);
		int apart = 0;
		for (int i = 0; i < 60 * 240; ++i)
		{
			for (FromTheGame *g : { &one, &two })
			{
				g->f.x = g->f.eye_x = i < 1200 ? i / 60.0 * 2 : 40 + (i >= 3000) * 60;
				if (g == &two)
					astra_behaviour_set(g->b, &g->g);
				g->frame();
			}
			apart += std::memcmp(&one.her, &two.her, sizeof one.her) != 0;
		}
		CHECK(!apart && one.her.vanished == 1 && !one.said.empty(), "late %d: numbers told every frame: %d frames differ, she vanished %d times, rested %zu times", late, apart, one.her.vanished, one.said.size());

		FromTheGame g(1, late, 5);
		resting(g), g.f.only = ASTRA_REST_FLOOR;
		for (int i = 0; i < 60 * 200 && g.rests != 2; ++i)
			g.frame();
		g.run(2); // (...and has said so)
		const size_t so_far = g.said.size();
		for (int i = 0; i < 60; ++i)
			g.g.top_speed = i % 2 ? 2 : 6, g.g.roam_radius = i % 2 ? 2 : 4, astra_behaviour_set(g.b, &g.g), g.frame();
		CHECK(g.rests == 2 && g.said.size() == so_far, "late %d: numbers changed while she rests: she is at %d, said %zu words more", late, g.rests, g.said.size() - so_far);

		g.f.rests = 0, g.f.x = g.f.eye_x += 100;
		for (int i = 0; i < 300; ++i)
			g.g.top_speed = i % 2 ? 2 : 6, astra_behaviour_set(g.b, &g.g), g.frame();
		CHECK(g.her.vanished == 1 && g.her.appeared == 2 && g.her.settled == 2 && g.apart() < 5, "late %d: ...in her puff: vanished %d, appeared %d, settled %d times, %.1f m off", late, g.her.vanished, g.her.appeared, g.her.settled, g.apart());
	}
	// slower from now on, and then as fast as ever
	FromTheGame g(1, 0, 5);
	g.run(2);
	double fastest[3] = {};
	for (int part = 0; part < 3; ++part)
	{
		g.g.top_speed = part == 1 ? 1 : 0, astra_behaviour_set(g.b, &g.g);
		for (int i = 0; i < 240; ++i)
		{
			g.f.x += 2 * g.f.dt;
			g.frame();
			if (i > 60)
				fastest[part] = std::max(fastest[part], g.her.speed);
		}
	}
	CHECK(fastest[0] > 1.5 && fastest[1] < 1.2 && fastest[2] > 1.5, "a top of 1 m/s for a while: %.1f, %.1f, %.1f m/s", fastest[0], fastest[1], fastest[2]);
}

/// One frame of numbers that are none leaves nothing in her; gone, she comes again as she came first.
static void odd_frames()
{
	for (int k = 0; k < 4; ++k)
	{
		FromTheGame g(1, 0, 3);
		g.run(3);
		const astra_behaviour_facts was = g.f;
		if (k == 0)
			g.f.dt = NAN;
		if (k == 1)
			g.f.carried = 2, g.f.floor_x = g.f.floor_z = NAN;
		if (k == 2)
			g.f.carried = 1, g.f.floor_yaw = INFINITY;
		const double clock = g.f.clock;
		g.frame();
		g.f = was, g.f.clock = clock + 1 / 30.0;
		if (k == 3)
		{
			astra_behaviour_question q[32];
			astra_behaviour_want w;
			g.f.x += 5;
			astra_behaviour_ask(g.b, &g.f, q, 32);
			astra_behaviour_think(g.b, &w);
			const astra_behaviour_went went{ NAN, NAN, NAN };
			astra_behaviour_moved(g.b, &went, &g.her);
		}
		g.run(5);
		CHECK(std::isfinite(g.her.x + g.her.y + g.her.z + g.her.yaw + g.her.speed) && g.her.placed && g.apart() < 5,
			"odd frame %d: she is at %.1f %.1f %.1f, %.1f m off", k, g.her.x, g.her.y, g.her.z, g.apart());
	}
	for (uint32_t waits : { 0u, 1u })
		for (bool again : { false, true })
		{ // no room anywhere: how long till she comes all the same
			FromTheGame g(waits, 0, 3);
			if (again)
				g.run(3), astra_behaviour_gone(g.b), g.her.placed = 0;
			g.room = 0;
			double t = 0;
			for (; t < 30 && !g.her.placed; t += g.f.dt)
				g.frame();
			CHECK(waits ? t > 10 && t < 21 : t < 1, "waits %u, %s: she comes after %.1f s", waits, again ? "gone before" : "the first time", t);
		}
}

/// Her rests through the C face: every kind of them, the game answering her lines at once, some frames late or never.
static void rests_from_the_game()
{
	// he looks along +x with his own eyes; a wall to her left, and a floor that ends to her right
	auto away = [](FromTheGame &g, int only) {
		g.wall = false;
		g.rest_room.boxes.push_back({ -20, 4, 20, 4.3, 3 });
		g.f.rests = g.f.waves = 1, g.f.has_eye = 2, g.f.eye_z = 1.6, g.f.half_tall = 30, g.f.half_wide = 45, g.f.haste = 10, g.f.only = only;
	};
	auto until = [](FromTheGame &g, double seconds) { // ...she says something
		for (double t = 0; t < seconds && g.said.empty(); t += g.f.dt)
			g.frame();
		return g.said.empty() ? 0 : g.said.back();
	};
	for (int late : { 0, 1, 5 })
		for (uint32_t seed = 1; seed <= 6; ++seed)
		{
			for (int only = ASTRA_REST_FLOOR; only <= ASTRA_REST_PLAY; ++only)
			{ // she takes it, and he walks off
				FromTheGame g(0, late, seed);
				away(g, only);
				const int took = until(g, 150);
				CHECK(took == only && g.most_lines <= ASTRA_LINES_MOST && (only == ASTRA_REST_PLAY || g.rests == 2), "late %d: wanted %d, she took %d; %d lines in a frame", late, only, took, g.most_lines);
				if (only == ASTRA_REST_WALL || only == ASTRA_REST_LEAN)
					CHECK(std::fabs(g.her.y - (4 - 0.36)) < 0.02 && std::fabs(wrap180(g.her.yaw + 90)) < 1, "late %d: her back to the wall: %.2f m off it, yaw %.0f", late, 4 - g.her.y, g.her.yaw);
				g.said.clear();
				g.run(1);
				const double x = g.her.x, y = g.her.y;
				for (double t = 0; t < 8; t += g.f.dt)
				{
					g.f.x -= 1.4 * g.f.dt, g.f.eye_x = g.f.x;
					g.frame();
				}
				const int up = only == ASTRA_REST_CAMERA ? ASTRA_REST_BACK : ASTRA_REST_END;
				CHECK(only == ASTRA_REST_PLAY ? g.said.empty() : g.said == std::vector<int>{ up }, "late %d, %d: he walked off, and she said %zu, the first %d", late, only, g.said.size(), g.said.empty() ? 0 : g.said[0]);
				CHECK(std::hypot(g.her.x - x, g.her.y - y) > 2 && g.her.appeared == 1, "late %d, %d: she did not come along", late, only);
			}
			{ // the game does not look: she strolls
				FromTheGame g(0, late, seed);
				away(g, ASTRA_REST_FLOOR);
				g.sees_lines = false;
				int strolls = 0, was = 0;
				for (double t = 0; t < 90; t += g.f.dt)
					g.frame(), strolls += g.her.mode == 2 && was != 2, was = g.her.mode;
				CHECK(g.said.empty() && strolls > 1, "late %d: no answers: she said %zu, %d strolls", late, g.said.size(), strolls);
			}
			{ // a mod takes her as she sits and gives her back, still: she stands, and says nothing of it; later she sits again
				FromTheGame g(0, late, seed);
				away(g, ASTRA_REST_FLOOR);
				until(g, 150);
				g.run(1), g.said.clear();
				const astra_behaviour_stride s{ g.her.x, g.her.y, g.her.z, g.her.yaw, 0, 0 };
				astra_behaviour_here(g.b, &s);
				g.frame();
				CHECK(g.said.empty() && !g.rests && std::hypot(g.her.x - s.x, g.her.y - s.y) < 0.05, "late %d: taken as she sat: she said %zu", late, g.said.size());
				g.run(1.5);
				CHECK(std::hypot(g.her.x - s.x, g.her.y - s.y) < 0.05, "late %d: taken as she sat, she walked off before she was up", late);
				CHECK(until(g, 150) == ASTRA_REST_FLOOR, "late %d: she never sat again", late);
				// ...and a fight begins: up
				g.said.clear(), g.f.busy = 1;
				g.run(0.1);
				CHECK(g.said == std::vector<int>{ ASTRA_REST_END }, "late %d: she sat through a fight", late);
			}
			{ // gone from the world as she warms up, and back: no end of it is said
				FromTheGame g(0, late, seed);
				away(g, ASTRA_REST_PLAY);
				until(g, 150);
				g.said.clear();
				astra_behaviour_gone(g.b);
				g.run(2), g.f.busy = 1, g.run(1);
				CHECK(g.said.empty() && g.her.placed, "late %d: gone as she warmed up: she said %zu", late, g.said.size());
			}
			for (double size : { 0.5, 1.5 })
			{ // of another size, her own back is at the wall
				FromTheGame g(0, late, seed);
				away(g, ASTRA_REST_WALL);
				g.f.size = size;
				CHECK(until(g, 150) == ASTRA_REST_WALL && std::fabs(4 - g.her.y - 0.36 * size) < 0.03, "late %d: of size %.1f she sat %.2f m off the wall", late, size, 4 - g.her.y);
			}
			for (int only : { ASTRA_REST_WALL, ASTRA_REST_FLOOR })
			{ // on a floor that goes and turns with both of them
				FromTheGame g(0, late, seed);
				away(g, only);
				g.run(1);
				for (double t = 0; t < 150 && g.said.empty(); t += g.f.dt)
				{
					const double turn = 9 * g.f.dt;
					const Carry step(g.f.x, g.f.y, 5 * g.f.dt, 1 * g.f.dt, 0, turn);
					double x = g.her.x, y = g.her.y;
					step.point(x, y), step.point(g.f.x, g.f.y);
					g.floor = g.floor.then(step);
					g.f.yaw += turn, g.f.view += turn, g.f.eye_x = g.f.x, g.f.eye_y = g.f.y;
					g.f.carried = 2, g.f.floor_x = x - g.her.x, g.f.floor_y = y - g.her.y, g.f.floor_yaw = turn;
					g.frame();
				}
				double x = g.her.x, y = g.her.y;
				g.floor.back(x, y);
				CHECK(!g.said.empty() && g.said[0] == only && g.her.appeared == 1, "late %d: on a floor that goes: she took %d", late, g.said.empty() ? 0 : g.said[0]);
				CHECK(only == ASTRA_REST_FLOOR || std::fabs(y - (4 - 0.36)) < 0.03, "late %d: ...%.2f m off its wall", late, 4 - y);
			}
			{ // a drop near him, and what hides half the floor from him: neither at the edge nor behind it
				FromTheGame g(0, late, seed);
				away(g, ASTRA_REST_FLOOR);
				g.rest_room.pit_x = 4;
				g.rest_room.boxes.push_back({ 2.6, -3, 2.7, 0.2, 2 });
				if (until(g, 150))
				{
					const rest::Ray r{ rest::Ray::Body, 0, 0, 1.6, g.her.x, g.her.y, 0.6 };
					CHECK(g.her.x < 4 - 0.38 && !g.rest_room.meet(r).hit, "late %d: she sat at %.2f %.2f", late, g.her.x, g.her.y);
				}
			}
		}
}

static void from_the_game()
{
	for (int late : { 0, 1, 5 })
		for (uint32_t seed = 1; seed <= 20; ++seed)
		{
			{ // the map's way round, where he never walked
				FromTheGame g(0, late, seed);
				g.run(2);
				CHECK(!g.asked_path, "late %d: asked for a way, and the game has no map", late);
				g.f.has_map = 1, g.f.x = 8;
				g.run(14);
				CHECK(g.her.appeared == 1 && g.apart() < 4.5 && !g.through, "late %d: by the map: put %d times, %.1f m off, %d steps through the wall", late, g.her.appeared - 1, g.apart(), g.through);
			}
			{ // far longer than she is ever put over: not walked
				FromTheGame g(0, late, seed);
				g.run(2);
				g.f.has_map = 1, g.longer = 200, g.f.x = 8;
				g.run(4);
				CHECK(g.her.appeared == 2 && g.apart() < 4.5 && !g.through, "late %d: too long a way: put %d times, %.1f m off", late, g.her.appeared - 1, g.apart());
			}
			{ // no way: as without a map
				FromTheGame g(0, late, seed);
				g.run(2);
				g.f.has_map = 1, g.way = 0, g.f.x = 8;
				g.run(14);
				CHECK(g.her.appeared == 2 && g.apart() < 4.5 && !g.through, "late %d: no way: put %d times, %.1f m off", late, g.her.appeared - 1, g.apart());
			}
			{ // a floor with both on it, going and turning: nothing of it is his pace or hers
				FromTheGame g(0, late, seed);
				g.wall = false;
				g.run(2);
				const double before = g.apart();
				double turned = 0;
				for (double t = 0; t < 4; t += g.f.dt)
				{
					const double by = 20 * g.f.dt, a = by * PI / 180, hx = g.her.x, hy = g.her.y, ox = g.f.x, oy = g.f.y;
					// it turns about him and takes both along at 7 m/s
					g.f.x += 7 * g.f.dt, g.f.yaw += by, turned += by;
					g.f.carried = 2, g.f.floor_yaw = by;
					g.f.floor_x = g.f.x + (hx - ox) * std::cos(a) - (hy - oy) * std::sin(a) - hx;
					g.f.floor_y = g.f.y + (hx - ox) * std::sin(a) + (hy - oy) * std::cos(a) - hy;
					g.frame();
					CHECK(g.her.mode != 1, "late %d, %.1f s: she goes after him, and he stands on the same floor", late, t);
				}
				CHECK(g.her.appeared == 1 && (g.her.mode || std::fabs(g.apart() - before) < 0.3), "late %d: on the floor: put %d times, %.2f m off, before %.2f", late, g.her.appeared - 1, g.apart(), before);
			}
			{ // a floor that takes her alone is he who walks off the other way, as fast
				FromTheGame g(0, late, seed), h(0, late, seed);
				g.wall = h.wall = false;
				g.run(2), h.run(2);
				g.f.carried = 1, g.f.floor_x = g.f.dt;
				g.run(10);
				for (double t = 0; t < 10; t += h.f.dt)
					h.f.x -= h.f.dt, h.frame();
				CHECK(g.her.appeared == 1 && g.most_apart < h.most_apart + 1, "late %d: a floor of hers: put %d times, %.1f m off at most, and %.1f after him", late, g.her.appeared - 1, g.most_apart, h.most_apart);
			}
			{ // a door on her way: she stands at it, is not stuck however long it takes, and if it stays shut is put
				FromTheGame g(0, late, seed);
				g.wall = false;
				g.run(2);
				g.f.x = 12;
				g.run(1.5);
				g.f.held = 1, g.f.hold_x = g.her.x + 2, g.f.hold_y = g.her.y;
				g.run(10);
				const double off = std::hypot(g.her.x - g.f.hold_x, g.her.y - g.f.hold_y);
				CHECK(g.her.appeared == 1 && off < 0.5 && g.her.speed < 0.1, "late %d: at a door: put %d times, %.2f m from where she is to stand, %.1f m/s", late, g.her.appeared - 1, off, g.her.speed);
				g.f.barred = 1;
				g.run(1);
				CHECK(g.her.appeared == 1, "late %d: put after a second at a shut door", late);
				g.run(2.5);
				CHECK(g.her.appeared == 2, "late %d: at a shut door: put %d times", late, g.her.appeared - 1);
			}
			{ // the first time: waits for room, and after a while does with where he is
				FromTheGame g(1, late, seed), w(1, late, seed), v(1, late, seed);
				g.wall = w.wall = v.wall = false, g.room = w.room = false;
				g.run(8);
				CHECK(!g.her.placed, "late %d: there with no room", late);
				g.room = true;
				g.run(2);
				CHECK(g.her.placed && g.her.appeared == 1 && !g.her.vanished && g.apart() > 1, "late %d: room, and not there", late);
				astra_behaviour_gone(g.b);
				g.f.x += 500;
				g.run(2);
				CHECK(g.her.placed && g.her.appeared == 2 && !g.her.vanished && g.apart() < 5, "late %d: another level: appeared %d times, vanished %d times, %.1f m off", late, g.her.appeared, g.her.vanished, g.apart());
				w.run(18);
				CHECK(!w.her.placed, "late %d: there after 18 s with no room", late);
				w.run(3);
				CHECK(w.her.placed, "late %d: not there after 21 s", late);
				v.f.floorless = 1;
				v.run(2);
				CHECK(!v.her.placed, "late %d: there over a void", late);
				v.f.floorless = 0;
				v.run(2);
				CHECK(v.her.placed, "late %d: a floor under him, and not there", late);
			}
		}
}

int main()
{
	// the walk up to him: slow near him, a brisk walk to 6 m, faster past it, a jog at most (the same numbers as Unity's)
	for (const auto &[left, want] : { std::pair{ 0.2, 0.55 }, { 3.0, 1.4425 }, { 6.0, 1.7 }, { 8.0, 2.4 }, { 18.0, 3.8 } })
		CHECK(std::fabs(walk_up(left) - want) < 1e-9, "%.1f m to go: %.3f m/s, not %.3f", left, walk_up(left), want);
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
	// The Witcher 3's camera hangs behind him: he stops, and she stops at his side in the picture, never at the camera
	{
		Player filmed = w3;
		filmed.has_lens = true;
		for (double hz : { 30.0, 60.0, 144.0 })
			for (uint32_t seed = 1; seed <= 40; ++seed)
				for (double seconds : { 1.0, 3.0, 8.0, 25.0 })
				{
					World w(filmed, hz, seed * 7919);
					w.run(6.7, seconds);
					const int puts = w.s.teleports;
					const bool far_off = w.s.put_running && std::hypot(w.p.x - w.s.x, w.p.y - w.s.y) > LENS_FAR + 1;
					w.clear();
					double took = 0;
					do
						w.run(0, w.dt), took += w.dt;
					while (took < 14 && (w.s.mode != Mode::Idle || w.s.speed > 0));
					const double lens = std::hypot(w.s.x - w.p.lens_x, w.s.y - w.p.lens_y);
					CHECK(took < 14, "he ran %.0f s and stopped: she never stands", seconds);
					CHECK(lens >= LENS_CLEAR, "he ran %.0f s and stopped: she stands %.2f m from the camera", seconds, lens);
					CHECK(w.nearest >= w3.keep - SPACE_GIVE - 0.05, "he ran %.0f s and stopped: she came within %.2f m", seconds, w.nearest);
					CHECK(w.s.teleports - puts == (far_off ? 1 : 0), "he ran %.0f s and stopped: put %d times", seconds, w.s.teleports - puts);
					CHECK(!far_off || took < 1, "he ran %.0f s and stopped: at his side after %.1f s", seconds, took);
				}
	}
	// ...and while he stands her strolls end in the picture, whichever way he faces and wherever she starts, and she does stroll
	for (double faces : { 0.0, 90.0, 180.0 })
		for (uint32_t seed = 1; seed <= 40; ++seed)
		{
			Player filmed = w3;
			filmed.has_lens = true;
			World w(filmed, 60, seed * 7919);
			w.run(1.5, 6);
			w.p.yaw = faces;
			int strolls = 0, unseen = 0, hidden = 0;
			bool was = false;
			for (double t = 0; t < 180; t += w.dt)
			{
				w.run(0, w.dt);
				const bool roams = w.s.mode == Mode::Roam;
				if (was && !roams) // she has come to where she was going
				{
					const double x = w.s.x - w.p.lens_x, y = w.s.y - w.p.lens_y; // the lens looks along +x here
					const double deep = w.p.x - w.p.lens_x;
					strolls++, unseen += x < 1.4 || std::fabs(y) > x, hidden += x > deep + 0.3 && std::fabs(y) / x * deep < 0.5;
				}
				was = roams;
			}
			CHECK(strolls >= 3, "he stands facing %.0f: %d strolls in 3 minutes", faces, strolls);
			CHECK(!unseen, "he stands facing %.0f: %d of %d strolls end out of the picture", faces, unseen, strolls);
			CHECK(!hidden, "he stands facing %.0f: %d of %d strolls end behind his back", faces, hidden, strolls);
		}
	// he stands: she stands most of the time too, a good while between two strolls, each at a pace of its own; the first
	// one comes sooner where she has just appeared, not where she has walked up to him
	for (const Player &like : { cp, w3 })
		for (uint32_t seed = 1; seed <= 40; ++seed)
		{
			World w(like, 60, seed * 7919);
			double stood = 0, first = 0, shortest = 1e9, longest = 0, walked = 0, slowest = 1e9, fastest = 0;
			int strolls = 0;
			for (double t = 0; t < 300; t += w.dt)
			{
				const bool was = w.s.mode == Mode::Roam;
				w.run(0, w.dt);
				const bool roams = w.s.mode == Mode::Roam;
				if (roams && !was)
				{
					if (strolls++)
						shortest = std::min(shortest, stood), longest = std::max(longest, stood);
					else
						first = stood;
					slowest = std::min(slowest, w.s.roam_speed), fastest = std::max(fastest, w.s.roam_speed);
				}
				stood = roams ? 0 : stood + w.dt;
				walked += roams ? w.dt : 0;
			}
			CHECK(strolls >= 6, "he stands: %d strolls in 5 minutes", strolls);
			CHECK(first <= 14, "just appeared: her first stroll after %.1f s", first);
			CHECK(shortest >= 9.9 && longest <= 30, "he stands: she stood %.1f to %.1f s between strolls", shortest, longest);
			CHECK(walked < 300 * 0.4, "he stands: she walked %.0f s of 300", walked);
			CHECK(slowest >= 0.9 && fastest <= 1.1 && fastest - slowest > 0.02, "he stands: strolls at %.2f to %.2f m/s", slowest, fastest);

			World v(like, 60, seed * 7919);
			v.run(1.5, 8); // he walks on and stops: she comes up to him and stands
			double up = 0;
			for (double t = 0; t < 40 && v.s.mode != Mode::Roam; t += v.dt)
				v.run(0, v.dt), up = v.s.mode == Mode::Follow ? 0 : up + v.dt;
			CHECK(up >= 9.9 && up <= 30, "she came up to him: a stroll %.1f s later", up);
		}
	// a slow stroll with no way to where it goes: she stands, she does not walk on the spot
	{
		World w(w3, 60, 7919);
		for (double t = 0; t < 60 && !(w.s.mode == Mode::Roam && w.s.speed > 0.4); t += w.dt)
			w.run(0, w.dt);
		CHECK(w.s.mode == Mode::Roam, "no stroll in a minute");
		w.s.roam_speed = STROLL_SLOWEST, w.p.way_stuck = true;
		w.run(0, 1);
		const double x = w.s.x, y = w.s.y;
		CHECK(w.s.mode == Mode::Idle && w.s.speed == 0, "no way for a stroll: %.2f m/s a second later", w.s.speed);
		w.run(0, 0.5);
		CHECK(w.s.x == x && w.s.y == y, "no way for a stroll: she went on");
	}
	// put beside him as he ran, she caught him up at a walk: a dash of his and a stop later she walks up, no second put
	for (uint32_t seed = 1; seed <= 40; ++seed)
		for (double dash : { 2.0, 4.0 })
		{
			Player filmed = w3;
			filmed.has_lens = true;
			World w(filmed, 60, seed * 7919);
			w.run(6.7, 25);
			CHECK(w.s.put_running, "the long run never left her behind");
			w.run(1.8, 10);
			for (double t = 0; t < 10 && w.s.put_running; t += w.dt) // now and then she still has a step to go
				w.run(1.8, w.dt);
			CHECK(!w.s.put_running, "20 s of a walk: she never caught him up");
			const int puts = w.s.teleports;
			w.run(6.7, dash);
			w.run(0, 8);
			CHECK(w.s.teleports == puts, "a walk, a dash of %.0f s, a stop: put %d times", dash, w.s.teleports - puts);
		}
	// he runs up a hill and leaves her behind: put beside him once, though the game's word on her ground comes late
	{
		World w(w3, 60, 7919);
		const double kSlope = 0.2;
		double late[4] = {}, last_out = -9, t = 0;
		int out = 0, twice = 0;
		for (int i = 0; i < 60 * 60; ++i, t += w.dt)
		{
			w.p.x += 7.5 * w.dt, w.p.z = w.p.x * kSlope;
			step(w.s, w.p, w.m, w.dt, late[i % 8 / 2] );
			late[i % 8 / 2] = w.s.x * kSlope;
			if (w.s.puffs_out != out)
				out = w.s.puffs_out, twice += t - last_out < 1, last_out = t;
		}
		CHECK(out > 1, "the hill never left her behind");
		CHECK(!twice, "put twice within a second, %d times", twice);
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
	// he climbs over a parked car, or walks round it, and stands on its other side: she comes round it on her own feet
	// (in the yard of 2026-12-24 she was put beside him in a puff each time)
	int runs = 0, puffs = 0, most = 0;
	for (double hz : { 30.0, 60.0, 144.0 })
		for (uint32_t seed = 1; seed <= 40; ++seed)
			for (bool over : { true, false })
				for (bool along : { true, false })
				{
					Player p = cp;
					p.x = 0, p.y = 0;
					Her s;
					s.rng = seed * 7919;
					Motion m;
					Yard yard;
					yard.cx = 0, yard.cy = 60;
					const double dt = 1 / hz;
					if (along)
						std::swap(yard.hx, yard.hy);
					for (double t = 0; t < 6; t += dt)
						yard.walk(s, p, m, dt);
					yard.cx = p.x, yard.cy = p.y + yard.hy + 1.2; // ...parked right before him
					if (yard.car(s.x, s.y, 0.5))
						continue; // on her: another test's business
					const double beyond = yard.cy + yard.hy + 2.5, aside = yard.hx + 1.0;
					const double route[][2] = { { over ? 0 : aside, yard.cy - yard.hy - 1.0 }, { over ? 0 : aside, beyond }, { 0, beyond } };
					const int put = s.teleports;
					size_t leg = 0;
					double inside = 0;
					for (double t = 0; t < 30; t += dt)
					{
						if (leg < 3)
						{
							const double dx = route[leg][0] - p.x, dy = route[leg][1] - p.y, d = std::hypot(dx, dy), go = kJog * dt;
							if (d <= go)
								p.x = route[leg][0], p.y = route[leg][1], ++leg;
							else
								p.x += dx / d * go, p.y += dy / d * go;
						}
						p.z = yard.car(p.x, p.y, 0) ? 1.5 : 0;
						yard.walk(s, p, m, dt);
						inside += yard.car(s.x, s.y, -0.15) ? dt : 0;
					}
					++runs, puffs += s.teleports - put, most = std::max(most, yard.most);
					// a corner of it taken too close may brush her as she passes, never more
					CHECK(inside < 1.0, "over %d along %d: she was in the car for %.2f s", over, along, inside);
					CHECK(std::hypot(p.x - s.x, p.y - s.y) < 6.5, "over %d along %d: %.1f m off", over, along, std::hypot(p.x - s.x, p.y - s.y));
				}
	std::printf("a car between them: %d runs, put beside him %d times; a frame took %d lines at most\n", runs, puffs, most);
	CHECK(puffs == 0, "a car between them: put beside him %d times in %d runs", puffs, runs);
	// his trail: a jump on open ground leaves it whole, a car he went over or a roof he stays on starts it over
	for (double pace : { 1.5, 3.5 })
		for (int what = 0; what < 3; ++what) // a jump, over a car, onto a roof
		{
			Trail trail;
			const double dt = 1 / 60.0;
			double x = 0;
			for (double t = 0; t < 6; t += dt)
			{
				const double in = t - 4;
				x += pace * dt;
				double z = 0;
				if (what == 2 && in > 0)
					z = std::min(1.5, in * 6);
				else if (what < 2 && in > 0 && in < 0.8)
					z = 1.2 * std::sin(PI * in / 0.8);
				trail.add(x, 0, z, dt, [&](double, double, double, double, double, double) { return what == 0; });
			}
			double fx, fy, fz;
			trail.at(trail.n - 1, fx, fy, fz);
			CHECK((fx < 1) == (what == 0), "pace %.1f, case %d: the trail begins at %.1f of %.1f m", pace, what, fx, x);
		}
	gathers();
	floors();
	gates(false);
	gates(true);
	given_back(cp);
	sizes(cp, w3);
	rests(cp, w3);
	from_the_game();
	put_where_asked();
	past_a_wall_end();
	put_past_a_wall();
	numbers_as_she_goes();
	odd_frames();
	rests_from_the_game();
	std::printf(g_fail ? "follow tests: %d bad\n" : "follow tests: ok, %d bad\n", g_fail);
	return g_fail ? 1 : 0;
}
