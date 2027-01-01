// rest_places.hpp - where she rests (rest.hpp): open floor with room for her legs, room to lie, a flat wall, the place
// before his lens. The searches are AstraUE's (find_floor, find_wall, find_lens). They ask the game about straight lines
// only, and may wait for the answers: Cyberpunk casts them at once, The Witcher 3's script a few a frame.
#pragma once

#include "follow.hpp"

#include <vector>

namespace astra::rest
{
constexpr double WALL_BACK = 0.36;   // m: her feet from the wall - her set's wall poses have her back this far behind them
constexpr double WALL_WITHIN = 9.0;  // m: a wall this near her is one to rest at...
constexpr double WALL_FLAT = 0.06;   // m: ...no less flat than this over her back (a shelf, a railing, a trunk are none)
constexpr double LIE_ROOM = 0.75;    // m to each side of her feet
constexpr int FLOOR_LOOKS = 16;      // spots near him in his picture looked at for one with room to sit...
constexpr int FLOOR_SPOTS = 120;     // ...of so many tried at most
constexpr int WALL_LOOKS = 12;
constexpr size_t RAYS_MOST = 1500;   // in one search
constexpr double BODY = 0.12;        // m: half as wide as her legs together
constexpr double EDGE = 0.4;         // m: open floor goes on this far round her
constexpr double PAST_HIM = 1.0;     // m: on her way to his lens she passes him no nearer than this...
constexpr double ROUND_HIM = 1.2;    // ...else by here, to the side of him she is on
constexpr double CHEST = 0.6;        // m over her ground, as she sits: seen from his eye
constexpr double WAY_LEVEL = 0.5;    // m: her way's floor keeps this near the straight line to its end (a hole, a pit)

/// A straight line to ask the game about.
struct Ray
{
	enum What
	{
		Floor, // what she can stand on, from above
		Body,  // anything solid in her way, a parked car too
		Wall,  // what stands for good
	} what = Body;
	double ax = 0, ay = 0, az = 0, bx = 0, by = 0, bz = 0;
};
/// The first thing it meets.
struct Hit
{
	bool hit = false;
	double x = 0, y = 0, z = 0;
};

/// One search, run again from its beginning with every answer it has so far, until none is missing.
class Search
{
public:
	/// `s`, `p`: as she stands now; `what`: Camera, or any rest; `only`: that rest alone (debug).
	void begin(const follow::Her &s, const follow::Player &p, Kind what, Kind only)
	{
		her_ = s, him_ = p, what_ = what, only_ = only;
		known_.clear(), asked_.clear();
	}
	/// The lines it waits for; answered all together, in order.
	const std::vector<Ray> &asked() const { return asked_; }
	void answer(const Hit *h, size_t n)
	{
		known_.insert(known_.end(), h, h + n);
		asked_.erase(asked_.begin(), asked_.begin() + static_cast<std::ptrdiff_t>(std::min(n, asked_.size())));
	}
	/// True: over, `found` says whether there is a place. False: it waits for asked().
	bool run(bool &found, Place &place)
	{
		if (!asked_.empty())
			return false;
		s_ = her_, at_ = 0;
		const Reply r = known_.size() > RAYS_MOST ? No : look(place);
		found = r == Yes;
		return r != Wait;
	}
	double from_x() const { return her_.x; }
	double from_y() const { return her_.y; }
	size_t cast() const { return known_.size(); }

private:
	enum Reply
	{
		No,
		Yes,
		Wait,
	};

	bool ask(const Ray *r, int n, Hit *h)
	{
		if (at_ + static_cast<size_t>(n) > known_.size())
		{
			asked_.assign(r, r + n);
			return false;
		}
		for (int i = 0; i < n; ++i)
			h[i] = known_[at_++];
		return true;
	}
	double big() const { return std::max(1.0, him_.her_scale); }
	static Ray level(Ray::What w, double x, double y, double tox, double toy, double z) { return { w, x, y, z, tox, toy, z }; }
	static Ray down(double x, double y, double z, double reach) { return { Ray::Floor, x, y, z + reach, x, y, z - reach }; }

