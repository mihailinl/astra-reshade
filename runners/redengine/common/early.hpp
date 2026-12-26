// The Witcher 3's script hands over the last frame's camera, Geralt and clock at the start of a frame. The picture is drawn
// on another thread: now and then a tick is late for it, now and then the next one is there already, and she and her star
// stood a frame back or a frame ahead of the picture, then skipped one or stood still for one. So the script keeps its last
// four records, the newest written at the end of its own frame under the number its tick will have, and every picture the
// game draws takes the record after the last picture's, whichever tick is the newest.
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

	struct Turn
	{
		static constexpr int kWindow = 16, kMost = 12, kFar = 3;

		unsigned pictures = 0, held = 0, late = 0, missed = 0, moved = 0, compared = 0;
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
		void pick(float *s, bool draws)
		{
			const float tick = s[kNumber];
			if (const float *k = kept(s, tick); k && tick != checked)
				checked = tick, compare(k, s);
			if (last <= 0.0f || std::abs(apart(tick, after(last, 1))) > kFar)
			{
				last = after(tick, -1); // the first picture, or the two went apart (a load, a pause): from here again
				seen = 0;
				if (shown <= 0.0f || std::abs(apart(shown, tick)) > 1)
					shown = tick;
			}
			float want = after(last, 1);
			if (draws)
			{
				++pictures;
				lead = apart(tick, want);
				leads[seen++ % kWindow] = lead;
				if (const int by = drift(); by != 0)
					want = after(want, by), ++moved, seen = 0;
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
