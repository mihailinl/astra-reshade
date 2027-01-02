// tests/walk_routes.cpp - walks the REDengine games' follow brain (runners/redengine/common/follow.hpp) along the routes
// tests/walk_routes.py --plain wrote, with no game, and says where she was twenty times a second: "route seed t player-x
// player-y her-x her-y puts". tests/walk_routes.py judges it. The walls are asked about as the games ask theirs.
//   walk_routes <cyberpunk|witcher3> <routes.txt> <trace.txt> [seeds] [library|game [frames]]
// library: Cyberpunk's walk through the C face (behaviour/astra_behaviour.h). frames: how many its answers come late (The
// Witcher 3's script: 2, a tick to answer and a picture to hear it).
#include "../behaviour/astra_behaviour.cpp"
#include "../runners/redengine/common/asks.hpp"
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
constexpr uint32_t WAY_EVERY_MS = 100; // how often Cyberpunk looks for her way (its core.cpp)

struct Route
{
	std::vector<std::vector<double>> go;
	std::vector<Wall> walls;
};

/// What the game answers about the walls (common/asks.hpp asks): it knows every place, and she fits 0.3 m off a wall.
struct Walls
{
	const std::vector<Wall> &all;
	bool script; // The Witcher 3's: its lines are as wide as she is, and it does not say what she stands in

	bool inside(double x, double y, double round) const
	{
		for (const Wall &w : all)
			if (x > w.x0 - round && x < w.x1 + round && y > w.y0 - round && y < w.y1 + round)
				return true;
		return false;
	}
	bool knows(double, double, double) const { return true; }
	bool free(double x, double y, double, bool) const { return !inside(x, y, 0.3); }
	In in(double x, double y, double, bool walks, bool) const { return !script && inside(x, y, walks ? 0.1 : 0.3) ? In::Wall : In::Nothing; }
	bool clear(double x0, double y0, double, double x1, double y1, double) const
	{
		const double round = script ? 0.3 : 0;
		for (const Wall &w : all)
		{
			double t0 = 0, t1 = 1;
			const double sides[2][4] = { { x0, x1 - x0, w.x0 - round, w.x1 + round }, { y0, y1 - y0, w.y0 - round, w.y1 + round } };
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
};

/// The same walk through the library: asked, answered (`late` frames later), moved.
struct Library
{
	astra_behaviour *b = nullptr;
	int late = 0, wait = 0;
	std::vector<astra_behaviour_question> out;

	void walk(const Player &p, uint32_t chance, double dt, double clock, const Walls &walls, Her &s)
	{
		if (!b)
		{
			astra_behaviour_game g{};
			g.top_speed = p.max_speed, g.over = p.over, g.run_off = p.run_off, g.calm = p.calm, g.jog = p.jog, g.roam_radius = p.roam_radius;
			g.way_every_ms = WAY_EVERY_MS;
			g.chance = chance;
			b = astra_behaviour_new(&g);
		}
		astra_behaviour_facts f{};
		f.dt = dt, f.clock = clock, f.x = p.x, f.y = p.y, f.z = p.z, f.yaw = p.yaw;
		f.size = f.own_size = 1, f.seen = 1;
		while (true)
		{
			if (!out.empty() && wait-- > 0)
				break;
			for (const astra_behaviour_question &q : out)
			{
				const astra_behaviour_answer_t a{ q.number, q.what == ASTRA_ASK_KNOWN ? walls.knows(q.x, q.y, q.z)
					: q.what == ASTRA_ASK_FREE ? walls.free(q.x, q.y, q.z, q.by_map)
					: q.what == ASTRA_ASK_IN ? static_cast<int>(walls.in(q.x, q.y, q.z, q.walks, q.by_map))
					: walls.clear(q.x, q.y, q.z, q.to_x, q.to_y, q.to_z), 0, 0, 0, 0 };
				astra_behaviour_answer(b, &a, 1);
			}
			out.resize(16);
			out.resize(static_cast<size_t>(astra_behaviour_ask(b, &f, out.data(), 16)));
			wait = late;
			if (out.empty())
				break;
		}
		astra_behaviour_question none;
		astra_behaviour_ask(b, &f, &none, 0); // (a frame spent waiting has its facts too)
		astra_behaviour_want w;
		astra_behaviour_think(b, &w);
		const astra_behaviour_went went{ w.x + w.step_x, w.y + w.step_y, 0 };
		astra_behaviour_her h;
		astra_behaviour_moved(b, &went, &h);
		s.x = h.x, s.y = h.y, s.puffs_in = h.appeared;
	}
	~Library() { astra_behaviour_free(b); }
};

/// The Witcher 3's: the plugin writes down up to MOST questions, the script answers them on a tick of its own.
struct Script
{
	static inline int MOST = 24;
	Late looks;
	int wait = 0;
	std::vector<Question> out;

	Script()
	{
		looks.maps = looks.stands_in = false;
		looks.asks.spot_every = looks.asks.way_every = 45;
	}
	void ask(const Her &s, Player &p, double dt, double clock, int late, const Walls &walls)
	{
		looks.begin(s, p, dt, clock);
		if (!out.empty() && wait-- > 0)
			return;
		for (const Question &q : out)
			looks.answer(q.number, q.what == Question::Free ? walls.free(q.at[0], q.at[1], q.at[2], true)
				: walls.clear(q.at[0], q.at[1], q.at[2], q.at[3], q.at[4], q.at[5]));
		out.resize(static_cast<size_t>(MOST));
		out.resize(static_cast<size_t>(looks.ask(s, p, out.data(), MOST)));
		wait = late - 1;
	}
};

int main(int argc, char **argv)
{
	if (argc < 4)
		return 2;
	const bool witcher = !std::strcmp(argv[1], "witcher3");
	const int seeds = argc > 4 ? std::atoi(argv[4]) : 10;
	const bool library = argc > 5 && !std::strcmp(argv[5], "library");
	const int late = argc > 6 ? std::atoi(argv[6]) : witcher ? 2 : 0;
	if (argc > 7)
		Script::MOST = std::atoi(argv[7]);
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
			const Walls walls{ routes[r].walls, witcher };
			Asks asks;
			asks.way_every = WAY_EVERY_MS;
			Library lib;
			lib.late = late;
			Script script;
			double t = -1; // a second to appear in, before the route
			auto walk = [&](double vx, double vy)
			{
				p.x += vx * dt, p.y += vy * dt, t += dt;
				if (vx != 0 || vy != 0)
					p.yaw = std::atan2(vy, vx) * 180 / PI;
				if (witcher) // his camera, behind him
					p.lens_x = p.x - 2.8 * std::cos(p.yaw * PI / 180), p.lens_y = p.y - 2.8 * std::sin(p.yaw * PI / 180);
				if (library)
					return lib.walk(p, static_cast<uint32_t>(seed) * 2654435761u, dt, t + 2, walls, s);
				Player now = p; // the game's answers are this frame's
				if (witcher)
					script.ask(s, now, dt, t + 2, late, walls);
				else
					asks.ask(s, now, dt, static_cast<uint64_t>(std::llround((t + 2) * 1000)), walls);
				step(s, now, m, dt, 0);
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
