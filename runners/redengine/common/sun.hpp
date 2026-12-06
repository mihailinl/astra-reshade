// sun.hpp - the game's sun for a REDengine game, from its clock. Neither game hands its sun's direction to a script:
// both move it along a trajectory of their world (REDengine 4's GlobalLightingTrajectory: latitude, a rotation offset,
// the season; REDengine 3's CGlobalLightingTrajectory: a yaw and a height curve over the day), kept in the world's
// environment, which no script reads. So it is computed here as an astronomical sun - a latitude, a declination, the
// whole path turned about the vertical, its noon - whose numbers are each game's, fitted to the game's own shadows and
// set in its ini ([sun]). Z-up world: x east, y north before the turn.
#pragma once

#include <algorithm>
#include <cmath>

namespace astra::sun
{
constexpr double PI = 3.14159265358979323846;

/// The sun's path: degrees, hours.
struct Path
{
	double lat = 45, decl = 15, yaw = 0, noon = 12;
};

/// Toward the sun at `hour` (0..24, the game's clock), unit, Z up.
inline void toward(const Path &p, double hour, double out[3])
{
	const double r = PI / 180.0;
	const double h = (hour - p.noon) * 15.0 * r;
	const double cl = std::cos(p.lat * r), sl = std::sin(p.lat * r), cd = std::cos(p.decl * r), sd = std::sin(p.decl * r);
	const double e = -cd * std::sin(h);                    // east: before noon the sun is in the east
	const double n = sd * cl - cd * std::cos(h) * sl;      // north: at noon it is south of a northern latitude
	const double u = sd * sl + cd * std::cos(h) * cl;      // up
	const double cy = std::cos(p.yaw * r), sy = std::sin(p.yaw * r);
	out[0] = e * cy - n * sy, out[1] = e * sy + n * cy, out[2] = u;
}

/// What the light says to her engine: toward it (Z up), its linear colour, its intensity (a clear noon: 1) and how
/// much of it reaches her (her shadow's strength follows it).
struct Light
{
	double toward[3] = { 0, 0, 1 };
	float color[3] = { 1, 1, 1 };
	float intensity = 1, visible = 1;
	bool moon = false; // the sun is down: the moon's light, opposite the sun's path
};

/// The light at `hour`: the sun while it is up (warmer and weaker toward the horizon), else the moon on the opposite
/// side of the sky (cool, weak; `moon_shadow`: its shadow is cast, as The Witcher's moonlit nights cast one). `clear`:
/// how much of the sky is clear (the weather: 1 clear, ~0.1 overcast or rain); `in_sun`: nothing stands between her
/// and the light (a ray toward it), < 0 unknown.
inline Light light_at(const Path &p, double hour, double clear, double in_sun, bool moon_shadow)
{
	Light l;
	toward(p, hour, l.toward);
	const double up = l.toward[2];
	if (up < 0.0)
	{
		l.moon = true;
		for (double &c : l.toward)
			c = -c;
		l.color[0] = 0.62f, l.color[1] = 0.72f, l.color[2] = 1.0f;
		l.intensity = static_cast<float>(0.25 * std::clamp(clear, 0.0, 1.0));
		l.visible = moon_shadow ? static_cast<float>(std::clamp(clear, 0.0, 1.0)) : 0.0f;
	}
	else
	{
		// warm at the horizon (about sunset's 1.0, 0.55, 0.3), white-yellow from ~30 degrees up
		const double k = std::clamp(up / 0.5, 0.0, 1.0);
		l.color[0] = 1.0f, l.color[1] = static_cast<float>(0.55 + 0.40 * k), l.color[2] = static_cast<float>(0.30 + 0.55 * k);
		const double rise = std::clamp(up / 0.1, 0.0, 1.0); // fading in over its first ~6 degrees
		l.intensity = static_cast<float>(std::max(0.05, clear) * (0.35 + 0.65 * rise));
		l.visible = static_cast<float>(std::clamp(clear, 0.0, 1.0));
	}
	if (in_sun >= 0)
		l.visible *= static_cast<float>(std::clamp(in_sun, 0.0, 1.0));
	return l;
}
} // namespace astra::sun
