// replay.hpp - a search that asks the game one thing after another (asks.hpp), for a game that cannot be called back:
// the search is run from its beginning with the answers there are; what it lacks it writes down and goes on with a guess.
// Nothing lacking, its result stands. So the same search serves a game that answers at once and one that answers some
// frames later.
#pragma once

#include "../runners/redengine/common/asks.hpp"

#include <cstring>
#include <vector>

namespace astra::behaviour
{
struct Question
{
	int what = 0, by_map = 0, walks = 0;
	double at[6] = {};

	bool operator==(const Question &o) const
	{
		return what == o.what && by_map == o.by_map && walks == o.walks && !std::memcmp(at, o.at, sizeof at);
	}
};

struct Replay
{
	struct Known
	{
		Question q;
		int says;
	};
	std::vector<Known> known;
	mutable std::vector<Question> lacks; // of this run
	size_t most = 1;                     // how many a run may write down

	void begin(size_t at_most) { lacks.clear(), most = std::max<size_t>(at_most, 1); }
	void forget() { known.clear(), lacks.clear(); }

	bool knows(double x, double y, double z) const { return says({ 1, 0, 0, { x, y, z } }, 0) != 0; }
	bool free(double x, double y, double z, bool by_map) const { return says({ 2, by_map, 0, { x, y, z } }, 0) != 0; }
	follow::In in(double x, double y, double z, bool walks, bool by_map) const
	{
		return static_cast<follow::In>(says({ 3, by_map, walks, { x, y, z } }, 0));
	}
	bool clear(double x0, double y0, double z0, double x1, double y1, double z1) const
	{
		return says({ 4, 0, 0, { x0, y0, z0, x1, y1, z1 } }, 0) != 0;
	}

private:
	int says(const Question &q, int guess) const
	{
		for (const Known &k : known)
			if (k.q == q)
				return k.says;
		if (lacks.size() < most)
		{
			for (const Question &l : lacks)
				if (l == q)
					return guess;
			lacks.push_back(q);
		}
		return guess;
	}
};
} // namespace astra::behaviour
