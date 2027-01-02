// late.hpp - asks.hpp for a game that cannot be called back, or that answers some frames later (The Witcher 3's script,
// the C library of behaviour/): what a search lacks goes out as numbered questions, and it is run again from its beginning
// with the answers there are. Nothing lacking, its result stands. Meanwhile she lives by the last one.
//
// One frame:   begin(s, p, dt, clock)   the last answers into `p`
//              ask(s, p, out, most)     what has to be known, 0: nothing (more); `answer` them, then again
#pragma once

#include "asks.hpp"

#include <cstring>
#include <vector>

namespace astra::follow
{
struct Question
{
	enum What
	{
		Known = 1, // the map of ways knows this place
		Free,      // she could stand there
		In,        // what she stands in (the enum In)
		Clear,     // she could walk straight from `at` to `at` + 3
		Path,      // the way from `at` to `at` + 3 by the game's map (the enum Way)
	};
	int what = 0, by_map = 0, walks = 0;
	double at[6] = {};
	int number = 0;

	bool same(const Question &o) const
	{
		return what == o.what && by_map == o.by_map && walks == o.walks && !std::memcmp(at, o.at, sizeof at);
	}
};

struct Late
{
	static constexpr double FORGOTTEN = 1; // s: an answer this late does not come any more
	static constexpr int NOT_YET = -1;     // says so itself: ask me again

	Asks asks;
	bool maps = true, stands_in = true; // false: the game has no word on it (it knows every place, she stands in nothing)

	/// How often her spot and her way are looked at, ms; 0: as usual.
	void every(uint64_t spot, uint64_t way)
	{
		for (Asks *a : { &asks, &was })
			a->spot_every = spot ? spot : Asks{}.spot_every, a->way_every = way ? way : Asks{}.way_every;
	}

	void begin(const Her &s, Player &p, double dt, double clock)
	{
		since += dt;
		// (put elsewhere, or a late game: what is still looked at is of the place she left)
		today = !open || clock - then > FORGOTTEN || Asks::placings(s) != Asks::placings(her_then);
		if (today)
		{
			open = true, first = true;
			was = asks, her_then = s, him_then = p;
			then = clock, dt_then = since, since = 0;
			known.clear(), out.clear();
			moved = Carry{}, moved_ms = 0;
		}
		tell(s, p);
	}

	/// The floor she stands on moved (Asks::carry), before begin().
	void carry(const Carry &by, bool with_him, double dt)
	{
		const auto ms = static_cast<uint64_t>(std::max(0.0, dt) * 1000);
		asks.carry(by, with_him, ms);
		if (with_him)
			moved = moved.then(by), moved_ms += ms; // what is still looked at is looked at where things stood then
		else
			open = false;
	}

	/// New questions into q (`most` at most); 0: her spot and her way are known, or answers are still to come.
	int ask(const Her &s, Player &p, Question *q, int most)
	{
		if (!open || !out.empty() || most < 1)
			return 0;
		Asks search = was;
		Player him = him_then;
		const Game game{ *this, static_cast<size_t>(most) };
		lacks.clear();
		search.ask(her_then, him, dt_then, static_cast<uint64_t>(std::llround(then * 1000)), game);
		first = false;
		if (lacks.empty())
		{
			asks = search, open = false;
			if (moved_ms)
				asks.carry(moved, true, moved_ms);
			if (today)
				p = him;
			else
				tell(s, p), p.way_stuck |= him.way_stuck;
			return 0;
		}
		tell(s, p);
		for (Question &l : lacks)
		{
			l.number = ++number, out.push_back(l);
			*q = l;
			if (moved_ms)
				moved.point(q->at[0], q->at[1]), moved.point(q->at[3], q->at[4]), q->at[2] += moved.dz, q->at[5] += moved.dz;
			++q;
		}
		return static_cast<int>(lacks.size());
	}

	/// `x`, `y`, `left`: of a Path that bends.
	void answer(int to, int says, double x = 0, double y = 0, double left = 0)
	{
		for (size_t i = 0; i < out.size(); ++i)
			if (out[i].number == to)
			{
				if (says != NOT_YET)
				{
					if (moved_ms)
						moved.back(x, y);
					known.push_back({ out[i], says, x, y, left });
				}
				out.erase(out.begin() + static_cast<ptrdiff_t>(i));
				return;
			}
	}

private:
	struct Known
	{
		Question q;
		int says;
		double x, y, left;
	};
	Carry moved; // where the floor has gone since the search began
	uint64_t moved_ms = 0;

	bool open = false, today = false, first = false; // today: the search began this frame
	Asks was;
	Her her_then;
	Player him_then;
	double then = 0, dt_then = 0, since = 0;
	int number = 0;
	std::vector<Question> lacks, out;
	std::vector<Known> known;

	/// The last answers, and what this search has heard already: the straight way is closed. How she gets round takes some
	/// questions more, and by the last answer she would walk on into it: she waits.
	void tell(const Her &s, Player &p) const
	{
		p.has_way = false;
		p.looking = !asks.tell(s, p);
		if (p.has_way || !asks.ways || p.her_blocked || !s.placed || std::hypot(s.goal_x - s.x, s.goal_y - s.y) <= 0.3)
			return;
		for (const Known &k : known)
			if (k.q.what == Question::Clear && !k.says && k.q.at[0] == her_then.x && k.q.at[1] == her_then.y &&
				k.q.at[3] == her_then.goal_x && k.q.at[4] == her_then.goal_y)
				p.has_way = true, p.way_x = s.x, p.way_y = s.y;
	}

	/// The game as the search sees it: what is not known is written down and guessed, all well the first time (nothing in
	/// her way is the usual case, and that is all it takes then), after that not (so the places to try go out together).
	struct Game
	{
		Late &l;
		size_t most;

		bool knows(double x, double y, double z) const { return !l.maps || says({ Question::Known, 0, 0, { x, y, z } }, l.first) != 0; }
		bool free(double x, double y, double z, bool by_map) const { return says({ Question::Free, by_map, 0, { x, y, z } }, l.first) != 0; }
		follow::In in(double x, double y, double z, bool walks, bool by_map) const
		{
			return l.stands_in ? static_cast<follow::In>(says({ Question::In, by_map, walks, { x, y, z } }, 0)) : follow::In::Nothing;
		}
		bool clear(double x0, double y0, double z0, double x1, double y1, double z1) const
		{
			return says({ Question::Clear, 0, 0, { x0, y0, z0, x1, y1, z1 } }, l.first) != 0;
		}
		follow::Path path(double x0, double y0, double z0, double x1, double y1, double z1) const
		{
			const Question q{ Question::Path, 0, 0, { x0, y0, z0, x1, y1, z1 } };
			for (const Known &k : l.known)
				if (k.q.same(q))
					return { k.says == 1 ? Way::Straight : k.says == 2 ? Way::Around : Way::None, k.x, k.y, k.left };
			says(q, 1);
			return {};
		}
		int says(const Question &q, int guess) const
		{
			for (const Known &k : l.known)
				if (k.q.same(q))
					return k.says;
			for (const Question &w : l.lacks)
				if (w.same(q))
					return guess;
			if (l.lacks.size() < most)
				l.lacks.push_back(q);
			return guess;
		}
	};
};
} // namespace astra::follow
