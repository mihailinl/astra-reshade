// common/early.hpp (The Witcher 3): ticks and frames played through with ticks that come late. Without the record ahead
// a late tick shows a frame twice and the next one skips one; with it every frame is drawn by its own record.
#include "../runners/redengine/common/early.hpp"

#include <cstdio>
#include <initializer_list>

static int fails = 0;
static void expect(bool ok, const char *what)
{
	if (!ok)
		++fails, std::printf("FAIL: %s\n", what);
}

namespace
{
	/// The script's block: the camera of record n stands at n metres, its clock is n / 50.
	struct Script
	{
		float b[128] = {};
		void view(int at, float n)
		{
			for (int i = 0; i < 23; ++i)
				b[at + i] = n;
		}
		void tick(float n)
		{
			b[4] = b[95] = n, view(5, n), b[61] = n / 50;
		}
		void end(float n) // the end of tick n's frame
		{
			b[96] = b[121] = n + 1, view(97, n + 1), b[120] = (n + 1) / 50;
		}
	};
}

int main()
{
	using namespace astra::early;
	for (const bool ahead : {false, true})
	{
		Script s;
		Early e;
		float used = 0, block[128];
		int twice = 0, skipped = 0, wrong = 0;
		for (int n = 1; n < 2000; ++n)
		{
			const bool late = n > 1 && n % 40 < 2; // frame n is drawn before tick n: once, and twice in a row
			if (!late)
				s.tick(float(n));
			std::copy(s.b, s.b + 128, block);
			e.pick(block, used, true);
			twice += block[4] == used, skipped += block[4] > used + 1;
			wrong += block[5] != block[4] || block[15] != block[4] || block[61] != block[4] / 50 || block[4] != block[95];
			used = block[4];
			if (late)
				s.tick(float(n));
			if (ahead)
				s.end(float(n));
		}
		expect(wrong == 0, "a record is one record: its number, camera, player and clock");
		if (ahead)
			expect(twice == 0 && skipped == 0 && e.taken > 50, "every frame by its own record");
		else
			expect(twice > 40 && skipped > 40 && e.taken == 0, "a script without the record ahead: as before");
		expect(!ahead || (e.compared > 1000 && e.worst[0] == 0.0f && e.worst[3] == 0.0f), "the records ahead are the ticks' own");
	}

	// frames drawn without a tick (a load, a pause): soon every frame is by its tick's own record again
	{
		Script s;
		Early e;
		float used = 0, block[128];
		int ahead = 0;
		for (int n = 1; n < 400; ++n)
			for (int drawn = 0; drawn < (n % 100 == 0 ? 6 : 1); ++drawn)
			{
				if (drawn == 0)
					s.tick(float(n));
				s.end(float(n)); // the game is done with the frame before it is drawn
				// asked once more for the picture frame generation makes of it
				for (const bool draws : {true, false})
				{
					std::copy(s.b, s.b + 128, block);
					e.pick(block, used, draws);
					used = block[4];
				}
				ahead += n % 100 > 10 && block[4] != float(n);
			}
		expect(ahead == 0 && e.taken < 20, "no frame stays ahead of its tick");
	}

	Script s;
	Early e;
	s.tick(7), s.end(7);
	float b[128];
	const auto at = [&](float used) { std::copy(s.b, s.b + 128, b); return e.pick(b, used, true); };
	expect(!at(6) && b[4] == 7, "the tick's own record goes first");
	expect(at(7) && b[4] == 8 && b[5] == 8, "used: the one ahead");
	expect(at(8) && b[4] == 8 && e.taken == 1, "still no tick: the same again, never back");
	s.b[121] = 7;
	expect(!at(7) && b[4] == 7, "half written: not taken");
	s.tick(1000000), s.end(1000000), s.b[96] = s.b[121] = 1;
	expect(at(1000000) && b[4] == 1, "the number starts over");
	s.tick(1), s.end(1), s.view(97, 2.5f);
	s.tick(2), at(1);
	expect(e.worst[0] > 0.8f && e.worst[0] < 0.9f, "a record ahead that differs from the tick's own is told");

	std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails ? 1 : 0;
}
