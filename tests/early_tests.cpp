// common/early.hpp (The Witcher 3): ticks and pictures played through on two clocks of their own, the ticks now late and now
// a frame early for the picture. By the newest tick she stands still for a picture and then skips one; by her turn every
// picture is drawn by its own record.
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
	using namespace astra::early;

	/// The script's block: the camera of record n stands at n metres, its clock is n / 50.
	struct Script
	{
		float b[kEnd] = {};
		bool keeps = true;
		void view(int at, float n)
		{
			for (int i = 0; i < kViewLen; ++i)
				b[at + i] = n;
		}
		void tick(int n)
		{
			b[kNumber] = b[kNumberEnd] = float(n), view(kView, float(n)), b[kClock] = float(n) / 50;
		}
		void end(int n) // the end of tick n's frame: record n + 1
		{
			if (!keeps)
				return;
			++n;
			const int at = kKept + n % kSlots * kSlotLen;
			b[at] = b[at + kSlotEnd] = float(n), view(at + 1, float(n)), b[at + kSlotClock] = float(n) / 50;
		}
		void frame(int n)
		{
			tick(n), end(n);
		}
	};

	struct Seen
	{
		int twice = 0, skipped = 0, back = 0, wrong = 0;
		float was = 0;
		void picture(const float *b)
		{
			const float n = b[kNumber];
			twice += n == was, skipped += was > 0 && n > was + 1, back += n < was;
			wrong += b[kView] != n || b[kView + 10] != n || b[kClock] != n / 50 || b[kNumberEnd] != n;
			was = n;
		}
	};
}

int main()
{
	// frame generation: every picture asks once for itself and once for the one made of it. `at`: how far the script is
	for (const bool generated : {false, true})
		for (const bool keeps : {true, false})
		{
			Script s;
			s.keeps = keeps;
			Turn t;
			Seen seen;
			float block[kEnd];
			int at = 0;
			const auto until = [&](int n) { while (at < n) s.frame(++at); };
			for (int n = 1; n < 4000; ++n)
			{
				// as a rule tick n is there; every 7th picture the next one too (now and then for two pictures, now and then
				// two of them), every 40th it is late
				const int k = n % 40, by = n < 3 ? 0 : k == 20 ? -1 : k == 30 ? 2 : k % 7 == 3 || k == 25 ? 1 : 0;
				until(std::max(n + by, 1));
				std::copy(s.b, s.b + kEnd, block);
				t.pick(block, true);
				if (n > 1)
					seen.picture(block);
				if (generated)
				{
					until(n % 3 ? n : n + 1); // the next tick comes before the generated one or after it
					std::copy(s.b, s.b + kEnd, block);
					t.pick(block, false);
					expect(!keeps || block[kNumber] == float(n) || block[kNumber] == float(n + 1), "the generated one: this picture's or the next's");
				}
			}
			expect(seen.wrong == 0, "a record is one record: its number, camera, player and clock");
			expect(seen.back == 0, "never back");
			if (keeps)
				expect(seen.twice == 0 && seen.skipped == 0 && t.missed == 0 && t.moved == 0 && t.held > 500 && t.late > 50, "every picture by its own record");
			else
				expect(seen.twice > 50 && seen.skipped > 50, "a script that keeps none: as before");
			expect(!keeps || (t.compared > 1000 && t.worst[0] == 0.0f && t.worst[3] == 0.0f), "the kept records are the ticks' own");
		}

	// a picture without her pass, a tick without a picture, a pause, a load: soon every picture is by its own record again
	for (const int what : {0, 1, 2, 3})
	{
		Script s;
		Turn t;
		Seen seen;
		float block[kEnd];
		int off = 0, tick = 0;
		for (int n = 1; n < 3000; ++n)
		{
			const bool now = n % 300 == 0;
			s.frame(++tick);
			if (now && what == 0)
				s.frame(++tick); // a picture was drawn without her
			if (now && what == 3)
				tick = tick + 500, s.frame(tick);
			for (int i = 0; i < (now && what == 1 ? 2 : now && what == 2 ? 200 : 1); ++i)
			{
				std::copy(s.b, s.b + kEnd, block);
				t.pick(block, true);
				seen.picture(block);
			}
			off += n > 20 && n % 300 > 20 && block[kNumber] != float(tick);
		}
		expect(off == 0, "in step again within 20 pictures");
		expect(seen.back == 0 && seen.wrong == 0, "...and never back");
		expect(what > 1 || t.moved == 9, "...moved over once each time");
	}

	{
		Script s;
		Turn t;
		float block[kEnd];
		for (int n = 1; n < 40; ++n)
			s.frame(n), std::copy(s.b, s.b + kEnd, block), t.pick(block, true);
		s.frame(40), s.frame(41);
		s.b[kKept + 40 % kSlots * kSlotLen + kSlotEnd] = 7; // half written
		std::copy(s.b, s.b + kEnd, block), t.pick(block, true);
		expect(block[kNumber] == 39 && t.missed == 1, "half written: not taken, the one before it is");
	}
	{
		Script s;
		Turn t;
		float block[kEnd];
		bool ok = true;
		for (int i = 0; i < 40; ++i) // the numbers start over
		{
			const float n = after(float(kNumbers - 20), i);
			s.tick(int(n)), s.end(int(n) == kNumbers ? 0 : int(n));
			std::copy(s.b, s.b + kEnd, block), t.pick(block, true);
			ok &= block[kNumber] == n;
		}
		expect(ok && t.missed == 0 && t.moved == 0, "the numbers start over");
		s.view(kView, 2.5f), s.b[kNumber] = s.b[kNumberEnd] = 20;
		t.pick(s.b, true);
		expect(t.worst[0] > 0.0f, "a kept record that differs from the tick's own is told");
	}

	std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails ? 1 : 0;
}
