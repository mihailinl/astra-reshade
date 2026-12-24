// common/sun.hpp (the REDengine providers' sun): The Witcher 3's marks at the hours they were measured give back the
// measurements, the night is the moon's, the day wraps, the azimuth turns the short way, a bad string is refused, and the
// astronomical path (Cyberpunk's) still answers what it answered before the marks (its old body, copied).
#include "../runners/redengine/common/sun.hpp"

#include <cstdio>

using namespace astra::sun;

static int fails = 0;
static void expect(bool ok, const char *what)
{
	if (!ok)
		++fails, std::printf("FAIL: %s\n", what);
}

static void az_el(const double t[3], double &az, double &el)
{
	az = std::atan2(t[0], t[1]) * 180.0 / PI, el = std::asin(std::clamp(t[2], -1.0, 1.0)) * 180.0 / PI;
}

/// How red her lit side comes out against its blue (linear), as her engine folds the light (`scene_light/fold.rs`): the
/// sky, pulled a quarter to grey, plus the sun; the colour held to 1.6 between its channels. No sky: a white one.
static double warmth(const Light &l, bool with_sky, double sun_part = 1.0)
{
	const float white[3] = { 1, 1, 1 }, *k = with_sky && l.sky_low ? l.sky : white;
	const double y = 0.2126 * k[0] + 0.7152 * k[1] + 0.0722 * k[2];
	double c[3];
	for (int i = 0; i < 3; ++i)
		c[i] = k[i] + (y - k[i]) * 0.25 + l.color[i] * l.intensity * sun_part;
	return std::min(c[0] / c[2], 1.6);
}

