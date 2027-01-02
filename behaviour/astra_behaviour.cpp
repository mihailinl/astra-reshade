// astra_behaviour.cpp - the C face (astra_behaviour.h) of the shared walk (runners/redengine/common/follow.hpp, asks.hpp).
#include "astra_behaviour.h"
#include "../runners/redengine/common/late.hpp"
#include "../runners/redengine/common/rest_places.hpp"

#include <cstring>

using namespace astra::follow;
namespace rest = astra::rest;

namespace
{
/// The lines her search for a place to rest asks about (rest_places.hpp), some a frame, answered when the game comes to it.
struct Lines
{
	rest::Finder finder;

	void begin() { left = ASTRA_LINES_MOST; }
	int ask(Her &s, const Player &p, astra_behaviour_question *q, int most)
	{
		if (!finder.wants(s, p) || of != finder.number())
			asked.clear(), of = finder.number();
		while (asked.empty())
		{
			if (!finder.wants(s, p))
				return 0;
			for (const rest::Ray &r : finder.search().asked())
				asked.push_back({ r, 0, false, {}, {} });
		}
		int n = 0;
		for (Line &l : asked)
		{
			if (l.number || l.known)
				continue;
			if (n >= most || left <= 0)
				break;
			--left, l.number = --number, l.gone = finder.gone();
			rest::Ray r = l.ray;
			l.gone.point(r.ax, r.ay), l.gone.point(r.bx, r.by);
			q[n++] = { l.number, ASTRA_ASK_LINE, 0, 0, r.ax, r.ay, r.az + l.gone.dz, r.bx, r.by, r.bz + l.gone.dz, r.what, 0 };
		}
		return n;
	}
	/// Its numbers are below 0, the other questions' above.
	void answer(const astra_behaviour_answer_t &a)
	{
		bool all = !asked.empty();
		for (Line &l : asked)
		{
			if (l.number == a.number)
			{
				l.number = 0, l.known = a.says >= 0;
				l.hit = { a.says > 0, a.x, a.y, a.z - l.gone.dz };
				l.gone.back(l.hit.x, l.hit.y);
			}
			all = all && l.known;
		}
		if (!all)
			return;
		std::vector<rest::Hit> hits;
		for (const Line &l : asked)
			hits.push_back(l.hit);
		asked.clear();
		finder.search().answer(hits.data(), hits.size());
	}

private:
	struct Line
	{
		rest::Ray ray;
		int number; // 0: to be asked
		bool known;
		rest::Hit hit;
		Carry gone; // where the floor had gone when it was asked
	};
	std::vector<Line> asked;
	int of = 0, number = 0, left = 0;
};

/// What has to be a number: it is added up, and one that is none would stay in her for good.
double sane(double v, double or_else = 0) { return std::isfinite(v) ? v : or_else; }

int32_t said(const char *token)
{
	for (int k = ASTRA_REST_FLOOR; k <= ASTRA_REST_PLAY; ++k)
		if (!std::strcmp(token, rest::token(rest::kind_of(k))))
			return k;
	return !std::strcmp(token, "player_back") ? ASTRA_REST_BACK : ASTRA_REST_END;
}
} // namespace

