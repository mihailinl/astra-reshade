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
		expect(a.color[0] < 0.6f * a.color[1] && a.color[1] < a.color[2], "its light wants red, and is not violet");
		expect(light_at(Path{}, m, 22.5, 0.0, 1.0, true).intensity > 0.0f, "a cloudy night is the moon's still");
		expect(light_at(Path{}, m, 22.5, 1.0, 1.0, false).intensity == 0.0f, "a city's night is not");
		// 20:20: between 19:41 (light 1) and 21:00 (light 0): a fading shadow
		const Light c = light_at(Path{}, m, 20.33, 1.0, 1.0, true);
		expect(!c.moon && c.visible > 0.3 && c.visible < 0.7, "the evening fades her shadow");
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
