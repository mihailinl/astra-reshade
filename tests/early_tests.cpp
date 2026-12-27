// common/early.hpp (The Witcher 3): ticks and pictures played through on two clocks of their own, the ticks now late and now
// a frame early for the picture. By the newest tick she stands still for a picture and then skips one; by her turn every
// picture is drawn by its own record. And which record that is, by the camera the game tells its upscaler.
#include "../runners/redengine/common/early.hpp"

#include <algorithm>
#include <array>
#include <cmath>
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

namespace
{
	using Mat = std::array<std::array<double, 4>, 4>; // times a column
	Mat mul(const Mat &a, const Mat &b)
	{
		Mat m{};
		for (int i = 0; i < 4; ++i)
			for (int j = 0; j < 4; ++j)
				for (int k = 0; k < 4; ++k)
					m[i][j] += a[i][k] * b[k][j];
		return m;
	}

	constexpr double kTan = 0.66, kAspect = 16.0 / 9, kNear = 0.2;

	/// The game's camera of frame n: it looks round and goes along, never evenly; from `still` on it stands.
	struct Eye
	{
		int still = 1 << 30;
		void axes(int n, double p[3], double r[3], double u[3], double f[3]) const
		{
			const double t = std::min(n, still) / 45.0, yaw = 0.4 * std::sin(t * 2.0) + 0.1 * std::sin(t * 7.0), tilt = -0.2 + 0.1 * std::sin(t * 3.0);
			f[0] = std::cos(tilt) * std::sin(yaw), f[1] = std::cos(tilt) * std::cos(yaw), f[2] = std::sin(tilt);
			r[0] = std::cos(yaw), r[1] = -std::sin(yaw), r[2] = 0;
			u[0] = -std::sin(tilt) * std::sin(yaw), u[1] = -std::sin(tilt) * std::cos(yaw), u[2] = std::cos(tilt);
			p[0] = 990 - 3 * f[0], p[1] = 1742 - 3 * f[1] + std::sin(t), p[2] = 1.2 - 3 * f[2];
		}
		Mat view(int n, bool back) const // the world to the view's right, up, back - or the other way
		{
			double p[3], a[3][3];
			axes(n, p, a[0], a[1], a[2]);
			for (double &x : a[2])
				x = -x;
			Mat m{};
			m[3][3] = 1;
			for (int i = 0; i < 3; ++i)
				for (int j = 0; j < 3; ++j)
				{
						(back ? m[j][i] : m[i][j]) = a[i][j];
						if (!back)
							m[i][3] -= a[i][j] * p[j];
					}
			for (int i = 0; back && i < 3; ++i)
				m[i][3] = p[i];
			return m;
		}
		/// What the game tells its upscaler with the picture of frame n: its clip space to the picture before's.
		void rows(int n, float out[16]) const
		{
			Mat p{}, q{}; // depth 1 at the near plane, 0 far away
			p[0][0] = 1 / (kTan * kAspect), p[1][1] = 1 / kTan, p[2][3] = kNear, p[3][2] = -1;
			q[0][0] = kTan * kAspect, q[1][1] = kTan, q[2][3] = -1, q[3][2] = 1 / kNear;
			const Mat m = mul(mul(p, view(n - 1, false)), mul(view(n, true), q));
			for (int i = 0; i < 16; ++i)
				out[i] = float(m[i / 4][i % 4]);
		}
		/// The end of frame n: its camera under the number the next tick has (as the script writes it).
		void end(Script &s, int n) const
		{
			const int at = kKept + (n + 1) % kSlots * kSlotLen;
			double p[3], r[3], u[3], f[3];
			axes(n, p, r, u, f);
			s.b[at] = s.b[at + kSlotEnd] = float(n + 1), s.b[at + kSlotClock] = float(n + 1) / 50;
			for (int i = 0; i < 3; ++i)
				s.b[at + 1 + i] = float(p[i]), s.b[at + 4 + i] = float(f[i]), s.b[at + 7 + i] = float(u[i]);
		}
	};

