// tests/pet_approach_tests.cpp - she steps under V's palm (runners/redengine/common/pet_approach.hpp): she gets there,
// facing him, with no jump in place, speed or turn on the way, at any frame rate.
#include "../runners/redengine/common/pet_approach.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace astra::pet_approach;

static int g_fail = 0;
#define CHECK(c)                                                                                                       \
	do                                                                                                                 \
	{                                                                                                                  \
		if (!(c))                                                                                                      \
		{                                                                                                              \
			std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                   \
			++g_fail;                                                                                                  \
		}                                                                                                              \
	} while (0)

struct Run
{
	bool arrived = false;
	double seconds = 0, worst_move = 0, worst_speed = 0, worst_up = 0, worst_down = 0, worst_turn = 0, worst_off_v = 0;
	Her end;
};

// V at the origin; the spot (tx, ty); she starts at `h`. Steps at `fps` for at most 6 s.
static Run walk(Her h, double tx, double ty, double fps)
{
	Run r;
	const double dt = 1.0 / fps;
	for (int i = 0; i < int(6 * fps); ++i)
	{
		const Her was = h;
		const bool there = step(h, tx, ty, 0, 0, dt);
		r.worst_move = std::max(r.worst_move, std::hypot(h.x - was.x, h.y - was.y) / dt);
		r.worst_speed = std::max(r.worst_speed, h.speed);
		r.worst_up = std::max(r.worst_up, (h.speed - was.speed) / dt);
		r.worst_down = std::max(r.worst_down, (was.speed - h.speed) / dt);
		r.worst_turn = std::max(r.worst_turn, off(was.yaw, h.yaw) / dt);
		r.worst_off_v = std::max(r.worst_off_v, off(h.yaw, std::atan2(-h.y, -h.x) * 180.0 / kPi));
		if (there)
		{
			r.arrived = true;
			r.seconds = (i + 1) * dt;
			break;
		}
	}
	r.end = h;
	return r;
}

int main()
{
	// from a metre off to one side, facing away: she gets there, faces V, and nothing jumps on the way
	for (double fps : { 30.0, 60.0, 144.0 })
	{
		Her h;
		h.x = 0.9, h.y = 0.9, h.yaw = 90;
		const Run r = walk(h, 0.5, 0.1, fps);
		CHECK(r.arrived);
		CHECK(r.seconds < 3.0);
		CHECK(std::hypot(r.end.x - 0.5, r.end.y - 0.1) <= kArrive);
		CHECK(off(r.end.yaw, std::atan2(-0.1, -0.5) * 180.0 / kPi) <= kFaced);
		CHECK(r.end.speed == 0);
		CHECK(r.worst_speed <= kMaxSpeed + 1e-9);
		CHECK(r.worst_move <= kMaxSpeed + 1e-9); // never put anywhere: she only walks
		CHECK(r.worst_up <= kAccel + 1e-6);
		std::printf("fps %.0f: worst slowing %.2f m/s2, worst turn %.0f deg/s, %.2f s\n", fps, r.worst_down, r.worst_turn, r.seconds);
		CHECK(r.worst_down <= 2.0 * kDecel + 0.4); // she slows to a stop, not to a halt
		CHECK(r.worst_turn <= kTurnRate + 1e-6);
	}
	// the same walk at 30 and 144 fps takes about as long
	{
		Her h;
		h.x = 1.1, h.y = -0.3, h.yaw = 0;
		const Run a = walk(h, 0.5, 0.1, 30), b = walk(h, 0.5, 0.1, 144);
		CHECK(a.arrived && b.arrived);
		CHECK(std::fabs(a.seconds - b.seconds) < 0.15 * b.seconds);
	}
	// a half step back, already facing V: she keeps facing him the whole way (no turning round for 15 cm)
	{
		Her h;
		h.x = 0.35, h.y = 0.1, h.yaw = std::atan2(-0.1, -0.35) * 180.0 / kPi;
		const Run r = walk(h, 0.5, 0.1, 60);
		CHECK(r.arrived);
		CHECK(r.worst_off_v < 10.0);
	}
	// already there and facing him: there at once, standing
	{
		Her h;
		h.x = 0.5, h.y = 0.1, h.yaw = std::atan2(-0.1, -0.5) * 180.0 / kPi;
		CHECK(step(h, 0.5, 0.1, 0, 0, 1.0 / 60));
		CHECK(h.speed == 0);
	}
	// there but facing away: she turns in place, at most kTurnRate, then is there
	{
		Her h;
		h.x = 0.5, h.y = 0.1, h.yaw = 0; // facing away from V (he is toward -x)
		CHECK(!step(h, 0.5, 0.1, 0, 0, 1.0 / 60));
		const Run r = walk(h, 0.5, 0.1, 60);
		CHECK(r.arrived);
		CHECK(r.seconds > 0.5); // ~170 degrees at 220 deg/s
		CHECK(r.worst_move == 0);
	}
	// no time, or no number: nothing moves
	{
		Her h;
		h.x = 1, h.y = 1, h.yaw = 10, h.speed = 0.4;
		const Her was = h;
		CHECK(!step(h, 0.5, 0.1, 0, 0, 0.0));
		CHECK(!step(h, 0.5, 0.1, 0, 0, NAN));
		CHECK(h.x == was.x && h.y == was.y && h.yaw == was.yaw && h.speed == was.speed);
	}
	// turn_toward goes the short way round, across +-180
	CHECK(std::fabs(turn_toward(170, -170, 30) - (-170)) < 1e-9);
	CHECK(std::fabs(turn_toward(-170, 170, 5) - (-175)) < 1e-9);
	if (g_fail)
	{
		std::printf("pet_approach: %d failed\n", g_fail);
		return 1;
	}
	std::printf("pet_approach: ok\n");
	return 0;
}
