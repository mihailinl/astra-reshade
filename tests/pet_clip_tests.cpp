// common/pet_clip.hpp: how far V's hand is aimed at her real head through the clip - never at once, all of it while he
// strokes her, nothing at the clip's ends (there his arm hangs where it hung before).
#include "../runners/redengine/common/pet_clip.hpp"

#include <cmath>
#include <cstdio>

using namespace astra::pet_clip;

static int fails = 0;
static void check(bool ok, const char *what, double v)
{
	if (!ok)
	{
		std::printf("FAILED: %s (%.4f)\n", what, v);
		fails++;
	}
}

int main()
{
	check(aim(0) == 0, "the clip starts at its own place", aim(0));
	check(aim(-0.1) == 0 && aim(kLength) == 0 && aim(kLength + 1) == 0, "and ends there", aim(kLength));
	double fastest = 0;
	for (double t = 0; t <= kLength; t += 0.001)
	{
		fastest = std::fmax(fastest, std::fabs(aim(t + 0.001) - aim(t)) / 0.001);
		if (t >= kIn && t <= kIn + kStroke)
			check(aim(t) == 1, "all of it while he strokes her", t);
	}
	// her head 10 cm off the clip's place moves his hand by this much a second at worst: well under the arm's own speed
	check(fastest * 0.10 < 0.3, "eased", fastest);
	check(touching(kIn + kStroke) && !touching(kLength), "the touch ends as the hand goes back", 0);
	std::printf("pet_clip: %s\n", fails ? "FAILED" : "ok");
	return fails ? 1 : 0;
}
