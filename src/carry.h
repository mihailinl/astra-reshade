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
		uint64_t flight = 0;          // the unbroken fast run it is part of (Track), 0: none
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
		if (then.flight != 0 && then.flight == now.flight)
			return true; // every step between the two was judged as it came
		double d2 = 0;
		for (int i = 0; i < 3; ++i)
			d2 += (now.feet[i] - then.feet[i]) * (now.feet[i] - then.feet[i]);
		const double dt = std::clamp(double(std::abs(now.at_ms - then.at_ms)) * 1e-3, kLeastS, 0.25);
		const double most = stride + 2.0 * double(std::max(then.speed, now.speed)) * dt;
		return d2 <= most * most;
	}

	/// Follows her from camera to camera and knows a hitch of the game from a teleport. In a hitch the time passes and she
	/// hardly moves, and the frame AFTER it brings the whole way (a dive, Astroneer: 5.6 m in 123 ms, then 76 m in 22 ms):
	/// that one step, by itself, is no speed anybody has. So the time a hitch swallowed is owed to the steps after it, and
	/// how fast she goes is MEASURED off her steps: the speed a provider gives may be another thing's.
	/// Only a fast run is followed so (kFastMps): at a walk's pace a jump is a teleport, hitch or no hitch.
	class Track
	{
	public:
		/// The next camera's `s`, in the order they are sent.
		void next(Seen &s)
		{
			if (!known_ || s.epoch != last_.epoch)
			{
				// (new coordinates: how far she went in that very frame is not told, the run itself goes on)
				if (!known_ || !fast())
					stop();
				s.flight = flight_;
				last_ = s;
				known_ = true;
				return;
			}
			double d2 = 0;
			for (int i = 0; i < 3; ++i)
				d2 += (s.feet[i] - last_.feet[i]) * (s.feet[i] - last_.feet[i]);
			const double d = std::sqrt(d2), dt = std::max(double(s.at_ms - last_.at_ms) * 1e-3, 0.0);
			const double v = mean();
			if (!(fast() && d <= 2.0 * v * (std::max(dt, kLeastS) + owed_)) && !went(last_, s, 3.0))
			{
				stop();
				last_ = s;
				return;
			}
			// the time this step really stands for: less than passed in a hitch, more in the frame that makes up for it
			double stands = dt;
			if (fast())
			{
				const double needs = d / v;
				if (dt >= kHitchS && needs < 0.5 * dt)
				{
					const double lost = std::min(dt - needs, kOwedMostS - owed_);
					owed_ += lost;
					stands -= lost;
				}
				else
				{
					const double back = std::clamp(needs - dt, 0.0, owed_);
					stands += back;
					owed_ = std::max(owed_ - std::max(back, dt), 0.0); // (and what nothing makes up for runs out)
				}
			}
			const double keep = std::exp(-stands / kOverS);
			way_ = way_ * keep + d;
			time_ = time_ * keep + stands;
			if (!fast())
				flight_ = 0, owed_ = 0;
			else if (flight_ == 0)
				flight_ = ++flights_;
			s.flight = flight_;
			last_ = s;
		}
		double mean() const { return time_ > 0.0 ? way_ / time_ : 0.0; }

	private:
		static constexpr double kFastMps = 25.0, kHitchS = 0.06, kOwedMostS = 0.6, kOverS = 0.3;
		// (a tenth of a second of it at the least: two cameras that arrive together are no speed)
		bool fast() const { return time_ >= 0.1 && mean() >= kFastMps; }
		void stop() { way_ = time_ = owed_ = 0, flight_ = 0; }

		Seen last_;
		bool known_ = false;
		double way_ = 0, time_ = 0, owed_ = 0;
		uint64_t flight_ = 0, flights_ = 0;
	};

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

	constexpr double kFlownMostS = 0.1;
	constexpr double kClocksApartS = 0.05;

	/// How long the world went on between two cameras (seconds; `at`: when each arrived, `game`: the game's own clock at
	/// each, NaN: not told). By the game's clock where it gives one: a camera shows the world after the LAST step, and the
	/// time between two arrivals is already the next one's - after a long frame the two differ by milliseconds, a hand's
	/// breadth for a star beside a falling capsule. Clocks too far apart (a new world, a hitch the game cut short): arrivals.
	inline double between(double at_then, double at_now, double game_then, double game_now)
	{
		const double arrived = at_now - at_then, game = game_now - game_then;
		return std::abs(game - arrived) <= kClocksApartS ? game : arrived; // (a NaN is not)
	}

	/// The same for a picture she is a STAR in: her body is hidden and goes its own way, so the picture goes with the star,
	/// at the star's own speed. `at` (absolute) and `vel` (m/s) are the star's in the picture, in the coordinates of `then`;
	/// `age_s` is from the picture's camera to the presented one (below 0: the picture is the newer of the two).
	inline Carry flown(const Seen &then, const Seen &now, const double at[3], const float vel[3], double age_s)
	{
		// (new coordinates: renamed as her feet are)
		const Carry renamed = then.epoch == now.epoch ? Carry{} : since(then, now);
		Carry c = renamed;
		std::copy(at, at + 3, c.from);
		renamed.point(at, c.to);
		float v[3];
		renamed.dir(vel, v);
		const double age = std::clamp(age_s, -kFlownMostS, kFlownMostS);
		for (int i = 0; i < 3; ++i)
			c.to[i] += double(v[i]) * age;
		return c;
	}

	/// What of her moves on the screen while she is a star: the star, at the place `flown` shows it, and not her hidden body
	/// (which stands, or is put elsewhere). `now`: where she is in the presented frame.
	inline Seen star_seen(const Seen &now, const Carry &flown, const float vel[3])
	{
		Seen s = now;
		std::copy(flown.to, flown.to + 3, s.feet);
		s.speed = std::sqrt(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
		s.flight = 0;
		return s;
	}
}
