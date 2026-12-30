// asks.hpp - what her walk (follow.hpp) asks the game about the world, and how often: is her spot free, does she stand in
// something, is the way to where she heads clear, and what she does while it is not. The game only answers; when to ask,
// how long to go by an answer and when to give up are the same in every game.
//
// A game is anything with these four:
//   bool knows(x, y, z)            its map of ways knows this place (no map, or no answer: false)
//   bool free(x, y, z, by_map)     she could stand there; by_map: the map speaks here, off it there is no way in
//   In   in(x, y, z, walks, by_map) what she stands in; walks: brushing past is not standing in it
//   bool clear(x0, y0, z0, x1, y1, z1) nothing stands on the straight way for her
#pragma once

#include "follow.hpp"

#include <cstdint>

namespace astra::follow
{
constexpr uint64_t SPOT_EVERY = 250; // ms: her spot, and what she stands in, four times a second...
constexpr uint64_t WAY_EVERY = 200;  // ...her way five times (a game that answers cheaply may be asked more often)...
constexpr double ROUND_TIME = 5.0;   // s: ...he stands, and coming along she gets no nearer him for this long: put too...
constexpr double ROUND_FAR = 5.0;    // m: ...unless she is about with him already
constexpr double WAY_MOVED = 1.0;    // m: ...and at once when she heads somewhere else

/// What she stands in.
enum class In
{
	Nothing,
	Body, // a car
	Wall,
};

/// What the answers changed, for the caller's log.
struct Note
{
	enum What
	{
		SpotTaken, // her spot (x, y) is blocked, she takes (to_x, to_y)
		SpotFree,
		InBody, // she stands in a car, in a wall, at (x, y): she steps out
		InWall,
		OutOfIt,
		OutBlocked, // ...and cannot: she is put at her spot
		WayStraight,
		WayAround, // to (x, y), by way of (to_x, to_y)
		WayNone,   // to (x, y) from (to_x, to_y)
		GivenUp,   // no way for STUCK_TIME: she is put at her spot
	} what;
	double x = 0, y = 0, to_x = 0, to_y = 0;
};

/// The questions of one walk, kept between frames.
struct Asks
{
	bool spots = true, ways = true; // which of them are asked at all
	uint64_t spot_every = SPOT_EVERY, way_every = WAY_EVERY;
	Trail trail;                    // where he walked: a way around for her
	bool in_body = false;           // a car stands on her
	Note notes[8] = {};             // this frame's
	int noted = 0;
	bool asked = false; // the game was asked for more than his own step this frame

	/// One frame, before step(): what the game answers goes into `p`. `now_ms`: a clock that never stands or goes back.
	template <class Game> void ask(const Her &s, Player &p, double dt, uint64_t now_ms, const Game &game)
	{
		noted = 0, asked = false;
		if (spots)
			ask_spot(s, p, now_ms, game);
		auto clear = [&](double x0, double y0, double z0, double x1, double y1, double z1) { return game.clear(x0, y0, z0, x1, y1, z1); };
		trail.add(p.x, p.y, p.z, dt, clear);
		if (ways && s.placed && !p.her_blocked)
			ask_way(s, p, now_ms, clear);
	}

	/// The last answers again, for a frame in which the game still looks (late.hpp). False: there are none of the place she
	/// is at, or appears at.
	bool tell(const Her &s, Player &p) const
	{
		if (spots && put != placings(s))
			return false;
		if (spots)
			tell_spot(p);
		if (ways && s.placed && !p.her_blocked)
			tell_way(s, p);
		return true;
	}

	/// How often she has gone from where she was: what was looked at before is of another place.
	static int placings(const Her &s) { return s.teleports + s.puffs_out + s.puffs_in; }

private:
	static bool on_way(const Her &s) { return std::hypot(s.goal_x - s.x, s.goal_y - s.y) > 0.3; }

	uint64_t spot_at = 0, way_at = 0, stuck_since = 0, onward_at = 0;
	int laid = 0;         // his trail, and how near she came, when she last got on
	double nearest = 0;
	int put = -1; // how often she had vanished and been put elsewhere when her spot was asked about
	bool taken = false, blocked = false, has_out = false, out_blocked = false;
	double free_x = 0, free_y = 0, out_x = 0, out_y = 0;
	Way way = Way::Straight, told = Way::Straight;
	double way_x = 0, way_y = 0, to_x = 0, to_y = 0; // the point she goes by, and the goal it leads to
	bool has_open = false; // she had a way from (open_x, open_y), and has walked no farther than BACK from there
	double open_x = 0, open_y = 0;
	int open_put = -1;
	static constexpr double BACK = 2.5; // m: at a run she is this far on before a late answer comes

	void note(Note::What what, double x = 0, double y = 0, double x1 = 0, double y1 = 0)
	{
		if (noted < static_cast<int>(sizeof notes / sizeof *notes))
			notes[noted++] = { what, x, y, x1, y1 };
	}

