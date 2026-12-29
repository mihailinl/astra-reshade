// tests/walk_routes.cpp - walks the REDengine games' follow brain (runners/redengine/common/follow.hpp) along the routes
// tests/walk_routes.py --plain wrote, with no game, and says where she was twenty times a second: "route seed t player-x
// player-y her-x her-y puts". tests/walk_routes.py judges it. The walls are asked about as the games ask theirs.
//   walk_routes <cyberpunk|witcher3> <routes.txt> <trace.txt> [seeds]
#include "../runners/redengine/common/follow.hpp"
#include "../runners/redengine/common/rest_places.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace astra::follow;

struct Wall
{
	double x0, y0, x1, y1;
};
struct Route
{
	std::vector<std::vector<double>> go;
	std::vector<Wall> walls;
};

/// What the game answers about the walls: free spots four times a second, her way five times (core.cpp's pace).
struct Walls
{
	const std::vector<Wall> &all;
	Trail trail;
	double spots_in = 0, way_in = 0, stuck = 0, wx = 0, wy = 0;
	Way way = Way::Straight;

	bool in(double x, double y, double round) const
	{
		for (const Wall &w : all)
			if (x > w.x0 - round && x < w.x1 + round && y > w.y0 - round && y < w.y1 + round)
				return true;
		return false;
	}
	bool clear(double x0, double y0, double x1, double y1) const
	{
		for (const Wall &w : all)
		{
			double t0 = 0, t1 = 1;
			const double sides[2][4] = { { x0, x1 - x0, w.x0, w.x1 }, { y0, y1 - y0, w.y0, w.y1 } };
			for (const auto &[from, d, lo, hi] : sides)
			{
				if (d == 0)
				{
					if (from <= lo || from >= hi)
						t1 = -1;
					continue;
				}
				const double a = (lo - from) / d, b = (hi - from) / d;
				t0 = std::max(t0, std::min(a, b)), t1 = std::min(t1, std::max(a, b));
			}
			if (t0 <= t1)
				return false;
		}
		return true;
	}
	void ask(Her &s, Player &p, double dt)
	{
		auto line = [&](double x0, double y0, double, double x1, double y1, double) { return clear(x0, y0, x1, y1); };
		trail.add(p.x, p.y, p.z, dt, line);
		spots_in -= dt, way_in -= dt;
		if (spots_in <= 0)
		{
			spots_in = 0.25;
			double nx, ny;
			nominal_spot(s, p, nx, ny);
			auto is_free = [&](double x, double y) { return !in(x, y, 0.3) && clear(p.x, p.y, x, y); };
			p.has_free_spot = !is_free(nx, ny) && free_spot_around(s, p, is_free, p.free_x, p.free_y);
			p.her_blocked = in(s.x, s.y, s.speed > 0.2 ? 0.1 : 0.3);
			p.has_out = p.her_blocked && way_out(s, [&](double x, double y) { return !in(x, y, 0.3); },
				[&](double x0, double y0, double x1, double y1) { return clear(x0, y0, x1, y1); }, p.out_x, p.out_y);
		}
		p.way_stuck = p.her_blocked && !p.has_out && !clear(s.x, s.y, p.has_free_spot ? p.free_x : p.x, p.has_free_spot ? p.free_y : p.y);
		p.has_way = false;
		if (p.her_blocked)
			return;
		const bool on_way = std::hypot(s.goal_x - s.x, s.goal_y - s.y) > 0.3;
		if (!on_way)
			way = Way::Straight, stuck = 0;
		else if (way_in <= 0)
		{
			way_in = 0.2;
			way = find_way(s.x, s.y, s.z, s.goal_x, s.goal_y, p.z, trail, line, way == Way::Around, wx, wy, p.z, wx, wy);
		}
		stuck = on_way && way == Way::None ? stuck + dt : 0;
		if (on_way && way != Way::Straight)
			p.has_way = true, p.way_x = way == Way::Around ? wx : s.x, p.way_y = way == Way::Around ? wy : s.y;
		if (stuck > STUCK_TIME)
			p.way_stuck = true, stuck = 0, way = Way::Straight;
	}
};

int main(int argc, char **argv)
{
	if (argc < 4)
		return 2;
	const bool witcher = !std::strcmp(argv[1], "witcher3");
	const int seeds = argc > 4 ? std::atoi(argv[4]) : 10;
	std::vector<Route> routes;
	std::ifstream in(argv[2]);
	for (std::string text; std::getline(in, text);)
	{
		std::istringstream words(text);
		std::string what;
		words >> what;
		std::vector<double> n;
		for (double v; words >> v;)
			n.push_back(v);
		if (what == "route")
			routes.emplace_back();
		else if (what == "go")
			routes.back().go.push_back(n);
		else if (what == "wall")
			routes.back().walls.push_back({ n[0], n[1], n[2], n[3] });
	}
	FILE *out = std::fopen(argv[3], "wb");
	if (!out || routes.empty())
		return 2;
	const double dt = 1 / 60.0;
	for (size_t r = 0; r < routes.size(); ++r)
		for (int seed = 1; seed <= seeds; ++seed)
		{
			Her s;
			s.rng = static_cast<uint32_t>(seed) * 2654435761u;
			Player p; // what the two games set (their ini's own numbers)
			p.max_speed = 5.2, p.over = 1, p.run_off = 4.5, p.calm = 1.6, p.jog = 4.0;
			p.roam_radius = witcher ? 5 : 4;
			p.has_lens = witcher;
			Motion m;
			Walls walls{ routes[r].walls, {} };
			double t = -1; // a second to appear in, before the route
			auto walk = [&](double vx, double vy)
			{
				p.x += vx * dt, p.y += vy * dt, t += dt;
				if (vx != 0 || vy != 0)
					p.yaw = std::atan2(vy, vx) * 180 / PI;
				if (witcher) // his camera, behind him
					p.lens_x = p.x - 2.8 * std::cos(p.yaw * PI / 180), p.lens_y = p.y - 2.8 * std::sin(p.yaw * PI / 180);
				if (!routes[r].walls.empty())
					walls.ask(s, p, dt);
				step(s, p, m, dt, 0);
			};
			while (t < 0)
				walk(0, 0);
			const int before = s.puffs_in;
			int frame = 0;
			for (const auto &go : routes[r].go)
				for (int i = 0, n = static_cast<int>(std::lround(go[0] / dt)); i < n; ++i)
				{
					walk(go[1], go[2]);
					if (frame++ % 3 == 0)
						std::fprintf(out, "%zu %d %.3f %.3f %.3f %.3f %.3f %d\n", r, seed, t, p.x, p.y, s.x, s.y, s.puffs_in - before);
				}
		}
	std::fclose(out);
	return 0;
}