	/// The floor's height at (x, y), near z.
	Reply floor_at(double x, double y, double z, double reach, double &out)
	{
		const Ray r = down(x, y, z, reach);
		Hit h;
		if (!ask(&r, 1, &h))
			return Wait;
		out = h.z;
		return h.hit ? Yes : No;
	}

	/// The straight way from where she stands: nothing in it, and a floor all along it.
	Reply way(double x, double y, double z) { return way(s_.x, s_.y, s_.z, x, y, z); }
	Reply way(double from_x, double from_y, double from_z, double x, double y, double z)
	{
		const double dx = x - from_x, dy = y - from_y, d = std::hypot(dx, dy);
		if (d < 0.05)
			return Yes;
		const double sx = -dy / d * BODY, sy = dx / d * BODY;
		Ray r[4 + 12];
		Hit h[4 + 12];
		int n = 0;
		for (double up : { 0.5, 1.2 })
			for (double side : { -1.0, 1.0 })
				r[n++] = { Ray::Body, from_x + sx * side, from_y + sy * side, from_z + up, x + sx * side, y + sy * side, z + up };
		const int steps = std::min(12, static_cast<int>(d));
		for (int i = 1; i <= steps; ++i)
		{
			const double k = i / (steps + 1.0);
			r[n++] = down(from_x + dx * k, from_y + dy * k, from_z + (z - from_z) * k, WAY_LEVEL);
		}
		if (!ask(r, n, h))
			return Wait;
		for (int i = 0; i < n; ++i)
			if (h[i].hit != (i >= 4))
				return No;
		return Yes;
	}

	/// He is not on her way there, nor she nearer him on it than her personal space.
	bool clear_of_him(double x, double y) const
	{
		const double sx = x - s_.x, sy = y - s_.y;
		const double u = std::clamp(((him_.x - s_.x) * sx + (him_.y - s_.y) * sy) / std::max(sx * sx + sy * sy, 1e-6), 0.0, 1.0);
		return std::hypot(s_.x + sx * u - him_.x, s_.y + sy * u - him_.y) >=
			std::min(std::hypot(s_.x - him_.x, s_.y - him_.y), him_.keep + follow::STROLL_CLEAR) - 0.05;
	}

	/// Room to sit at (x, y, z), facing yaw: the floor goes on under her legs and to her sides, about as high (not a box's
	/// lid, not a kerb's edge), and nothing stands where her legs and her elbows go.
	Reply sit_room(double x, double y, double z, double yaw)
	{
		static const double kUnder[][2] = { { 0, -0.3 }, { 0, 0.3 }, { 0.4, -0.3 }, { 0.4, 0 }, { 0.4, 0.3 }, { 0.75, 0 } };
		const double k = big(), fx = std::cos(yaw * follow::PI / 180), fy = std::sin(yaw * follow::PI / 180);
		Ray r[8];
		Hit h[8];
		int n = 0;
		for (const auto &o : kUnder)
			r[n++] = down(x + (fx * o[0] - fy * o[1]) * k, y + (fy * o[0] + fx * o[1]) * k, z, 0.6 * k);
		if (!ask(r, n, h))
			return Wait;
		for (int i = 0; i < n; ++i)
			if (!h[i].hit || std::fabs(h[i].z - z) > 0.04 * k + 0.2 * std::hypot(kUnder[i][0], kUnder[i][1]) * k)
				return No;
		n = 0;
		for (double up : { 0.40, 0.72 })
		{
			for (double side : { -1.0, 1.0 })
			{
				const double ox = -fy * BODY * side * k, oy = fx * BODY * side * k, legs = (0.6 + BODY) * k, elbow = (0.25 + BODY) * k;
				r[n++] = level(Ray::Body, x + ox, y + oy, x + ox + fx * legs, y + oy + fy * legs, z + up * k);
				r[n++] = level(Ray::Body, x, y, x - fy * side * elbow, y + fx * side * elbow, z + up * k);
			}
		}
		if (!ask(r, n, h))
			return Wait;
		for (int i = 0; i < n; ++i)
			if (h[i].hit)
				return No;
		return Yes;
	}

