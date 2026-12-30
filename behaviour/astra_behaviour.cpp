// astra_behaviour.cpp - the C face (astra_behaviour.h) of the shared walk (runners/redengine/common/follow.hpp, asks.hpp).
#include "astra_behaviour.h"
#include "replay.hpp"

using namespace astra::follow;
using astra::behaviour::Question;
using astra::behaviour::Replay;

struct Sent
{
	int number;
	Question q;
};

struct astra_behaviour
{
	Player usual;
	Her s;
	Sized size;
	Asks asks;
	Want want;
	// this frame
	bool begun = false;
	double dt = 0, ground = NAN;
	Player now; // with the answers in it
	// the search under way, from the frame it began in, whatever has gone on since
	bool open = false, answered = false, today = false; // today: begun this frame
	Replay replay;
	Asks was;
	Her her_then;
	Player him_then;
	double then = 0, dt_then = 0, since = 0;
	int number = 0;
	std::vector<Sent> out; // not answered yet
};

constexpr double LATE = 1; // s: an answer this late does not come any more

int32_t astra_behaviour_version(void) { return ASTRA_BEHAVIOUR_VERSION; }

astra_behaviour *astra_behaviour_new(const astra_behaviour_game *g)
{
	auto *b = new astra_behaviour;
	Player &p = b->usual;
	auto set = [](double &to, double v) {
		if (v != 0)
			to = v;
	};
	set(p.keep, g->keep), set(p.follow_start, g->follow_start), set(p.roam_radius, g->roam_radius), set(p.max_speed, g->top_speed);
	set(p.run_off, g->run_off), set(p.calm, g->calm), set(p.jog, g->jog), set(p.over, g->over);
	set(p.back, g->behind), set(p.side, g->aside);
	if (g->spot_every_ms)
		b->asks.spot_every = g->spot_every_ms;
	if (g->way_every_ms)
		b->asks.way_every = g->way_every_ms;
	if (g->chance)
		b->s.rng = g->chance;
	return b;
}

void astra_behaviour_free(astra_behaviour *b) { delete b; }

int32_t astra_behaviour_ask(astra_behaviour *b, const astra_behaviour_facts *f, astra_behaviour_question *q, int32_t most)
{
	if (!b->begun)
	{
		b->begun = true;
		b->dt = f->dt, b->ground = f->ground, b->since += f->dt;
		b->now = b->usual;
		b->now.x = f->x, b->now.y = f->y, b->now.z = f->z, b->now.yaw = f->yaw;
		b->size.fit(b->now, b->s, f->own_size, f->size, f->seen != 0, f->dt);
		b->today = !b->open || f->clock - b->then > LATE;
		if (b->today)
		{
			b->open = true;
			b->was = b->asks, b->her_then = b->s, b->him_then = b->now;
			b->then = f->clock, b->dt_then = b->since, b->since = 0;
			b->replay.forget(), b->out.clear();
		}
		b->asks.tell(b->s, b->now);
	}
	if (!b->open || !b->out.empty() || most < 1)
		return 0;
	Asks asks = b->was;
	Player p = b->him_then;
	b->replay.begin(static_cast<size_t>(most));
	asks.ask(b->her_then, p, b->dt_then, static_cast<uint64_t>(std::llround(b->then * 1000)), b->replay);
	if (b->replay.lacks.empty())
	{
		b->asks = asks, b->open = false, b->answered = true;
		if (b->today)
			b->now = p;
		else
			b->asks.tell(b->s, b->now), b->now.way_stuck |= p.way_stuck;
		return 0;
	}
	int32_t n = 0;
	for (const Question &o : b->replay.lacks)
	{
		b->out.push_back({ ++b->number, o });
		q[n++] = { b->number, o.what, o.by_map, o.walks, o.at[0], o.at[1], o.at[2], o.at[3], o.at[4], o.at[5] };
	}
	return n;
}

void astra_behaviour_answer(astra_behaviour *b, const astra_behaviour_answer_t *a, int32_t n)
{
	for (int32_t i = 0; i < n; ++i)
		for (size_t k = 0; k < b->out.size(); ++k)
			if (b->out[k].number == a[i].number)
			{
				b->replay.known.push_back({ b->out[k].q, a[i].says });
				b->out.erase(b->out.begin() + static_cast<ptrdiff_t>(k));
				break;
			}
}

void astra_behaviour_think(astra_behaviour *b, astra_behaviour_want *w)
{
	b->want = {};
	const int puts = b->s.puffs_in;
	if (b->answered)
		b->want = think(b->s, b->now, b->dt, b->ground);
	*w = { b->want.moves, b->s.puffs_in != puts, b->s.x, b->s.y, b->s.z, b->want.x, b->want.y };
}

void astra_behaviour_moved(astra_behaviour *b, const astra_behaviour_went *went, astra_behaviour_her *h)
{
	Her &s = b->s;
	// (all the way: the step itself, not what is left of it once taken from where she is)
	auto went_by = [](double from, double step, double to) { return to == from + step ? step : to - from; };
	if (b->want.moves)
		moved(s, b->now, b->want, went_by(s.x, b->want.x, went->x), went_by(s.y, b->want.y, went->y), std::min(b->dt, 0.1));
	if (s.placed)
		s.z = went->z;
	b->begun = false;
	*h = { s.x, s.y, s.z, s.yaw, s.vx, s.vy, s.speed, s.placed, static_cast<int32_t>(s.mode), s.puffs_out, s.puffs_in, s.puffs_done, 0 };
}
