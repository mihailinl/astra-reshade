// astra_behaviour.cpp - the C face (astra_behaviour.h) of the shared walk (runners/redengine/common/follow.hpp, asks.hpp).
#include "astra_behaviour.h"
#include "../runners/redengine/common/late.hpp"

using namespace astra::follow;

struct astra_behaviour
{
	Player usual;
	Her s;
	Sized size;
	Late looks;
	Want want;
	// this frame
	bool begun = false, given = false;
	astra_behaviour_stride here = {};
	double dt = 0, ground = NAN;
	bool by = false; // round what the game sees: by (now.hold_x, now.hold_y)
	bool on = false; // her own way bends, by (on_x, on_y) next, whatever she goes round on it
	double on_x = 0, on_y = 0;
	Player now; // with the answers in it
};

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
	set(p.run_off, g->run_off), set(p.calm, g->calm), set(p.jog, g->jog), set(p.over, g->over), set(p.teleport, g->teleport);
	set(p.back, g->behind), set(p.side, g->aside);
	if (g->spot_every_ms)
		b->looks.asks.spot_every = g->spot_every_ms;
	if (g->way_every_ms)
		b->looks.asks.way_every = g->way_every_ms;
	if (g->chance)
		b->s.rng = g->chance;
	p.never_in_a_wall = b->s.arrives = g->waits != 0;
	return b;
}

void astra_behaviour_free(astra_behaviour *b) { delete b; }

void astra_behaviour_here(astra_behaviour *b, const astra_behaviour_stride *s) { b->here = *s, b->given = true, b->begun = false; }

void astra_behaviour_gone(astra_behaviour *b) { arrive_anew(b->s), b->given = b->begun = false; }

int32_t astra_behaviour_ask(astra_behaviour *b, const astra_behaviour_facts *f, astra_behaviour_question *q, int32_t most)
{
	if (!b->begun)
	{
		b->begun = true;
		b->dt = f->dt, b->ground = f->ground;
		b->now = b->usual;
		b->now.x = f->x, b->now.y = f->y, b->now.z = f->z, b->now.yaw = f->yaw, b->now.off_ground = f->off_ground != 0;
		b->now.has_map = f->has_map != 0, b->now.no_floor = f->floorless != 0;
		b->now.held = f->held == 1, b->by = f->held == 2, b->now.hold_x = f->hold_x, b->now.hold_y = f->hold_y, b->now.barred = f->barred != 0;
		if (f->carried && b->s.placed && !b->given)
		{
			const Carry by(b->s.x, b->s.y, f->floor_x, f->floor_y, f->floor_z, f->floor_yaw);
			carry(b->s, by, f->carried == 2);
			b->looks.carry(by, f->carried == 2, f->dt);
			b->now.carried = true;
		}
		if (b->given)
			take_over(b->s, b->now, b->here.x, b->here.y, b->here.z, b->here.yaw, b->here.vx, b->here.vy), b->given = false;
		b->size.fit(b->now, b->s, f->own_size, f->size, f->seen != 0, f->dt);
		b->looks.begin(b->s, b->now, f->dt, f->clock);
	}
	Question some[32];
	const int n = b->looks.ask(b->s, b->now, some, std::min(most, 32));
	for (int i = 0; i < n; ++i)
	{
		const Question &o = some[i];
		q[i] = { o.number, o.what, o.by_map, o.walks, o.at[0], o.at[1], o.at[2], o.at[3], o.at[4], o.at[5] };
	}
	return n;
}

void astra_behaviour_answer(astra_behaviour *b, const astra_behaviour_answer_t *a, int32_t n)
{
	for (int32_t i = 0; i < n; ++i)
		b->looks.answer(a[i].number, a[i].says, a[i].x, a[i].y, a[i].left);
}

void astra_behaviour_think(astra_behaviour *b, astra_behaviour_want *w)
{
	b->on = b->now.has_way && !b->now.way_back && std::hypot(b->now.way_x - b->s.x, b->now.way_y - b->s.y) > 1e-3;
	b->on_x = b->now.way_x, b->on_y = b->now.way_y;
	if (b->by && !b->now.her_blocked)
		b->now.has_way = true, b->now.way_back = false, b->now.way_x = b->now.hold_x, b->now.way_y = b->now.hold_y;
	const int puts = b->s.puffs_in;
	const bool placed = b->s.placed;
	b->want = think(b->s, b->now, b->dt, b->ground);
	*w = { b->want.moves, b->s.puffs_in != puts || b->s.placed != placed, b->s.x, b->s.y, b->s.z, b->want.x, b->want.y };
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
	// (none found: to her goal, the game may open what is between)
	*h = { s.x, s.y, s.z, s.yaw, s.vx, s.vy, s.speed, s.placed, static_cast<int32_t>(s.mode), s.puffs_out, s.puffs_in, s.puffs_done, 0,
		b->on ? b->on_x : s.goal_x, b->on ? b->on_y : s.goal_y };
}
