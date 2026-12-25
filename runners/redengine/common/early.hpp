// The Witcher 3's script hands over the last frame's camera, Geralt and clock at the start of a frame. Now and then a
// frame is drawn before the next one's tick: the record is then the one already used, she and her star stand a frame
// back, and the next frame skips one (2.4 % of the frames, measured). So the script writes the same record at the end of
// its own frame as well, under the number its tick will have, and it is taken when the tick's own is late.
#pragma once

#include <algorithm>
#include <cmath>

namespace astra::early
{
	constexpr int kNumber = 4, kView = 5, kViewLen = 23, kClock = 61, kNumberEnd = 95; // the tick's record
	constexpr int kAhead = 96, kAheadClock = 120, kAheadEnd = 121;                     // [97..119]: the view ahead of it

	inline float next(float n)
	{
		return n >= 1000000.0f ? 1.0f : n + 1.0f;
	}

	struct Early
	{
		unsigned taken = 0, compared = 0;
		double sum[4] = {}; // the record ahead against the tick's own: camera (m), its aim, Geralt (m), clock (s)
		float worst[4] = {};

		double mean(int i) const
		{
			return compared ? sum[i] / compared : 0.0;
		}

		/// s: the whole block, its tick's record whole; used: the number of the record the last frame was drawn by; draws: this is
		/// asked for a picture the game draws, not for a generated one (it is asked for both). Puts
		/// the record ahead in the tick's place when the tick's own is used already. True: it did.
		bool pick(float *s, float used, bool draws)
		{
			if (s[kNumber] == next(used))
				row = 0; // in step: a tick for every frame
			if (!(s[kAhead] > 0.0f) || s[kAhead] != s[kAheadEnd])
				return false;
			if (s[kAhead] == s[kNumber])
				compare(s);
			if (s[kAhead] != next(s[kNumber]) || (used != s[kNumber] && used != s[kAhead]))
				return false;
			if (used != s[kAhead])
			{
				// a frame drawn without a tick at all (a load, a pause) looks the same, and she would stay a frame ahead of
				// the picture for good: ticks are not late more than twice in a row, so the third time the tick's own again
				if (!draws || row >= 2)
					return false;
				++row;
				++taken;
			}
			std::copy(s + kAhead + 1, s + kAhead + 1 + kViewLen, s + kView);
			s[kClock] = s[kAheadClock];
			s[kNumber] = s[kNumberEnd] = s[kAhead];
			return true;
		}

	private:
		int row = 0; // frames in a row drawn by the record ahead

		static float apart(const float *a, const float *b)
		{
			return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
		}

		void compare(const float *s)
		{
			const float *a = s + kAhead + 1, *v = s + kView;
			const float d[4] = {apart(a, v), apart(a + 3, v + 3), apart(a + 10, v + 10), std::fabs(s[kAheadClock] - s[kClock])};
			for (int i = 0; i < 4; ++i)
				sum[i] += d[i], worst[i] = std::max(worst[i], d[i]);
			++compared;
		}
	};
}
