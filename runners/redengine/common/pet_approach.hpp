// pet_approach.hpp - she steps under V's palm before he pets her (stage D), instead of being put there.
// When the pet starts she walks to the spot (the clip's palm is over her head there) and turns to face V. Only then
// does V's workspot begin.
// - Her speed eases in and out: it is capped by what still stops her at the spot under kDecel, and the last few
//   centimetres close by kSettle. Her engine reads it as a walk, so her feet step.
// - From more than kTurnAway away she faces where she walks. Nearer, she keeps facing V and shifts her weight, so a
//   half step back is not a moonwalk.
// - She turns at most kTurnRate.
// Pure, portable C++ (tests/pet_approach_tests.cpp): positions in, positions out. The core owns the clock and what
// happens when she does not get there in time.
#pragma once

#include <algorithm>
#include <cmath>

namespace astra::pet_approach
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kMaxSpeed = 0.9;  // m/s: an unhurried step
constexpr double kAccel = 1.6;     // m/s^2 to get going
constexpr double kDecel = 1.2;     // m/s^2 to stop at the spot
constexpr double kArrive = 0.002;  // m: there (her speed has come down to zero on the way: no last hop)
constexpr double kFaced = 4.0;     // degrees: turned to V
constexpr double kTurnRate = 220.0; // degrees/s
constexpr double kTurnAway = 0.3;  // m: from further than this she faces where she walks
constexpr double kSettle = 0.15;    // s: the last few centimetres close by this time constant, so her speed comes to
                                   // nothing, not to a halt from a walk

/// Her on the ground plane (the game's horizontal axes): position, the way she faces (degrees, atan2(dy, dx)), her
/// speed this step (m/s, for her walk).
struct Her
{
	double x = 0, y = 0, yaw = 0, speed = 0;
};

/// `a` turned toward `b` by at most `max_deg`; degrees.
inline double turn_toward(double a, double b, double max_deg)
{
	double d = std::fmod(b - a + 540.0, 360.0) - 180.0;
	d = std::clamp(d, -max_deg, max_deg);
	double r = std::fmod(a + d + 540.0, 360.0) - 180.0;
	return r;
}

/// How far `a` is from `b`, degrees (0..180).
inline double off(double a, double b)
{
	return std::fabs(std::fmod(b - a + 540.0, 360.0) - 180.0);
}

/// One step of `dt` seconds toward the spot (tx, ty), ending facing (fx, fy) (V). True once she stands there facing
/// him; then her speed is zero.
inline bool step(Her &h, double tx, double ty, double fx, double fy, double dt)
{
	if (!(dt > 0) || !std::isfinite(dt))
		return false;
	const double dx = tx - h.x, dy = ty - h.y;
	const double d = std::hypot(dx, dy);
	const double to_v = std::atan2(fy - h.y, fx - h.x) * 180.0 / kPi;
	if (d <= kArrive)
	{
		h.x = tx, h.y = ty, h.speed = 0;
		h.yaw = turn_toward(h.yaw, to_v, kTurnRate * dt);
		return off(h.yaw, to_v) <= kFaced;
	}
	const double can_stop = std::sqrt(2.0 * kDecel * d);
	const double want = std::min({ kMaxSpeed, can_stop, d / kSettle });
	h.speed = want > h.speed ? std::min(want, h.speed + kAccel * dt) : want;
	const double move = std::min(d, h.speed * dt);
	h.x += dx / d * move, h.y += dy / d * move;
	const double face = d > kTurnAway ? std::atan2(dy, dx) * 180.0 / kPi : to_v;
	h.yaw = turn_toward(h.yaw, face, kTurnRate * dt);
	return false;
}
}