	/// No drop within a step of (x, y): she would sit with her back to it.
	Reply no_edge(double x, double y, double z)
	{
		const double k = big() * EDGE;
		const Ray r[] = { down(x + k, y, z, 0.6 * big()), down(x - k, y, z, 0.6 * big()), down(x, y + k, z, 0.6 * big()), down(x, y - k, z, 0.6 * big()) };
		Hit h[4];
		if (!ask(r, 4, h))
			return Wait;
		return h[0].hit && h[1].hit && h[2].hit && h[3].hit ? Yes : No;
	}

	/// Room to lie down, her feet at (x, y, z): she lies across the way she faced, on her back.
	Reply lie_room(double x, double y, double z, double yaw)
	{
		if (const Reply sits = sit_room(x, y, z, yaw); sits != Yes)
			return sits;
		const double k = big(), fx = std::cos(yaw * follow::PI / 180), fy = std::sin(yaw * follow::PI / 180);
		Ray r[8];
		Hit h[8];
		int n = 0;
		for (double side : { -1.0, 1.0 })
		{
			const double dx = -fy * side * k, dy = fx * side * k, wide = 0.15 * k, reach = LIE_ROOM + 0.15;
			for (double half : { 0.5, 1.0 })
				r[n++] = down(x + dx * LIE_ROOM * half, y + dy * LIE_ROOM * half, z, 0.6 * k);
			for (double on : { -1.0, 1.0 })
				r[n++] = level(Ray::Body, x + fx * wide * on, y + fy * wide * on, x + fx * wide * on + dx * reach, y + fy * wide * on + dy * reach, z + 0.3 * k);
		}
		if (!ask(r, n, h))
			return Wait;
		for (int i = 0; i < n; ++i)
			if (r[i].what == Ray::Floor ? !h[i].hit || std::fabs(h[i].z - z) > 0.06 * k : h[i].hit)
				return No;
		return Yes;
	}

	/// Nothing of the scene hides her from him, sitting at (x, y, z).
	Reply shown(double x, double y, double z)
	{
		if (!him_.sees_past_him || !him_.has_eye)
			return Yes;
		const Ray r{ Ray::Body, him_.eye_x, him_.eye_y, him_.eye_z, x, y, z + CHEST * him_.her_scale };
		Hit h;
		if (!ask(&r, 1, &h))
			return Wait;
		return h.hit ? No : Yes;
	}

	/// Open floor to rest on, half turned to him, whichever way there is room: where she stands, else a spot near him she
	/// walks straight to.
	/// Kind::Stand: a spot to stroll to, elsewhere.
	Reply find_floor(Place &out, Kind what)
	{
		const bool lying = what == Kind::Lie;
		const double nearer = std::max(him_.keep * 1.2, 1.0);
		const double side = follow::picture_side(him_);
		const bool stuck = what == Kind::Stand && (!follow::in_picture(him_, s_.x, s_.y) || follow::at_his_lens(s_, him_));
		int looked = 0;
		for (int i = 0; i <= FLOOR_SPOTS && looked <= FLOOR_LOOKS; ++i)
		{
			double x = s_.x, y = s_.y;
			const bool round = stuck && (i > FLOOR_SPOTS / 2 || looked >= FLOOR_LOOKS / 2); // (none in it she can walk straight to)
			const double all = round || him_.has_lens || !him_.has_eye ? 180.0 : side;
			if (i > 0)
			{
				const double a = (him_.view + follow::range(s_, -all, all)) * follow::PI / 180, r = follow::range(s_, nearer, std::max(nearer + 1, him_.roam_radius));
				x = him_.x + std::cos(a) * r, y = him_.y + std::sin(a) * r;
				if (!clear_of_him(x, y) || (!round && !follow::stroll_in_picture(s_, him_, x, y)))
					continue;
			}
			if (!(round ? follow::round_him(s_, him_, x, y) : follow::in_picture(him_, x, y)) || (what == Kind::Stand && std::hypot(x - s_.x, y - s_.y) < 1.5))
				continue;
			++looked;
			double z = 0;
			Reply ok = floor_at(x, y, s_.z, 0.6, z); // (on the ground itself: she stands a little off it on a slope, a rug)
			if (ok == Yes)
				ok = way(x, y, z);
			if (ok == Yes)
				ok = no_edge(x, y, z);
			if (ok == Yes && what != Kind::Stand)
				ok = shown(x, y, z);
			if (ok == Wait)
				return Wait;
			if (ok == No)
				continue;
			const double to_him = std::atan2(him_.y - y, him_.x - x) * 180 / follow::PI;
			if (what == Kind::Stand)
				return out = { x, y, z, to_him, what }, Yes;
			const double turn = follow::range(s_, 25, 55) * (follow::rand01(s_) < 0.5 ? -1 : 1);
			for (double more : { 1.0, -1.0, 2.2, -2.2 })
			{
				const double yaw = to_him + turn * more;
				ok = lying ? lie_room(x, y, z, yaw) : sit_room(x, y, z, yaw);
				if (ok == No)
					continue;
				out = { x, y, z, yaw, lying ? Kind::Lie : Kind::Floor };
				return ok;
			}
		}
		return No;
	}

