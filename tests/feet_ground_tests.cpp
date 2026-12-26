// common/feet_ground.hpp (her feet on the game's ground, the providers' shared half): a foot is asked about in the
// game's world and its ground handed on in glTF; a foot away from her placement gets no ray, ground well above her is
// not hers, the debug step lifts the left foot only, the hand-off keeps its pace and is sent with no ground too, and
// its log line comes once in ten seconds.
#include "../runners/redengine/common/feet_ground.hpp"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace astra::feet;

static int fails = 0;
static void expect(bool ok, const char *what)
{
	if (!ok)
		++fails, std::printf("FAIL: %s\n", what);
}
static bool near(double a, double b)
{
	return std::fabs(a - b) < 1e-9;
}

/// A world for one hand-off: her feet (glTF, as the add-on gives them) and the ground the game finds under each.
struct World
{
	double left[3] = { 10.2, 5.0, -20.0 }; // glTF: the game's (10.2, 20, 5)
	double right[3] = { 9.8, 5.0, -20.0 };
	int known = 3;
	Ground under[2];
	bool found[2] = { true, true };
	std::vector<Game> asked;
	double sent[2][6] = {};
	int sent_mask = -1, sends = 0, said = 0;
};

static int run(World &w, Pace &pace, unsigned long long now, double lift = 0.0, Game her = { 10.0, 20.0, 5.0 }, double size = 1.0)
{
	return hand_off(
		pace, now, her, size, lift,
		[&](double l[3], double r[3]) {
			for (int i = 0; i < 3; ++i)
				l[i] = w.left[i], r[i] = w.right[i];
			return w.known;
		},
		[&](int k, const Game &f, Ground &g) {
			w.asked.push_back(f);
			g = w.under[k];
			return w.found[k];
		},
		[&](const double l[6], const double r[6], int mask) {
			for (int i = 0; i < 6; ++i)
				w.sent[0][i] = l[i], w.sent[1][i] = r[i];
			w.sent_mask = mask, ++w.sends;
		},
		[&](const char *, ...) { ++w.said; });
}

int main()
{
	{
		World w;
		w.under[0] = { { 10.2, 20.0, 5.15 }, { 0.0, 0.6, 0.8 } };
		w.under[1] = { { 9.8, 20.0, 5.0 }, { 0, 0, 1 } };
		Pace pace;
		expect(run(w, pace, 1000) == 3, "both feet on ground");
		expect(w.asked.size() == 2 && near(w.asked[0].x, 10.2) && near(w.asked[0].y, 20.0) && near(w.asked[0].z, 5.0),
			"a foot is asked about in the game's world");
		expect(near(w.sent[0][0], 10.2) && near(w.sent[0][1], 5.15) && near(w.sent[0][2], -20.0),
			"its ground goes on in glTF (x, z, -y)");
		expect(near(w.sent[0][3], 0.0) && near(w.sent[0][4], 0.8) && near(w.sent[0][5], -0.6), "its up too");
		expect(w.said == 1, "the log line on the first ground");
	}
	{
		World w;
		w.left[0] = 11.2; // 1.2 m from her: a picture from before a teleport
		Pace pace;
		expect(run(w, pace, 1000) == 2 && w.asked.size() == 1, "a foot away from her gets no ray");
		World up;
		up.right[1] = 6.5; // 1.5 m above her placement
		Pace pace2;
		expect(run(up, pace2, 1000) == 1, "a foot high above her placement gets no ray");
	}
	{
		World w;
		w.under[0].at = { 10.2, 20.0, 5.65 }; // a railing over her foot
		w.under[1].at = { 9.8, 20.0, 5.55 };  // a step up she can take
		Pace pace;
		expect(run(w, pace, 1000) == 2, "ground more than a step above her is not hers, a step is");
	}
	{
		World w;
		w.under[0].at = { 10.2, 20.0, 5.0 };
		w.under[1].at = { 9.8, 20.0, 5.0 };
		Pace pace;
		run(w, pace, 1000, 0.15);
		expect(near(w.sent[0][1], 5.15) && near(w.sent[1][1], 5.0), "the debug step lifts the left foot only");
	}
	{
		World w;
		w.found[0] = w.found[1] = false;
		Pace pace;
		expect(run(w, pace, 1000) == 0 && w.sends == 1 && w.sent_mask == 0, "no ground is sent too, to drop the old");
		expect(w.said == 0, "no log line without ground");
		World none;
		none.known = 0;
		Pace pace2;
		expect(run(none, pace2, 1000) == 0 && none.asked.empty(), "feet the add-on does not know get no ray");
	}
	{
		World w;
		Pace pace;
		run(w, pace, 1000);
		expect(run(w, pace, 1000 + kEveryMs - 1) == -1 && w.sends == 1, "not before its pace");
		expect(run(w, pace, 1000 + kEveryMs) == 3 && w.sends == 2, "again at its pace");
		expect(w.said == 1, "the log line not at every hand-off");
		run(w, pace, 1000 + kSayEveryMs);
		expect(w.said == 2, "the log line again after ten seconds");
	}
	if (fails)
	{
		std::printf("feet_ground: %d FAILED\n", fails);
		return 1;
	}
	std::printf("feet_ground: all passed\n");
	return 0;
}
