// follow.hpp - Astra's follow brain for a game whose world is Z-up METRES and right-handed (x east, y north, z up):
// both REDengine 3 (The Witcher 3) and REDengine 4 (Cyberpunk 2077). A port of AstraUE's M.follow
// (runners/unreal/AstraUE/Scripts/main.lua) without its collision sweeps and navmesh hints: a spot behind and to the
// right of the player, a catch-up with a linear accel/brake ramp, a stand/go hysteresis, staying put while the player
// stands (stepping away when she is on top of him, coming back when she is far), larger distances in first person,
// and a put-at-her-spot when she falls too far behind or a floor apart. Raw facts out: her position, her facing, her
// velocity and speed - her animation set decides walk or run.
#pragma once

#include <algorithm>
#include <cmath>

namespace astra::follow
{
// the follow brain's numbers (metres, seconds): AstraUE's, divided by 100
constexpr double BACK = 1.40, SIDE = 0.90;  // her spot: behind and to the right of the player
constexpr double NEAR_ENOUGH = 0.35;        // she stops this close to her spot
constexpr double STAY_RADIUS = 3.00;        // while he stands, she stays put this near him
constexpr double NEAR_PLAYER = 0.90;        // ...and steps away when nearer him than this
constexpr double TELEPORT = 25.0;           // further than this from her spot: she is put there
constexpr double FLOOR_APART = 3.0;         // ...or a floor apart
constexpr double WALK_PACE = 0.70;          // her slowest catch-up pace (the built-in pack's no-slide walk)
constexpr double RUN_MAX = 9.50;
constexpr double GO_START = 0.15, GO_STOP = 0.08; // his pace edges: going / standing (hysteresis)
constexpr double FIRST_PERSON_DIST = 1.00;  // the camera this near his centre is his eyes
constexpr double FIRST_PERSON_LEAVE = 1.40;
constexpr double FIRST_PERSON_SCALE = 1.6;  // in first person every distance is this much larger
constexpr double SETTLE = 3.0;              // m/s^2: her pace settling to WALK_PACE when he stops
constexpr double CALM_PACE = 1.20;          // her catch-up never runs ahead of a slow player
constexpr double ACCEL = 7.0, BRAKE = 10.0; // her catch-up ramp, m/s^2
constexpr double GAP_MAX = 0.25, JUMP_SPEED = 40.0; // his measured velocity: a hitch or a jump starts it over
constexpr double PI = 3.14159265358979323846;

/// What the game says about the player this frame (Z-up metres, degrees: yaw 0 = +X, 90 = +Y).
struct Player
{
	double x = 0, y = 0, z = 0;
	double yaw = 0;           // where his body faces
	double camera_dist = -1;  // the camera's distance from his centre; < 0: unknown
	// her spot, from his centre: this far behind him (negative: ahead) and this far to his right. A game whose camera
	// hangs close behind the player (The Witcher 3) wants her beside him, not between him and the lens.
	double back = BACK, side = SIDE;
	// the game's word that her nominal spot (nominal_spot) is blocked - a fence, a wall - and where the nearest free one
	// is: she heads there instead
	bool has_free_spot = false;
	double free_x = 0, free_y = 0;
	// the game's word that where she stands NOW is blocked (inside a parked car, a wall): she leaves for her spot even
	// while he stands
	bool her_blocked = false;
};

/// Her state, owned by the caller, kept between frames.
struct Her
{
	bool placed = false, going = false, first_person = false, has_aim = false;
	double x = 0, y = 0, z = 0, yaw = 0;
	double v = 0, vx = 0, vy = 0, speed = 0;
	double aim_x = 0, aim_y = 0;
	int teleports = 0;
};

/// His velocity measured from his own displacement over real time (averaged over ~50 ms).
struct Motion
{
	bool has = false, has_v = false;
	double x = 0, y = 0, t = 0, vx = 0, vy = 0;