	/// How far the wall is from (x, y) along (ux, uy), a line felt at `up` over her floor; < 0: none within `len`.
	static double off(const Ray &r, const Hit &h) { return h.hit ? std::hypot(h.x - r.ax, h.y - r.ay) : -1; }
	Ray feel(double x, double y, double ux, double uy, double len, double up) const
	{
		return level(Ray::Wall, x, y, x + ux * len, y + uy * len, s_.z + up * big());
	}

	/// A wall near her: flat across her shoulders, ground of her own height before it, a straight walk to it that keeps out
	/// of his personal space. Any of the first few fit ones, a near one more often. `tall`: she can lean on it standing.
	Reply find_wall(Place &out, bool &tall)
	{
		constexpr int ROUND = 24;
		const double k = big(), stand = 0.8 * k, half = 0.2 * k;
		Ray r[ROUND];
		Hit h[ROUND];
		const double from = follow::range(s_, 0, 2 * follow::PI);
		for (int i = 0; i < ROUND; ++i)
			r[i] = feel(s_.x, s_.y, std::cos(from + i * 2 * follow::PI / ROUND), std::sin(from + i * 2 * follow::PI / ROUND), WALL_WITHIN * k, 0.8);
		if (!ask(r, ROUND, h))
			return Wait;
		struct Seen
		{
			double d, ux, uy, turn;
		};
		std::vector<Seen> seen;
		for (int i = 0; i < ROUND; ++i)
			if (const double d = off(r[i], h[i]); d >= 0)
				seen.push_back({ d, std::cos(from + i * 2 * follow::PI / ROUND), std::sin(from + i * 2 * follow::PI / ROUND),
					-std::log(std::max(follow::rand01(s_), 1e-9)) * (2 + d) });
		std::sort(seen.begin(), seen.end(), [](const Seen &a, const Seen &b) { return a.turn < b.turn; });
		for (size_t i = 0; i < seen.size() && i < WALL_LOOKS; ++i)
		{
			// which way it faces: felt to both sides
			const Seen &w = seen[i];
			const double bx = s_.x + w.ux * (w.d - stand), by = s_.y + w.uy * (w.d - stand);
			const Ray two[] = { feel(bx - w.uy * half, by + w.ux * half, w.ux, w.uy, stand * 2, 0.8),
				feel(bx + w.uy * half, by - w.ux * half, w.ux, w.uy, stand * 2, 0.8) };
			Hit met[9];
			if (!ask(two, 2, met))
				return Wait;
			const double d1 = off(two[0], met[0]), d2 = off(two[1], met[1]);
			if (d1 < 0 || d2 < 0)
				continue;
			const double slope = std::atan2(d2 - d1, 2 * half);
			if (std::fabs(slope) > 50 * follow::PI / 180)
				continue;
			// into the wall, square to it
			const double c = std::cos(slope), sn = std::sin(slope), ix = w.ux * c - w.uy * sn, iy = w.ux * sn + w.uy * c;
			const double wx = bx + w.ux * (d1 + d2) / 2, wy = by + w.uy * (d1 + d2) / 2;
			// (small she stands nearer: it is her own back)
			const double back_off = WALL_BACK * him_.her_scale, x = wx - ix * back_off, y = wy - iy * back_off;
			if (std::hypot(x - him_.x, y - him_.y) > FAR_OFF * him_.wider || !clear_of_him(x, y) || !follow::in_picture(him_, x, y))
				continue;
			Ray back[9];
			int n = 0;
			for (double up : { 0.35, 0.8, 1.25 })
				for (int side = -1; side <= 1; ++side)
					back[n++] = feel(wx - ix * stand - iy * half * side, wy - iy * stand + ix * half * side, ix, iy, stand + 0.4 * k, up);
			if (!ask(back, n, met))
				return Wait;
			bool flat[3] = { true, true, true };
			for (int j = 0; j < n; ++j)
				if (const double d = off(back[j], met[j]); d < 0 || std::fabs(d - stand) > WALL_FLAT * k)
					flat[j / 3] = false;
			if (!flat[0] || !flat[1])
				continue;
			double z = 0;
			Reply ok = floor_at(x, y, s_.z, 0.6 * k, z);
			if (ok == Yes && std::fabs(z - s_.z) > 0.12 * k)
				ok = No;
			const double yaw = std::atan2(-iy, -ix) * 180 / follow::PI;
			if (ok == Yes)
				ok = sit_room(x, y, z, yaw);
			if (ok == Yes)
				ok = way(x, y, z);
			if (ok == Yes)
				ok = shown(x, y, z);
			if (ok == No)
				continue;
			out = { x, y, z, yaw, Kind::Wall }, tall = flat[2];
			return ok;
		}
		return No;
	}