int main()
{
	const char *velen = "0:0:-35:0 3:50:-2:0 4.32:69.6:10.7:1 5.88:91.8:18:1 8.95:134.9:35:1 12:180:41.7:1 "
						"15.05:-134.9:35:1 18.12:-91.8:18:1 19.68:-69.6:10.7:1 21:-50:-2:0";
	const auto m = parse_marks(velen);
	expect(m.size() == 10, "ten marks");
	const double meas[][3] = { { 12.0, 180, 41.7 }, { 15.05, -134.9, 35 }, { 18.12, -91.8, 18 }, { 19.68, -69.6, 10.7 } };
	for (auto &q : meas)
	{
		double t[3], g, az, el;
		toward_marks(m, 0, q[0], t, g);
		az_el(t, az, el);
		const double daz = std::fabs(std::remainder(az - q[1], 360.0));
		std::printf("%5.2f h: %7.1f %5.1f given %.2f\n", q[0], az, el, g);
		expect(daz < 0.05 && std::fabs(el - q[2]) < 0.05 && g > 0.99, "a measured mark comes back");
	}
	for (double h = 0; h < 24; h += 1.5)
	{
		const Light l = light_at(Path{}, m, h, 1.0, 1.0, true);
		double az, el;
		az_el(l.toward, az, el);
		std::printf("%5.2f h: %s %7.1f %5.1f intensity %.2f shadow %.2f\n", h, l.moon ? "moon" : "sun ", az, el, l.intensity, l.visible);
	}
	{
		// 13:30 is between noon (180) and 15:05 (-134.9): the short way round, through 202
		double t[3], g, az, el;
		toward_marks(m, 0, 13.5, t, g);
		az_el(t, az, el);
		expect(std::fabs(std::remainder(az - (180 + 45.1 * 1.5 / 3.05), 360.0)) < 0.1, "the azimuth turns the short way");
		// 22:30 and 25:30 (= 1:30) both lie in the wrap from 21:00 to 0:00 and on to 3:00
		const Light a = light_at(Path{}, m, 22.5, 1.0, 1.0, true), b = light_at(Path{}, m, 25.5, 1.0, 1.0, true);
		expect(a.moon && b.moon, "the night is the moon's");
		// 20:20: between 19:41 (light 1) and 21:00 (light 0): a fading shadow
		const Light c = light_at(Path{}, m, 20.33, 1.0, 1.0, true);
		expect(!c.moon && c.visible > 0.3 && c.visible < 0.7, "the evening fades her shadow");
	}
	{
		// a low sun colours the sky's light too: her engine's own fill is white and took half the warmth out of a sunrise
		const Light low = light_at(Path{}, m, 5.0, 1.0, 1.0, true); // 14 degrees up
		std::printf("sunrise: %.2f with a white sky, %.2f with its own; in the shade %.2f and %.2f\n", warmth(low, false), warmth(low, true), warmth(low, false, 0.1), warmth(low, true, 0.1));
		expect(warmth(low, false) < 1.3 && warmth(low, true) > 1.42 && warmth(low, true, 0.1) > 1.2, "a sunrise is warm on her, in the sun and in the shade");
		const double lum = 0.2126 * low.sky[0] + 0.7152 * low.sky[1] + 0.0722 * low.sky[2];
		expect(low.sky_low && std::fabs(lum - 1.0) < 1e-4, "it changes her colour, not how bright she is");
		expect(!light_at(Path{}, m, 12.0, 1.0, 1.0, true).sky_low && !light_at(Path{}, m, 23.0, 1.0, 1.0, true).sky_low, "noon and night stay as they were");
		expect(warmth(light_at(Path{}, m, 5.0, 0.1, 1.0, true), true) < 1.12, "in rain or fog the sunrise is not orange");
		// over the day it comes and goes with no step (a minute of the game's clock apart)
		double was[3] = { 1, 1, 1 }, step = 0;
		for (double h = 0; h < 24; h += 1.0 / 60)
		{
			const Light l = light_at(Path{}, m, h, 1.0, 1.0, true);
			for (int i = 0; i < 3; ++i)
				step = std::max(step, std::fabs(l.sky[i] - was[i])), was[i] = l.sky[i];
		}
		expect(step < 0.02, "the sky's colour never steps");
	}
	{
		// a roof over her takes the warm sky away, but a beam passed under does not blink it
		OpenSky s;
		expect(!s.open(), "not asked: no sky");
		expect(!s.say(0, 0.0) && s.say(0, 5.0) == false, "in a house from the start: none");
		s.forget();
		expect(s.say(1, 10.0), "the open sky counts at once");
		expect(s.say(0, 10.25) && s.say(0, 10.5) && s.say(1, 10.75) && s.open(), "a beam for half a second changes nothing");
		expect(s.say(0, 11.0) && s.say(0, 11.5) && !s.say(0, 11.75), "a roof that stays takes it away");
		expect(!s.say(1, 12.0) && !s.say(0, 12.25) && !s.say(1, 12.5) && !s.say(1, 13.0) && s.say(1, 13.25), "back outside, once it holds");
		expect(!s.say(-1, 14.0) && !s.open(), "no answer: no sky");
	}
	{
		// Cyberpunk's own path (latitude 35, summer, the high sun turned south) meets its sun's disc as seen over the day
		const Path city{ 35, 23.44, 0, 12, 10.4 };
		const double disc[][3] = { { 8.533, 92.5, 43.9 }, { 9.0, 98.54, 49.31 }, { 10.0, 116.52, 59.33 }, { 11.0, 144.03, 66.47 }, { 12.0, -179.71, 68.75 }, { 13.0, -143.82, 66.12 }, { 14.0, -116.64, 59.09 }, { 15.0, -98.36, 49.18 }, { 17.033, -77.7, 24.7 } };
		for (auto &q : disc)
		{
			double t[3], az, el;
			toward(city, q[0], t);
			az_el(t, az, el);
			expect(std::fabs(std::remainder(az - q[1], 360.0)) * std::cos(q[2] * PI / 180.0) < 0.5 && std::fabs(el - q[2]) < 0.5, "Night City's sun is where it was seen");
		}
	}
	{
		// a shade's edge crosses her: the answer goes from none to all in steps of a ray, and a jump starts anew
		const double low[3] = { 0.94, 0.0, 0.34 }, noon[3] = { 0.0, 0.0, 1.0 };
		Reach r;
		expect(r.part() < 0 && !r.full(), "no ray asked: unknown");
		auto turn = [&](const double toward[3], double shade_below) {
			for (int i = 0; i < Reach::kRays; ++i)
			{
				double from[3];
				r.next_from(toward, from);
				expect(from[2] > 0.0 && from[2] < 1.6 && std::fabs(from[0] * toward[0] + from[1] * toward[1]) < 1e-9, "a ray starts on her body, across the light");
				r.say(from[2] > shade_below);
			}
			return r.part();
		};
		expect(turn(low, 9.0) == 0.0 && r.full(), "all in the shade");
		const double half = turn(low, 0.8);
		expect(half > 0.3 && half < 0.7, "her upper half in the sun is a part");
		expect(turn(noon, 0.0) == 1.0, "all in the sun, a light straight overhead too");
		r.forget();
		expect(r.part() < 0 && !r.full(), "somewhere else: unknown again");
	}
	expect(parse_marks("12:180").empty(), "a mark needs three numbers");
	expect(parse_marks("12:180:40").empty(), "one mark is not a path");
	expect(parse_marks("garbage").empty(), "garbage is refused");
	expect(parse_marks("6:90:10, 18:-90:10").size() == 2, "commas between marks");
	{
		// the astronomical path: the old body (before the marks), for Cyberpunk's 42/24
		const Path p{ 42, 24, 0, 12 };
		for (double h = 5; h <= 21; h += 2)
		{
			const Light l = light_at(p, h, 0.9, -1.0, true);
			double t[3];
			toward(p, h, t);
			bool same = true;
			for (int i = 0; i < 3; ++i)
				same = same && std::fabs((l.moon ? -l.toward[i] : l.toward[i]) - t[i]) < 1e-12;
			const double up = t[2];
			float iold, vold;
			if (up < 0)
				iold = static_cast<float>(0.25 * 0.9), vold = 0.9f;
			else
			{
				const double rise = std::clamp(up / 0.1, 0.0, 1.0);
				iold = static_cast<float>(std::max(0.05, 0.9) * (0.35 + 0.65 * rise)), vold = 0.9f;
			}
			expect(same && std::fabs(l.intensity - iold) < 1e-6 && std::fabs(l.visible - vold) < 1e-6, "the path answers as before");
		}
	}
	std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails ? 1 : 0;
}