	template <class Game> void ask_spot(const Her &s, Player &p, uint64_t now_ms, const Game &game)
	{
		// put elsewhere since the last answer: that answer is of the place she left - asked again now. Kept, it said
		// "blocked, no way out" at her new place, and every frame of it put her elsewhere once more. Vanishing, she is
		// asked for where she will appear
		if (const int now = placings(s); now != put)
			spot_at = 0, put = now;
		if (now_ms >= spot_at)
		{
			spot_at = now_ms + spot_every, asked = true;
			double nx, ny;
			nominal_spot(s, p, nx, ny);
			const bool by_map = game.knows(p.x, p.y, p.z);
			// a spot he does not see (a fence, a car between) is not hers: she would stand on its other side
			auto is_free = [&](double x, double y) { return game.free(x, y, p.z, by_map) && game.clear(p.x, p.y, p.z, x, y, p.z); };
			const bool was_taken = taken;
			taken = !is_free(nx, ny) && free_spot_around(s, p, is_free, free_x, free_y);
			if (taken != was_taken)
				note(taken ? Note::SpotTaken : Note::SpotFree, nx, ny, free_x, free_y);
			// where she stands now: a car parked on her, a wall she was put in - she steps out even while he stands. Only
			// what is UNDER her counts: a car between him and her is her way's business (around it). Counted as "blocked"
			// it switched the way search off and she stepped out straight through that car. Walking, she may brush past a
			// car's side or a wall's foot: counted, each brush stopped her, and with the car between her and her spot she
			// was put there in a puff
			const In in = s.placed ? game.in(s.x, s.y, s.z, s.speed > 0.2, by_map) : In::Nothing;
			in_body = in == In::Body;
			if ((in != In::Nothing) != blocked)
				note(in == In::Body ? Note::InBody : in == In::Wall ? Note::InWall : Note::OutOfIt, s.x, s.y);
			blocked = in != In::Nothing;
			// she steps out to the nearest free place she can walk to; there is none, and her spot is across a car or a
			// wall: she is put there instead
			has_out = blocked && way_out(s, [&](double x, double y) { return game.free(x, y, s.z, by_map); },
				[&](double x0, double y0, double x1, double y1) { return game.clear(x0, y0, s.z, x1, y1, s.z); }, out_x, out_y);
			const bool was_out = out_blocked;
			out_blocked = blocked && !has_out && !game.clear(s.x, s.y, s.z, taken ? free_x : nx, taken ? free_y : ny, p.z);
			if (out_blocked && !was_out)
				note(Note::OutBlocked);
		}
		tell_spot(p);
	}

	void tell_spot(Player &p) const
	{
		p.has_free_spot = taken, p.free_x = free_x, p.free_y = free_y;
		p.her_blocked = blocked;
		p.has_out = has_out, p.out_x = out_x, p.out_y = out_y;
		if (out_blocked)
			p.way_stuck = true;
	}

	/// Her way to her goal (where step() headed her last frame): straight if clear, else around - his trail, a corner.
	/// None: she steps back to where she had one (tell_way) or waits, and after STUCK_TIME of it she is put at her spot,
	/// never walked through a car.
	template <class Clear> void ask_way(const Her &s, Player &p, uint64_t now_ms, Clear clear)
	{
		if (!on_way(s))
			way = Way::Straight, stuck_since = 0;
		else if (now_ms >= way_at || std::hypot(s.goal_x - to_x, s.goal_y - to_y) > WAY_MOVED)
		{
			way_at = now_ms + way_every, asked = true;
			to_x = s.goal_x, to_y = s.goal_y;
			way = find_way(s.x, s.y, s.z, to_x, to_y, p.z, trail, clear, way == Way::Around, way_x, way_y, p.z, way_x, way_y);
			if (way != told)
			{
				told = way;
				if (way == Way::Around)
					note(Note::WayAround, to_x, to_y, way_x, way_y);
				else
					note(way == Way::None ? Note::WayNone : Note::WayStraight, to_x, to_y, s.x, s.y);
			}
			if (way != Way::None)
				stuck_since = 0, has_open = true, open_x = s.x, open_y = s.y, open_put = placings(s);
			else if (!stuck_since)
				stuck_since = now_ms;
		}
		// where he jumped she sees no more of his trail but what is behind her: she walked to and fro on it for good
		const double off = std::hypot(p.x - s.x, p.y - s.y);
		// (straight one moment and round the next, at a gate, is that too)
		if (s.mode != Mode::Follow || !on_way(s) || off < ROUND_FAR || trail.laid != laid || off < nearest - 0.3)
			onward_at = now_ms, laid = trail.laid, nearest = off;
		tell_way(s, p);
		if ((stuck_since && now_ms - stuck_since > STUCK_TIME * 1000) || (way != Way::Straight && now_ms - onward_at > ROUND_TIME * 1000))
		{
			p.way_stuck = true;
			stuck_since = 0, onward_at = now_ms;
			way = Way::Straight;
			note(Note::GivenUp);
		}
	}

	void tell_way(const Her &s, Player &p) const
	{
		if (way == Way::Straight || !on_way(s))
			return;
		p.has_way = true, p.way_back = false;
		p.way_x = way == Way::Around ? way_x : s.x, p.way_y = way == Way::Around ? way_y : s.y;
		// none: a step nearer a fence than a game's lines are wide, and every line from there is closed, whichever way it
		// goes. She steps back to where she still had a way; she has just come from there, so nothing is asked about it
		if (way == Way::None && has_open && open_put == placings(s) && std::hypot(open_x - s.x, open_y - s.y) < BACK)
			p.way_back = true, p.way_x = open_x, p.way_y = open_y;
	}
};
} // namespace astra::follow