	/// The place before his lens, facing it: ground there, she in its picture, a way there that does not go through him.
	/// Filmed from behind him, she stands between him and the camera, and comes round him: her strolls end before him, in
	/// the picture, and no straight line from there misses him.
	/// As near as there is room: she knocks at the glass, not at the air before it.
	Reply find_lens(Place &out)
	{
		double tried = 0;
		for (double nearest = LENS_OFF; nearest < LENS_FAR + 0.01; nearest += LENS_STEP)
			if (const Reply r = find_lens(out, nearest, tried); r != No)
				return r;
		return No;
	}
	/// `tried`: how far off the last place was that did not do.
	Reply find_lens(Place &out, double nearest, double &tried)
	{
		const double k = him_.her_scale, a = him_.view * follow::PI / 180;
		if (!him_.has_eye)
			return No;
		// how far off is up to the ground THERE, never hers: a camera behind him hangs so near the most she is seen from
		// that her own ground two centimetres lower would refuse every place. The first ground is the farthest such a
		// place may be at, the next ones where each answer puts her.
		double z = him_.z, x = him_.eye_x + std::cos(a) * LENS_FAR * k, y = him_.eye_y + std::sin(a) * LENS_FAR * k;
		Reply ok = floor_at(x, y, him_.z, 0.6, z);
		if (ok == Wait)
			return Wait;
		double away = lens_away(him_.eye_z - z, him_.tilt, k, him_.half_tall, nearest);
		for (int i = 0;; ++i)
		{
			if (!(away > 0) || i == 4) // (on the edge of a step each answer may send her over it)
				return No;
			x = him_.eye_x + std::cos(a) * away, y = him_.eye_y + std::sin(a) * away;
			ok = floor_at(x, y, him_.z, 0.6, z);
			if (ok != Yes)
				return ok;
			const double from_there = lens_away(him_.eye_z - z, him_.tilt, k, him_.half_tall, nearest);
			// level with his feet, not on what stands there; from hers it may be a slope away
			if (std::fabs(z - him_.z) > 0.3 * k || std::fabs(z - s_.z) > 0.6 * k)
				return No;
			if (from_there > 0 && std::fabs(from_there - away) < 0.01 * k)
				break;
			away = from_there;
		}
		if (away < tried + 0.01 * k) // (no farther for all that: the law puts her there)
			return No;
		tried = away;
		out = { x, y, z, him_.view + 180, Kind::Camera };
		if (std::hypot(him_.eye_x - him_.x, him_.eye_y - him_.y) >= 0.5) // (nearer, they are his own eyes)
		{
			const double sx = x - s_.x, sy = y - s_.y, there = std::hypot(x - him_.x, y - him_.y), l = std::hypot(sx, sy);
			if (there < std::max(0.25, 0.25 * k))
				return No;
			const double u = std::clamp(((him_.x - s_.x) * sx + (him_.y - s_.y) * sy) / std::max(l * l, 1e-6), 0.0, 1.0);
			const double past = std::hypot(s_.x + sx * u - him_.x, s_.y + sy * u - him_.y);
			if (l > 1e-3 && past < std::min({ PAST_HIM, there, std::hypot(s_.x - him_.x, s_.y - him_.y) }) - 0.05)
			{
				const double side = (s_.x - him_.x) * -sy + (s_.y - him_.y) * sx < 0 ? -1 : 1;
				out.round = true, out.by_x = him_.x - sy / l * side * ROUND_HIM, out.by_y = him_.y + sx / l * side * ROUND_HIM;
			}
		}
		const Ray sees{ Ray::Body, x, y, z + 1.2 * k, him_.eye_x, him_.eye_y, him_.eye_z };
		Hit h;
		if (!ask(&sees, 1, &h))
			return Wait;
		if (h.hit)
			return No;
		if (!out.round)
			return way(x, y, z);
		ok = way(out.by_x, out.by_y, s_.z);
		return ok == Yes ? way(out.by_x, out.by_y, s_.z, x, y, z) : ok;
	}

