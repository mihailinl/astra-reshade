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

/// A parked car between them, asked about as core.cpp asks the game: spots four times a second, her way five times.
struct Yard
{
	double cx = 0, cy = 0, hx = 1.0, hy = 2.35; // the car: its middle, its half sizes
	Trail trail;
	double spots_in = 0, way_in = 0, stuck = 0, wx = 0, wy = 0, inside = 0, touching = 0;
	int lines = 0, most = 0; // line tests in one search
	Way way = Way::Straight;

	bool car(double x, double y, double round) const { return std::fabs(x - cx) < hx + round && std::fabs(y - cy) < hy + round; }
	/// The straight line at the height of her knees and chest: the car is 1.5 m high.
	bool clear(double x0, double y0, double z0, double x1, double y1, double z1) const
	{
		for (int i = 0; i <= 400; ++i)
		{
			const double k = i / 400.0;
			if (car(x0 + (x1 - x0) * k, y0 + (y1 - y0) * k, 0) && z0 + (z1 - z0) * k + 0.5 < 1.5)
				return false;
		}
		return true;
	}
	void ask(Her &s, Player &p, double dt)
	{
		auto line = [&](double x0, double y0, double z0, double x1, double y1, double z1) { return ++lines, clear(x0, y0, z0, x1, y1, z1); };
		trail.add(p.x, p.y, p.z, dt, line);
		spots_in -= dt, way_in -= dt;
		if (spots_in <= 0)
		{
			spots_in = 0.25;
			double nx, ny;
			nominal_spot(s, p, nx, ny);
			auto is_free = [&](double x, double y) { return !car(x, y, 0.3) && clear(p.x, p.y, p.z, x, y, p.z); };
			p.has_free_spot = !is_free(nx, ny) && free_spot_around(s, p, is_free, p.free_x, p.free_y);
			p.her_blocked = car(s.x, s.y, s.speed > 0.2 ? 0.1 : 0.3);
			p.has_out = p.her_blocked && way_out(s, [&](double x, double y) { return !car(x, y, 0.3); },
				[&](double x0, double y0, double x1, double y1) { return clear(x0, y0, s.z, x1, y1, s.z); }, p.out_x, p.out_y);
		}
		p.way_stuck = p.her_blocked && !p.has_out &&
			!clear(s.x, s.y, s.z, p.has_free_spot ? p.free_x : p.x, p.has_free_spot ? p.free_y : p.y, p.z);
		p.has_way = false;
		if (p.her_blocked)
			return;
		const bool on_way = std::hypot(s.goal_x - s.x, s.goal_y - s.y) > 0.3;
		if (!on_way)
			way = Way::Straight, stuck = 0;
		else if (way_in <= 0)
		{
			way_in = 0.2;
			lines = 0;
			way = find_way(s.x, s.y, s.z, s.goal_x, s.goal_y, p.z, trail, line, way == Way::Around, wx, wy, p.z, wx, wy);
			most = std::max(most, lines);
		}
		stuck = on_way && way == Way::None ? stuck + dt : 0;
		if (on_way && way != Way::Straight)
			p.has_way = true, p.way_x = way == Way::Around ? wx : s.x, p.way_y = way == Way::Around ? wy : s.y;
		if (stuck > STUCK_TIME)
			p.way_stuck = true, stuck = 0, way = Way::Straight;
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
						yard.ask(s, p, dt), step(s, p, m, dt, 0);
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
						yard.ask(s, p, dt), step(s, p, m, dt, 0);
						inside += yard.car(s.x, s.y, -0.15) ? dt : 0;
					}
					++runs, puffs += s.teleports - put, most = std::max(most, yard.most);
					// a corner of it taken too close may brush her as she passes, never more
					CHECK(inside < 1.0, "over %d along %d: she was in the car for %.2f s", over, along, inside);
					CHECK(std::hypot(p.x - s.x, p.y - s.y) < 6.5, "over %d along %d: %.1f m off", over, along, std::hypot(p.x - s.x, p.y - s.y));
				}
	std::printf("a car between them: %d runs, put beside him %d times; a search took %d lines at most\n", runs, puffs, most);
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
	std::printf(g_fail ? "follow tests: %d bad\n" : "follow tests: ok, %d bad\n", g_fail);
	return g_fail ? 1 : 0;
}
