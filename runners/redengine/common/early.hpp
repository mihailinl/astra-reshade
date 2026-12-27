// The Witcher 3's script hands over the last frame's camera, Geralt and clock at the start of a frame. The picture is drawn
// on another thread: now and then a tick is late for it, now and then the next one is there already, and she and her star
// stood a frame back or a frame ahead of the picture, then skipped one or stood still for one. So the script keeps its last
// four records, the newest written at the end of its own frame under the number its tick will have, and every picture the
// game draws takes the record after the last picture's, whichever tick is the newest.
// Which record the first of them is of, the ticks do not say: with frame generation a picture is of the camera its own frame
// made, the record after its tick's, without it now of that one and now of the tick's (2026-12-27: by the tick's she was a
// frame behind every picture, 182 px of 2560 at a fast turn). The game says it: how its camera went from the picture before
// to this one, as it tells its upscaler (astra_provider_camera_moved). The records that went so are the picture's.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace astra::early
{
	constexpr int kNumber = 4, kView = 5, kViewLen = 23, kClock = 61, kNumberEnd = 95; // the tick's record
	// the kept ones, each in the place its number says: [0] the number, [1..23] the view, [24] the clock, [25] the number again
	constexpr int kKept = 96, kSlots = 4, kSlotLen = 26, kSlotClock = 24, kSlotEnd = 25, kEnd = kKept + kSlots * kSlotLen;
	constexpr int kNumbers = 1000000; // they start over at 1

	/// How many numbers a is after b (negative: before), over the end as well.
	inline int apart(float a, float b)
	{
		const int d = int(a) - int(b);
		return d > kNumbers / 2 ? d - kNumbers : d < -kNumbers / 2 ? d + kNumbers : d;
	}

	inline float after(float n, int by)
	{
		const int m = int(n) + by;
		return float(m > kNumbers ? m - kNumbers : m < 1 ? m + kNumbers : m);
	}

	/// How the camera went from the picture before to this one, in the axes it had there: where this picture's middle is in
	/// that one (right and up, tangents), and its step (right, up, forward, metres).
	struct Went
	{
		float look[2] = {}, step[3] = {};

		/// The error of drawing her by the one in place of the other: tangents, she being kHerM off.
		float apart(const Went &o) const
		{
			constexpr float kHerM = 3.0f;
			float sum = 0;
			for (int i = 0; i < 2; ++i)
				sum += (look[i] - o.look[i]) * (look[i] - o.look[i]);
			for (int i = 0; i < 3; ++i)
				sum += (step[i] - o.step[i]) * (step[i] - o.step[i]) / (kHerM * kHerM);
			return std::sqrt(sum);
		}
	};

	/// From the game's matrix (astra_provider_camera_moved; its depth 1 at the near plane, 0 at the far): the far depth's
	/// column is where the middle went, the near one's the step, by the near plane.
	inline bool went(const float rows[16], float aspect, float tan_half_v, float near_m, Went &out)
	{
		if (!(std::fabs(rows[15]) > 1e-4f))
			return false;
		const float x = tan_half_v * aspect, y = tan_half_v;
		out = {{rows[3] / rows[15] * x, rows[7] / rows[15] * y}, {rows[2] * x * near_m, rows[6] * y * near_m, rows[14] * near_m}};
		return std::isfinite(out.look[0] + out.look[1] + out.step[0] + out.step[1] + out.step[2]);
	}

	struct Turn
	{
		static constexpr int kWindow = 16, kMost = 12, kFar = 3;
		static constexpr int kAgree = 3;                          // so many pictures in a row have to say it
		static constexpr int kForget = 3000;                      // pictures the game's camera may be unknown (a menu)
		static constexpr float kSame = 0.0005f, kOther = 0.0015f; // tangents: about half a pixel of 1440 lines, and two

		unsigned pictures = 0, held = 0, late = 0, missed = 0, moved = 0, compared = 0, told = 0;
		int lead = 0; // the newest tick against the last picture's record: 0 as a rule
		double sum[4] = {}; // a kept record against its tick's own: camera (m), its aim, Geralt (m), clock (s)
		float worst[4] = {};

		double mean(int i) const
		{
			return compared ? sum[i] / compared : 0.0;
		}

		/// s: the whole block, its tick's record whole; draws: this is asked for a picture the game draws, not for one that
		/// frame generation makes of it (it is asked for both; those do not count). Puts the record that is this picture's
		/// turn in the tick's place. A script that keeps none, a load, a pause: the tick's own, or the nearest there is.
		/// camera: how the game's went to this picture, NULL when that is not known. Never known, or not any more (an older
		/// add-on, a game without Streamline's upscaler): the ticks alone are gone by.
		void pick(float *s, bool draws, const Went *camera = nullptr)
		{
			if (draws)
				unknown = camera ? 0 : std::min(unknown + 1, kForget);
			const bool tells = unknown < kForget;
			const float tick = s[kNumber];
			if (const float *k = kept(s, tick); k && tick != checked)
				checked = tick, compare(k, s);
			float newest = tick; // no picture is of a later one than this
			for (int i = 1; tells && i < kSlots; ++i)
				if (kept(s, after(tick, i)))
					newest = after(tick, i);
			if (last <= 0.0f || std::abs(apart(newest, after(last, 1))) > kFar)
			{
				last = after(newest, -1); // the first picture, or the two went apart (a load, a pause): from here again
				seen = agree = 0;
				if (shown <= 0.0f || std::abs(apart(shown, newest)) > 1)
					shown = newest;
			}
			float want = after(last, 1);
			if (draws)
			{
				++pictures;
				lead = apart(newest, want);
				leads[seen++ % kWindow] = lead;
				if (const int by = !tells ? drift() : camera ? off(s, want, *camera) : 0; by != 0)
					want = after(want, by), ++moved, seen = 0;
				ahead = lead < 0 ? ahead + 1 : 0;
				if (tells && ahead >= kAgree) // pictures went on without ticks (a pause, a script that is late): not ahead of them
					want = newest, ahead = agree = 0;
				if (apart(shown, want) > 0 && apart(shown, want) <= kFar)
					want = shown; // never back
				held += lead > 0, late += lead < 0;
				last = want;
			}
			// the one wanted; else the nearest before it; else the nearest after it
			const float *best = nullptr;
			float at = tick;
			for (int i = 0; i < kSlots; ++i)
			{
				const float *k = s + kKept + i * kSlotLen;
				if (whole(k) && nearer(apart(k[0], want), apart(at, want)))
					best = k, at = k[0];
			}
			if (draws)
				missed += at != want, shown = at;
			if (!best)
				return;
			std::copy(best + 1, best + 1 + kViewLen, s + kView);
			s[kClock] = best[kSlotClock];
			s[kNumber] = s[kNumberEnd] = at;
		}

	private:
		float last = 0.0f, shown = 0.0f; // the record the last picture was owed, and got
		float checked = 0.0f;
		int leads[kWindow] = {}, seen = 0;
		int says = 0, agree = 0, ahead = 0, unknown = kForget;

		static bool whole(const float *k)
		{
			return k[0] > 0.0f && k[0] == k[kSlotEnd];
		}

		static const float *kept(const float *s, float n)
		{
			const float *k = s + kKept + (int(n) % kSlots) * kSlotLen;
			return whole(k) && k[0] == n ? k : nullptr;
		}

		static bool nearer(int a, int b)
		{
			return a <= 0 ? b > 0 || a > b : b > 0 && a < b;
		}

		/// How the camera went from record n - 1 to record n; false: they are not both kept.
		static bool between(const float *s, float n, Went &out)
		{
			const float *b = kept(s, n), *a = kept(s, after(n, -1));
			if (!a || !b)
				return false;
			++a, ++b; // the place, forward, up
			const float *f = a + 3, *u = a + 6;
			const float r[3] = {f[1] * u[2] - f[2] * u[1], f[2] * u[0] - f[0] * u[2], f[0] * u[1] - f[1] * u[0]};
			const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
			const auto dot = [](const float *x, const float *y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
			const float on = dot(b + 3, f);
			if (!(on > 0.1f))
				return false; // half round in one frame: a cut
			out = {{dot(b + 3, r) / on, dot(b + 3, u) / on}, {dot(d, r), dot(d, u), dot(d, f)}};
			return true;
		}

		/// By how many records the picture is off the one wanted, once kAgree pictures in a row said the same. A camera that
		/// stands, or goes on evenly, tells no record from the next: such a picture says nothing.
		int off(const float *s, float want, const Went &camera)
		{
			float best = 1e9f, second = 1e9f;
			int by = 0;
			for (int k = 1 - kSlots; k < kSlots; ++k)
			{
				Went w;
				if (!between(s, after(want, k), w))
					continue;
				const float e = camera.apart(w);
				if (e < best)
					second = best, best = e, by = k;
				else
					second = std::min(second, e);
			}
			if (best > kSame || second < kOther || second > 1e8f)
				return 0;
			++told;
			agree = by == 0 ? 0 : by == says ? agree + 1 : 1;
			says = by;
			if (agree < kAgree)
				return 0;
			agree = 0;
			return by;
		}

		/// The newest tick is off the pictures' turn in most of the last ones, to one side: a picture without her pass, a
		/// tick without a picture. By how much to move over.
		int drift() const
		{
			if (seen < kMost)
				return 0;
			int v[kWindow];
			const int n = std::min(seen, kWindow);
			std::copy(leads, leads + n, v);
			std::sort(v, v + n);
			if (v[n - kMost] > 0) // at least kMost of them are ahead
				return v[n / 2];
			return v[kMost - 1] < 0 ? v[n / 2] : 0;
		}

		static float metres(const float *a, const float *b)
		{
			return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
		}

		void compare(const float *k, const float *s)
		{
			const float *a = k + 1, *v = s + kView;
			const float d[4] = {metres(a, v), metres(a + 3, v + 3), metres(a + 10, v + 10), std::fabs(k[kSlotClock] - s[kClock])};
			for (int i = 0; i < 4; ++i)
				sum[i] += d[i], worst[i] = std::max(worst[i], d[i]);
			++compared;
		}
	};
}