	void sample(double px, double py, double now)
	{
		if (has)
		{
			const double gap = now - t;
			if (gap <= 0)
				return;
			const double ux = (px - x) / gap, uy = (py - y) / gap;
			if (gap > GAP_MAX || ux * ux + uy * uy > JUMP_SPEED * JUMP_SPEED)
				has_v = false;
			else
			{
				const double k = std::min(1.0, gap * 20);
				if (!has_v)
					vx = ux, vy = uy, has_v = true;
				else
					vx += (ux - vx) * k, vy += (uy - vy) * k;
			}
		}
		x = px, y = py, t = now, has = true;
	}
	double speed() const { return has_v ? std::sqrt(vx * vx + vy * vy) : 0.0; }
};

inline double wrap180(double a)
{
	a = std::fmod(a + 180.0, 360.0);
	if (a < 0)
		a += 360.0;
	return a - 180.0;
}

/// Turn `from` toward `to` (degrees) by at most `step`.
inline double turn(double from, double to, double step)
{
	const double d = wrap180(to - from);
	if (std::fabs(d) <= step)
		return to;
	return from + (d > 0 ? step : -step);
}

inline double catchup_want(double pspeed, double d, double near_enough)
{
	if (d <= near_enough)
		return 0;
	const double want = std::min(std::max(pspeed * 1.1, d * 1.5), RUN_MAX);
	return std::max(want, WALK_PACE);
}

inline double accel_brake(double v, double want, double dt)
{
	if (v < want)
		return std::min(want, v + ACCEL * dt);
	return std::max(want, v - BRAKE * dt);
}

/// Her spot beside him as the follow brain computes it (before the game's free-spot word): a caller that asks the game
/// whether the spot is free asks about this one.
inline void nominal_spot(const Her &s, const Player &p, double &x, double &y)
{
	const double dscale = s.first_person ? FIRST_PERSON_SCALE : 1.0;
	const double yr = p.yaw * PI / 180.0;
	const double fx = std::cos(yr), fy = std::sin(yr);
	const double rx = fy, ry = -fx; // right-handed, Z up: the right of (fx, fy)
	x = p.x - fx * p.back * dscale + rx * p.side * dscale;
	y = p.y - fy * p.back * dscale + ry * p.side * dscale;
}

/// For a game that can only say whether ONE spot is free (a car parked there, a wall): the nearest free spot around him
/// - her nominal offset turned by ±30°, ±60° ... 180° about him, at its own distance, then nearer, then further - the
/// first one `is_free(x, y)` accepts. false: none is (she keeps her nominal spot).
template <class Free>
inline bool free_spot_around(const Her &s, const Player &p, Free is_free, double &x, double &y)
{
	double nx, ny;
	nominal_spot(s, p, nx, ny);
	const double ox = nx - p.x, oy = ny - p.y;
	static const double kTurns[] = { 0, 30, -30, 60, -60, 90, -90, 120, -120, 150, -150, 180 };
	static const double kScales[] = { 1.0, 0.7, 1.4 };
	for (double t : kTurns)
	{
		const double r = t * PI / 180.0, c = std::cos(r), sn = std::sin(r);
		for (double sc : kScales)
		{
			if (t == 0 && sc == 1.0)
				continue; // the nominal spot itself: the caller found it blocked
			const double cx = p.x + (ox * c - oy * sn) * sc, cy = p.y + (ox * sn + oy * c) * sc;
			if (is_free(cx, cy))
			{
				x = cx, y = cy;
				return true;
			}
		}
	}
	return false;
}

/// One frame of the follow brain. `ground`: the height under her (NaN: the player's).
inline void step(Her &s, const Player &p, const Motion &m, double dt, double ground = NAN)
{
	if (p.camera_dist < 0)
		s.first_person = false;
	else if (p.camera_dist < FIRST_PERSON_DIST)
		s.first_person = true;
	else if (p.camera_dist > FIRST_PERSON_LEAVE)
		s.first_person = false;
	const double dscale = s.first_person ? FIRST_PERSON_SCALE : 1.0;
	const double back = p.back * dscale, side = p.side * dscale, near_enough = NEAR_ENOUGH * dscale,
	             stay_radius = STAY_RADIUS * dscale, near_player = NEAR_PLAYER * dscale;
	const double yr = p.yaw * PI / 180.0;
	const double fx = std::cos(yr), fy = std::sin(yr);
	double tx, ty;
	nominal_spot(s, p, tx, ty);
	if (p.has_free_spot)
		tx = p.free_x, ty = p.free_y;
	const double gz = std::isnan(ground) ? p.z : ground;
	const double pspeed = m.speed();
	const double to_spot = std::hypot(tx - s.x, ty - s.y);

	if (!s.placed || to_spot > TELEPORT || std::fabs(gz - s.z) > FLOOR_APART)
	{
		s.x = tx, s.y = ty, s.z = gz, s.yaw = p.yaw;
		s.v = s.vx = s.vy = s.speed = 0;
		s.going = false, s.has_aim = false;
		if (s.placed)
			s.teleports++;
		s.placed = true;
		return;
	}
	if (pspeed >= GO_START)
		s.going = true;
	else if (pspeed < GO_STOP)
		s.going = false;
	const double to_player = std::hypot(p.x - s.x, p.y - s.y);
	double goal_x = tx, goal_y = ty;
	if (!s.going)
	{
		if (!s.has_aim && (to_player < near_player || to_player > stay_radius))
		{
			const double r = std::hypot(back, side);
			double ux = -fx, uy = -fy; // right on top of him: behind him
			if (to_player > 1e-3)
				ux = (s.x - p.x) / to_player, uy = (s.y - p.y) / to_player;
			s.aim_x = p.x + ux * r, s.aim_y = p.y + uy * r, s.has_aim = true;
		}
		if (p.her_blocked)
			s.aim_x = tx, s.aim_y = ty, s.has_aim = true;
		if (s.has_aim)
			goal_x = s.aim_x, goal_y = s.aim_y;
		else
			goal_x = s.x, goal_y = s.y;
	}
	else
		s.has_aim = false;
	double dx = goal_x - s.x, dy = goal_y - s.y;
	double d = std::hypot(dx, dy);
	// stepping out of a blocked place she goes all the way to her free spot: "near enough" would leave her half in a car
	const double arrive = p.her_blocked ? 0.05 : near_enough;
	if (s.has_aim && d <= arrive)
		s.has_aim = false;

	double want;
	if (s.going && d <= near_enough)
		want = std::min(pspeed, RUN_MAX);
	else if (s.going)
		want = std::min(catchup_want(pspeed, d, near_enough), std::max(pspeed * 1.5, CALM_PACE));
	else
		want = std::min(catchup_want(pspeed, d, arrive), std::max(WALK_PACE, s.v - SETTLE * dt));
	s.v = accel_brake(s.v, want, dt);
	const double stepd = std::min(s.v * dt, d);
	double mx = 0, my = 0;
	if (d > 1e-3 && stepd > 0)
	{
		double ux = dx / d, uy = dy / d;
		if (to_player < near_player && to_player > 1e-3)
		{
			const double push = (1 - to_player / near_player) * 3.0;
			ux -= (p.x - s.x) / to_player * push, uy -= (p.y - s.y) / to_player * push;
			const double l = std::hypot(ux, uy);
			if (l > 1e-3)
				ux /= l, uy /= l;
			else
				ux = dx / d, uy = dy / d;
		}
		mx = ux * stepd, my = uy * stepd;
		s.x += mx, s.y += my;
		if (stepd > 0.003)
			s.yaw = turn(s.yaw, std::atan2(uy, ux) * 180.0 / PI, 540 * dt);
	}
	else if (!s.going)
	{
		double face = p.yaw;
		if (s.first_person)
			face = std::atan2(p.y - s.y, p.x - s.x) * 180.0 / PI;
		s.yaw = turn(s.yaw, face, 90 * dt);
	}
	s.z += (gz - s.z) * std::min(1.0, dt * 8);
	const double inv = dt > 0 ? 1 / dt : 0;
	s.vx = mx * inv, s.vy = my * inv;
	s.speed = std::hypot(s.vx, s.vy);
}
} // namespace astra::follow