struct astra_behaviour
{
	Player usual;
	Her s;
	Sized size;
	Late looks;
	Lines lines;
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

void astra_behaviour_set(astra_behaviour *b, const astra_behaviour_game *g)
{
	Player p;
	auto set = [](double &to, double v) {
		if (v != 0)
			to = v;
	};
	set(p.keep, g->keep), set(p.follow_start, g->follow_start), set(p.roam_radius, g->roam_radius), set(p.max_speed, g->top_speed);
	set(p.run_off, g->run_off), set(p.calm, g->calm), set(p.jog, g->jog), set(p.over, g->over), set(p.teleport, g->teleport);
	set(p.back, g->behind), set(p.side, g->aside);
	p.never_in_a_wall = g->waits != 0;
	b->usual = p;
	b->looks.every(g->spot_every_ms, g->way_every_ms);
}

astra_behaviour *astra_behaviour_new(const astra_behaviour_game *g)
{
	auto *b = new astra_behaviour;
	astra_behaviour_set(b, g);
	if (g->chance)
		b->s.rng = g->chance;
	b->s.arrives = g->waits != 0;
	return b;
}

void astra_behaviour_free(astra_behaviour *b) { delete b; }

void astra_behaviour_here(astra_behaviour *b, const astra_behaviour_stride *s) { b->here = *s, b->given = true, b->begun = false; }

void astra_behaviour_gone(astra_behaviour *b)
{
	arrive_anew(b->s), b->s.arrives = b->usual.never_in_a_wall; // (as the first time: `waits`)
	b->s.rest.says = 0, b->given = b->begun = false;
}

int32_t astra_behaviour_ask(astra_behaviour *b, const astra_behaviour_facts *f, astra_behaviour_question *q, int32_t most)
{
	if (!b->begun)
	{
		b->begun = true;
		b->dt = sane(f->dt), b->ground = f->ground;
		b->now = b->usual;
		b->now.x = f->x, b->now.y = f->y, b->now.z = f->z, b->now.yaw = f->yaw, b->now.off_ground = f->off_ground != 0;
		b->now.has_map = f->has_map != 0, b->now.no_floor = f->floorless != 0;
		b->now.held = f->held == 1, b->by = f->held == 2, b->now.hold_x = f->hold_x, b->now.hold_y = f->hold_y, b->now.barred = f->barred != 0;
		b->now.rests = f->rests != 0, b->now.waves = f->waves != 0, b->now.rest_now = !f->busy;
		b->now.has_eye = b->now.has_lens = f->has_eye != 0, b->now.sees_past_him = f->has_eye == 2;
		b->now.eye_x = b->now.lens_x = f->eye_x, b->now.eye_y = b->now.lens_y = f->eye_y, b->now.eye_z = f->eye_z;
		b->now.view = f->view, b->now.tilt = f->tilt, b->now.half_tall = f->half_tall, b->now.half_wide = f->half_wide;
		b->s.rest.haste = f->haste > 0 ? f->haste : 1, b->s.rest.only = rest::kind_of(f->only);
		if (f->carried && b->s.placed && !b->given)
		{
			const Carry by(b->s.x, b->s.y, sane(f->floor_x), sane(f->floor_y), sane(f->floor_z), sane(f->floor_yaw));
			carry(b->s, by, f->carried == 2);
			// (in her puff she is to appear beside him, wherever the floor takes her meanwhile: what is looked at stays)
			if (f->carried == 2 || !b->usual.never_in_a_wall || !(b->s.vanish_left > 0))
				b->looks.carry(by, f->carried == 2, b->dt);
			if (f->carried == 2)
				b->lines.finder.carry(by); // (else she has moved from where her search began: it ends)
			b->now.carried = true;
		}
		if (b->given)
			take_over(b->s, b->now, b->here.x, b->here.y, b->here.z, b->here.yaw, b->here.vx, b->here.vy), b->given = false, b->s.rest.says = 0;
		b->size.fit(b->now, b->s, f->own_size, f->size, f->seen != 0, b->dt);
		b->looks.begin(b->s, b->now, b->dt, f->clock);
		b->lines.begin();
	}
	Question some[32];
	most = std::min(most, 32);
	const int n = b->looks.ask(b->s, b->now, some, most);
	for (int i = 0; i < n; ++i)
	{
		const Question &o = some[i];
		q[i] = { o.number, o.what, o.by_map, o.walks, o.at[0], o.at[1], o.at[2], o.at[3], o.at[4], o.at[5], 0, 0 };
	}
	return n + b->lines.ask(b->s, b->now, q + n, most - n);
}

void astra_behaviour_answer(astra_behaviour *b, const astra_behaviour_answer_t *a, int32_t n)
{
	for (int32_t i = 0; i < n; ++i)
		if (a[i].number < 0)
			b->lines.answer(a[i]);
		else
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
	*w = { b->want.moves, b->s.puffs_in != puts || b->s.placed != placed, b->s.x, b->s.y, b->s.z, b->want.x, b->want.y,
		b->s.rest.resting() ? 2 : b->s.rest.phase == rest::Phase::Walk ? 1 : 0, 0 };
}

void astra_behaviour_moved(astra_behaviour *b, const astra_behaviour_went *went, astra_behaviour_her *h)
{
	Her &s = b->s;
	// (all the way: the step itself, not what is left of it once taken from where she is)
	auto went_by = [](double from, double step, double to) { return to == from + step ? step : to - from; };
	if (b->want.moves)
		moved(s, b->now, b->want, went_by(s.x, b->want.x, sane(went->x, s.x)), went_by(s.y, b->want.y, sane(went->y, s.y)), std::min(b->dt, 0.1));
	if (s.placed)
		s.z = sane(went->z, s.z);
	b->begun = false;
	// (none found: to her goal, the game may open what is between)
	*h = { s.x, s.y, s.z, s.yaw, s.vx, s.vy, s.speed, s.placed, static_cast<int32_t>(s.mode), s.puffs_out, s.puffs_in, s.puffs_done, 0,
		b->on ? b->on_x : s.goal_x, b->on ? b->on_y : s.goal_y, {} };
	int n = 0;
	rest::raise_rests(s.rest, [&](const char *token) { h->said[n++] = said(token); });
}
