// sun.hpp - the game's sun for a REDengine game, from its clock. Neither game hands its sun's direction to a script:
// both move it along a trajectory of their world (REDengine 4's GlobalLightingTrajectory: latitude, a rotation offset,
// the season; REDengine 3's CGlobalLightingTrajectory: a yaw and a height curve over the day), kept in the world's
// environment, which no script reads. So it is computed here: either as an astronomical sun - a latitude, a
// declination, the whole path turned about the vertical, its noon - whose numbers are each game's, fitted to the game's
// own shadows (Cyberpunk), or between MARKS measured from the game's shadows at a few hours (The Witcher 3, whose sun
// no astronomical path fits); both set in its ini ([sun]). Z-up world: x east, y north before the turn.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace astra::sun
{
constexpr double PI = 3.14159265358979323846;

/// The sun's path: degrees, hours.
struct Path
{
	double lat = 45, decl = 15, yaw = 0, noon = 12;
	/// Cyberpunk keeps its high sun off the zenith: the higher the astronomical sun, the further it is turned to the
	/// south about the east-west axis - by `tilt` degrees times (the sine of its height) to the power `tilt_pow`.
	/// 0: a plain astronomical path.
	double tilt = 0, tilt_pow = 3.7;
};

/// Toward the sun at `hour` (0..24, the game's clock), unit, Z up.
inline void toward(const Path &p, double hour, double out[3])
{
	const double r = PI / 180.0;
	const double h = (hour - p.noon) * 15.0 * r;
	const double cl = std::cos(p.lat * r), sl = std::sin(p.lat * r), cd = std::cos(p.decl * r), sd = std::sin(p.decl * r);
	const double e = -cd * std::sin(h);                    // east: before noon the sun is in the east
	const double n0 = sd * cl - cd * std::cos(h) * sl;     // north: at noon it is south of a northern latitude
	const double u0 = sd * sl + cd * std::cos(h) * cl;     // up
	const double t = p.tilt != 0 && u0 > 0 ? p.tilt * r * std::pow(u0, p.tilt_pow) : 0.0;
	const double n = n0 * std::cos(t) - u0 * std::sin(t), u = n0 * std::sin(t) + u0 * std::cos(t);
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
	/// The sky's light around her while a low sun colours it (linear, its luminance 1: it changes her colour, not how
	/// bright she is). `sky_low` false: a neutral sky, by day and at night - her engine's own fill is that already.
	float sky[3] = { 1, 1, 1 };
	bool sky_low = false;
};

/// A game's own sun at one hour of its clock, measured from its shadows: toward it (azimuth: degrees from +y toward
/// +x, before the path's turn; elevation: degrees up) and how much of its light the game still gives - 1 in full, 0
/// once it has let the sun go. A game's sun need not be astronomical: The Witcher 3's turns about the sky at an even
/// ~14.5 degrees an hour, stands only 42 degrees up at noon, and its light is gone by 21:00 while the sun is still a
/// few degrees up (Velen, 2026-12-07) - no latitude and declination fit all of that.
struct Mark
{
	double hour = 0, az = 0, el = 0, light = 1;
};

/// "hour:azimuth:elevation[:light] ..." (whitespace or commas between marks) -> the marks by hour; fewer than two
/// parse -> none (the caller keeps its arc).
inline std::vector<Mark> parse_marks(const char *s)
{
	std::vector<Mark> m;
	while (s && *s)
	{
		while (*s == ' ' || *s == ',' || *s == '\t')
			++s;
		if (!*s)
			break;
		Mark k;
		char *e = nullptr;
		double v[4] = { 0, 0, 0, 1 };
		int n = 0;
		for (; n < 4; ++n)
		{
			v[n] = std::strtod(s, &e);
			if (e == s)
				break;
			s = e;
			if (*s != ':')
			{
				++n;
				break;
			}
			++s;
		}
		if (n < 3)
			return {};
		k.hour = v[0], k.az = v[1], k.el = v[2], k.light = n > 3 ? std::clamp(v[3], 0.0, 1.0) : 1.0;
		m.push_back(k);
	}
	if (m.size() < 2)
		return {};
	std::sort(m.begin(), m.end(), [](const Mark &a, const Mark &b) { return a.hour < b.hour; });
	return m;
}

/// Toward the sun at `hour` between the marks around it (the day wraps at 24 h, the azimuth turns the short way),
/// unit, Z up, turned by the path's yaw; `given`: how much of its light the game gives then.
inline void toward_marks(const std::vector<Mark> &m, double yaw, double hour, double out[3], double &given)
{
	hour = std::fmod(std::fmod(hour, 24.0) + 24.0, 24.0);
	size_t i = 0;
	while (i < m.size() && m[i].hour <= hour)
		++i;
	const Mark &a = i == 0 ? m.back() : m[i - 1];
	const Mark &b = i == m.size() ? m.front() : m[i];
	double span = b.hour - a.hour, at = hour - a.hour;
	if (span <= 0)
		span += 24.0;
	if (at < 0)
		at += 24.0;
	const double f = span > 1e-9 ? std::clamp(at / span, 0.0, 1.0) : 0.0;
	double daz = std::fmod(b.az - a.az, 360.0);
	if (daz > 180.0)
		daz -= 360.0;
	else if (daz < -180.0)
		daz += 360.0;
	const double r = PI / 180.0;
	const double az = (a.az + daz * f + yaw) * r, el = (a.el + (b.el - a.el) * f) * r;
	out[0] = std::cos(el) * std::sin(az), out[1] = std::cos(el) * std::cos(az), out[2] = std::sin(el);
	given = a.light + (b.light - a.light) * f;
}

/// The light from a sun `toward` (unit, Z up), of which the game gives `given` (1 in full): the sun while it is up
/// (warmer and weaker toward the horizon), else the moon on the opposite side of the sky (cool, weak; `moon_shadow`:
/// its shadow is cast, as The Witcher's moonlit nights cast one). `clear`: how much of the sky is clear (the weather:
/// 1 clear, ~0.1 overcast or rain); `in_sun`: nothing stands between her and the light (a ray toward it), < 0 unknown.
inline Light light_toward(const double toward_sun[3], double given, double clear, double in_sun, bool moon_shadow);

/// The light at `hour` on the astronomical path `p`.
inline Light light_at(const Path &p, double hour, double clear, double in_sun, bool moon_shadow)
{
	double t[3];
	toward(p, hour, t);
	return light_toward(t, 1.0, clear, in_sun, moon_shadow);
}

/// The light at `hour` between a game's measured marks (none: the astronomical path).
inline Light light_at(const Path &p, const std::vector<Mark> &marks, double hour, double clear, double in_sun, bool moon_shadow)
{
	if (marks.size() < 2)
		return light_at(p, hour, clear, in_sun, moon_shadow);
	double t[3], given = 1.0;
	toward_marks(marks, p.yaw, hour, t, given);
	return light_toward(t, given, clear, in_sun, moon_shadow);
}

/// How much of her the light reaches, 0..1: rays toward it from points up her body on both her sides, one at a time in
/// turn. One ray from her chest said all or nothing, so at the edge of a bridge's shade her whole shadow came and went.
/// The turn of all of them is the time the answer takes to change.
class Reach
{
public:
	static constexpr int kRays = 8;

	/// Where the next ray starts, from her feet (Z up, metres at her natural size): up her body, 0.2 m to a side across
	/// the light.
	void next_from(const double toward[3], double from[3]) const
	{
		const double flat = std::hypot(toward[0], toward[1]);
		const double side = (m_next & 1) ? 0.2 : -0.2;
		from[0] = flat > 1e-6 ? -toward[1] / flat * side : side;
		from[1] = flat > 1e-6 ? toward[0] / flat * side : 0.0;
		from[2] = 0.15 + 0.45 * (m_next / 2);
	}
	/// That ray's answer.
	void say(bool lit)
	{
		m_lit[m_next] = lit;
		m_next = (m_next + 1) % kRays;
		if (m_said < kRays)
			++m_said;
	}
	/// Every ray has been asked where she stands now.
	bool full() const { return m_said == kRays; }
	/// She is somewhere else: what the rays said is of another place.
	void forget() { m_said = 0, m_next = 0; }
	/// The part of the rays that reached the light; < 0 with none asked.
	double part() const
	{
		int lit = 0;
		for (int i = 0; i < m_said; ++i)
			lit += m_lit[i];
		return m_said ? double(lit) / m_said : -1.0;
	}

private:
	bool m_lit[kRays] = {};
	int m_next = 0, m_said = 0;
};

/// Is the sky above her, out of rays straight up: the first answer counts at once, a change of it once it has held for
/// `kHold` seconds - a beam, a lamp post or a bridge's edge passed under does not blink her colour. Not asked yet, or the
/// ray gave no answer: no sky.
class OpenSky
{
public:
	static constexpr double kHold = 0.75;
	/// `lit`: 1 nothing above her, 0 a roof, < 0 no answer; `now` in seconds.
	bool say(double lit, double now)
	{
		if (lit < 0)
			return forget(), false;
		const bool open = lit > 0.5;
		if (!m_known || open == m_open)
			m_open = open, m_known = true, m_other = -1;
		else if (m_other < 0)
			m_other = now;
		else if (now - m_other >= kHold)
			m_open = open, m_other = -1;
		return m_open;
	}
	bool open() const { return m_known && m_open; }
	/// She is somewhere else: what the ray said is of another place.
	void forget() { m_known = m_open = false, m_other = -1; }

private:
	bool m_known = false, m_open = false;
	double m_other = -1; // since when the ray says the other
};

/// The sky a low sun colours: full at the horizon, none from ~30 degrees up and from ~6 below, and none in a weather or
/// at an hour the game's sun does not come through. No script of either game reads its sky's colour, so it is made here.
inline void low_sky(double up, double given, double clear, Light &l)
{
	const double low = up >= 0.0 ? 1.0 - up / 0.5 : 1.0 + up / 0.1;
	const double k = std::clamp(low, 0.0, 1.0) * std::clamp(given, 0.0, 1.0) * std::clamp(clear, 0.0, 1.0);
	if (k <= 0.0)
		return;
	const double c[3] = { 1.0, 1.0 - 0.30 * k, 1.0 - 0.52 * k };
	const double lum = 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
	for (int i = 0; i < 3; ++i)
		l.sky[i] = static_cast<float>(c[i] / lum);
	l.sky_low = true;
}

inline Light light_toward(const double toward_sun[3], double given, double clear, double in_sun, bool moon_shadow)
{
	Light l;
	for (int i = 0; i < 3; ++i)
		l.toward[i] = toward_sun[i];
	given = std::clamp(given, 0.0, 1.0);
	const double up = l.toward[2];
	low_sky(up, given, clear, l);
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
		// what the game no longer gives of it dims her key light (never to nothing: the sky's is left) and her shadow
		l.intensity = static_cast<float>(std::max(0.05, clear) * (0.35 + 0.65 * rise) * (0.25 + 0.75 * given));
		l.visible = static_cast<float>(std::clamp(clear, 0.0, 1.0) * given);
	}
	if (in_sun >= 0)
		l.visible *= static_cast<float>(std::clamp(in_sun, 0.0, 1.0));
	return l;
}
} // namespace astra::sun
