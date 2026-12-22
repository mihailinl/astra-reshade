#pragma once
// An older picture of her moves along with her: what her picture's camera (and everything read out of that picture) was
// THEN, where it is NOW, from where she was in each. Portable (no ReShade, no Windows): tests/core_tests.cpp runs it.
//
// It is counted from HER, never from the world, so two things do not break it: how fast she goes (a pod's dive: 4-17 m
// between two frames, Astroneer - a fixed limit in metres took every such step for a teleport and drew her where she had
// been), and the provider's coordinates changing in between (astra_provider_rebase: the old numbers mean nothing in the
// new frame, but her feet are her feet in both, and the turn of the axes is known).
#include "provider_core.h"
#include "view.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace carry
{
	/// Where she was when a camera was sent.
	struct Seen
	{
		double feet[3] = {};          // absolute world, in the provider's frame of then
		uint64_t epoch = 0;           // that frame (Avatar::frame_epoch)
		float turn[4] = {0, 0, 0, 1}; // and its turn (Avatar::turn)
		float speed = 0.0f;           // m/s, as the provider gave it
		int64_t at_ms = 0;
	};

	inline Seen seen(const provider::Avatar &a, int64_t at_ms)
	{
		Seen s;
		std::copy(a.pos, a.pos + 3, s.feet);
		s.epoch = a.frame_epoch;
		std::copy(a.turn, a.turn + 4, s.turn);
		s.speed = a.has_vel ? std::max(a.speed, std::sqrt(a.vel[0] * a.vel[0] + a.vel[1] * a.vel[1] + a.vel[2] * a.vel[2])) : a.speed;
		s.at_ms = at_ms;
		return s;
	}

	constexpr double kLeastS = 0.05;

	/// Did she GO from `then` to `now`, in one frame of coordinates - or was she put there (a teleport)? As far as her own
	/// speed takes her in the time between, twice over (a speed is of one moment, a time is in whole milliseconds), and
	/// `stride` metres more. The time is when each ARRIVED here, not the game's: a camera held up on its way comes right
	/// before the next one, a whole step of hers apart (at 400 m/s, 7 m within 4 ms: taken for a teleport, her older picture
	/// jumped aside for a frame). So never less than kLeastS: at a walk that is half a metre, in a dive some metres nobody
	/// is put by.
	inline bool went(const Seen &then, const Seen &now, double stride)
	{
		if (then.epoch != now.epoch)
			return false;
		double d2 = 0;
		for (int i = 0; i < 3; ++i)
			d2 += (now.feet[i] - then.feet[i]) * (now.feet[i] - then.feet[i]);
		const double dt = std::clamp(double(std::abs(now.at_ms - then.at_ms)) * 1e-3, kLeastS, 0.25);
		const double most = stride + 2.0 * double(std::max(then.speed, now.speed)) * dt;
		return d2 <= most * most;
	}

	/// p of then is to + turn(p - from) now. The default leaves everything where it is.
	struct Carry
	{
		double from[3] = {}, to[3] = {};
		float turn[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; // rows

		void dir(const float v[3], float out[3]) const
		{
			const float a[3] = {v[0], v[1], v[2]};
			for (int i = 0; i < 3; ++i)
				out[i] = turn[i][0] * a[0] + turn[i][1] * a[1] + turn[i][2] * a[2];
		}
		void point(const double p[3], double out[3]) const
		{
			const double a[3] = {p[0] - from[0], p[1] - from[1], p[2] - from[2]};
			for (int i = 0; i < 3; ++i)
				out[i] = to[i] + double(turn[i][0]) * a[0] + double(turn[i][1]) * a[1] + double(turn[i][2]) * a[2];
		}
		view::Pose pose(const view::Pose &p) const
		{
			view::Pose out = p;
			point(p.pos, out.pos);
			for (int k = 0; k < 3; ++k)
				dir(p.col[k], out.col[k]);
			return out;
		}
	};

	constexpr double kStrideM = 3.0;

	/// A TELEPORT carries nothing: her picture is of where she was - and of the puff of smoke she vanished in (the
	/// provider's teleport_out) - so it stays there until one of her new place is in. Across a change of coordinates she
	/// is taken as having gone: nobody moves in one, and how far she went in that very frame is not told.
	inline Carry since(const Seen &then, const Seen &now)
	{
		Carry c;
		if (then.epoch == now.epoch && !went(then, now, kStrideM))
			return c;
		std::copy(then.feet, then.feet + 3, c.from);
		std::copy(now.feet, now.feet + 3, c.to);
		if (then.epoch != now.epoch)
		{
			float q[4];
			provider::turn_since(now.turn, then.turn, q);
			const float x = q[0], y = q[1], z = q[2], w = q[3];
			const float r[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
				{2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)}, {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}};
			for (int i = 0; i < 3; ++i)
				std::copy(r[i], r[i] + 3, c.turn[i]);
		}
		return c;
	}
}