	/// Which record a picture is of, told by the game's own camera: picture n is of frame n, whose camera is record n + 1.
	void true_record()
	{
		// ticks: how many frames have ended when picture n asks, beside its own; the last of them may have only begun
		struct Case
		{
			const char *what;
			int (*more)(int n);
			bool tells;
		};
		const Case cases[] = {
			{"with frame generation: a frame ahead of the tick", [](int) { return 0; }, true},
			{"without it, the processor busy: the tick's own", [](int) { return 1; }, true},
			{"without it: now the one, now the other", [](int n) { return n * 7 % 10 < 4 ? 1 : 0; }, true},
			{"it changes on the way", [](int n) { return n / 400 % 2; }, true},
			{"a game that never says it: by the tick, as before", [](int) { return 0; }, false},
		};
		for (const Case &c : cases)
		{
			Eye eye;
			Script s;
			Turn t;
			float block[kEnd], was = 0;
			int at = 0, wrong = 0, back = 0;
			for (int n = 1; n < 3000; ++n)
			{
				for (const int to = n + c.more(n); at < to;)
					s.tick(++at), eye.end(s, at);
				float rows[16];
				eye.rows(n, rows);
				Went went;
				expect(astra::early::went(rows, float(kAspect), float(kTan), float(kNear), went), "a matrix that says it");
				std::copy(s.b, s.b + kEnd, block);
				t.pick(block, true, c.tells ? &went : nullptr);
				wrong += n > 60 && block[kNumber] != float(n + 1);
				back += block[kNumber] < was;
				was = block[kNumber];
				if (n % 3 == 0) // a picture made by frame generation: it counts for nothing
					std::copy(s.b, s.b + kEnd, block), t.pick(block, false);
			}
			if (c.tells ? wrong != 0 : wrong != 2939)
				std::printf("  %s: %d of 2939 pictures by another frame's camera\n", c.what, wrong);
			expect(c.tells ? wrong == 0 : wrong == 2939, c.what);
			expect(back == 0, "never back");
		}

		// the game says it, and then never again (another upscaler chosen): soon as one that never did, picture by picture;
		// and says it again: right again
		for (const int more : {0, 1})
		{
			Eye eye;
			Script s;
			Turn t, never;
			float block[kEnd], other[kEnd];
			int at = 0, wrong = 0, apart = 0;
			const int off = 1000, on = off + Turn::kForget + 1500;
			for (int n = 1; n < on + 1000; ++n)
			{
				while (at < n + more)
					s.tick(++at), eye.end(s, at);
				float rows[16];
				eye.rows(n, rows);
				Went went;
				astra::early::went(rows, float(kAspect), float(kTan), float(kNear), went);
				const bool says = n < off || n >= on;
				std::copy(s.b, s.b + kEnd, block), std::copy(s.b, s.b + kEnd, other);
				t.pick(block, true, says ? &went : nullptr), never.pick(other, true);
				wrong += (n > 60 && n < off + Turn::kForget - 1 || n > on + 60) && block[kNumber] != float(n + 1);
				apart += n > off + Turn::kForget + 40 && n < on && block[kNumber] != other[kNumber];
			}
			expect(wrong == 0, "while it is said, and in a menu after: right");
			expect(apart == 0, "never said again: as before");
		}

		// a menu: the script stands, the pictures go on and say nothing; after it her place is right again within a second of
		// turning, and while the camera stands nothing is moved over
		Eye eye;
		Script s;
		Turn t;
		float block[kEnd];
		int at = 0, shown = 0, wrong = 0;
		for (int round = 0; round < 6; ++round)
		{
			for (int i = 0; i < 300; ++i)
			{
				const int n = ++shown;
				while (at < n + round % 2)
					s.tick(++at), eye.end(s, at);
				float rows[16];
				eye.rows(n, rows);
				Went went;
				astra::early::went(rows, float(kAspect), float(kTan), float(kNear), went);
				std::copy(s.b, s.b + kEnd, block);
				t.pick(block, true, &went);
				wrong += i > 45 && block[kNumber] != float(n + 1);
			}
			for (int i = 0; i < 200; ++i)
				std::copy(s.b, s.b + kEnd, block), t.pick(block, true, nullptr);
			shown = at;
		}
		expect(wrong == 0, "after a menu: right again");

		eye.still = shown;
		const unsigned moved = t.moved, told = t.told;
		for (int i = 0; i < 500; ++i)
		{
			const int n = ++shown;
			while (at < n)
				s.tick(++at), eye.end(s, at);
			float rows[16];
			eye.rows(n, rows);
			Went went;
			astra::early::went(rows, float(kAspect), float(kTan), float(kNear), went);
			std::copy(s.b, s.b + kEnd, block);
			t.pick(block, true, &went);
		}
		expect(t.moved <= moved + 1 && t.told <= told + 4, "a camera that stands says nothing");
	}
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

	true_record();

	std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails ? 1 : 0;
}