	Reply look(Place &out)
	{
		if (what_ == Kind::Camera)
			return find_lens(out);
		if (what_ == Kind::Stand)
			return find_floor(out, what_);
		const bool any = only_ == Kind::None;
		auto wall = [&] {
			bool tall = false;
			const Reply r = find_wall(out, tall);
			if (r == Yes && (any ? tall && follow::rand01(s_) < LEAN_CHANCE : only_ == Kind::Lean))
				out.kind = Kind::Lean;
			return r == Yes && only_ == Kind::Lean && !tall ? No : r;
		};
		const bool lies = any ? follow::rand01(s_) < LIE_CHANCE : only_ == Kind::Lie;
		auto floor = [&] {
			const Reply r = lies ? find_floor(out, Kind::Lie) : No;
			return r != No || only_ == Kind::Lie ? r : find_floor(out, Kind::Floor);
		};
		if (!any)
			return only_ == Kind::Wall || only_ == Kind::Lean ? wall() : floor();
		const bool wall_first = follow::rand01(s_) < WALL_CHANCE;
		Reply r = wall_first ? wall() : floor();
		if (r == No)
			r = wall_first ? floor() : wall();
		return r;
	}

	follow::Her her_, s_; // as she stood when it began; the one it plays with (her dice)
	follow::Player him_;
	Kind what_ = Kind::None, only_ = Kind::None;
	std::vector<Ray> asked_;
	std::vector<Hit> known_;
	size_t at_ = 0;
};

/// Looks for the place her rest wants (State::Look) and hands it to her. Each frame, before step(): while wants() is true
/// the game answers search().asked(), some or all of it.
class Finder
{
public:
	bool wants(follow::Her &s, const follow::Player &p)
	{
		if (s.rest.phase != Phase::Look)
			return on_ = false;
		if (!on_ || of_ != s.rest.looks)
			on_ = true, of_ = s.rest.looks, gone_ = {}, q_.begin(s, p, s.rest.looks_for, s.rest.only);
		double from_x = q_.from_x(), from_y = q_.from_y();
		gone_.point(from_x, from_y);
		if (std::hypot(s.x - from_x, s.y - from_y) > 0.01)
			return on_ = false, follow::rest_none(s, p), false;
		bool found = false;
		Place place;
		if (!q_.run(found, place))
			return true;
		on_ = false;
		gone_.point(place.x, place.y), gone_.point(place.by_x, place.by_y), place.z += gone_.dz, place.yaw += gone_.turn;
		if (found)
			follow::rest_take(s, p, place);
		else
			follow::rest_none(s, p);
		return false;
	}
	Search &search() { return q_; }
	/// The floor she and he stand on moved (follow::carry): the place is looked for where things stood when the search
	/// began, so its lines go out moved by gone() and the answers come back. A game without such floors calls neither.
	void carry(const follow::Carry &by) { gone_ = gone_.then(by); }
	const follow::Carry &gone() const { return gone_; }
	/// Which search asked() is of: an answer to another one is thrown away.
	int number() const { return of_; }

private:
	Search q_;
	bool on_ = false;
	int of_ = 0;
	follow::Carry gone_;
};
} // namespace astra::rest
