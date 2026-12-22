#pragma once
// Her feet and the ground under them, and her head, portable (no ReShade, no Windows): tests/core_tests.cpp runs them.
//   feet_from()    her feet out of a frame's bone section (BRIDGE.md, flag 256), absolute world - for the provider's rays
//                  down (astra_provider_feet)
//   head_from()    her head out of the same section - for a provider whose player touches it (astra_provider_head)
//   ground_from()  what a provider said of the ground under her feet (astra_provider_ground), as kept
//   ground_json()  the `ground` field of her placement (BRIDGE.md `avatar`), out of what the provider found
#include "carry.h"
#include "hello_rules.h"
#include "provider_core.h"
#include "ring.h"
#include <cmath>
#include <cstdio>
#include <string>

namespace feet_rules
{
	/// One bone of the frame's section, absolute: `origin` the link's floating origin the frame was drawn at, `moved` where
	/// she went since. False: the section is not of the list the last hello reply streams (`rev`), or it lacks the bone.
	inline bool bone_from(const ring::Bones &b, int rev, uint16_t index, const double origin[3], const carry::Carry &moved, double at[3])
	{
		if (!b.valid || rev <= 0 || b.rev != uint32_t(rev))
			return false;
		for (uint32_t k = 0; k < b.n && k < uint32_t(ring::kMaxBones); ++k)
		{
			const ring::Bones::Bone &e = b.bone[k];
			if (!e.valid || e.index != index)
				continue;
			double p[3];
			for (int i = 0; i < 3; ++i)
				p[i] = origin[i] + b.origin[i] + double(e.pos[i]);
			moved.point(p, p);
			if (!provider::finite3(p))
				return false;
			for (int i = 0; i < 3; ++i)
				at[i] = p[i];
			return true;
		}
		return false;
	}

	/// Her feet as the frame shows them: `origin` the link's floating origin the frame was drawn at (the engine's world
	/// = absolute - origin), `moved` where she went since (the picture is moved along with her). Only a section of
	/// the list the last hello reply streams (`rev`, its bones_rev) is read: frames drawn before the engine took the list
	/// carry another one. False: no foot known.
	inline bool feet_from(const ring::Bones &b, int rev, const double origin[3], const carry::Carry &moved, provider::Feet &out)
	{
		provider::Feet f;
		if (bone_from(b, rev, hello_rules::kLeftFoot, origin, moved, f.left))
			f.mask |= 1;
		if (bone_from(b, rev, hello_rules::kRightFoot, origin, moved, f.right))
			f.mask |= 2;
		if (f.mask == 0)
			return false;
		out = f;
		return true;
	}

	/// Her head (the bone `head`: where her neck meets her skull) as the frame shows it, as feet_from reads her feet.
	/// False: not known (her body lacks it, an engine that streams no bones, a section of another list).
	inline bool head_from(const ring::Bones &b, int rev, const double origin[3], const carry::Carry &moved, provider::Head &out)
	{
		provider::Head h;
		if (!bone_from(b, rev, hello_rules::kHead, origin, moved, h.pos))
			return false;
		out = h;
		return true;
	}

	/// What astra_provider_ground was given, as kept: per foot a finite point (else the side is dropped) and its up made a
	/// unit vector - none, zero or unusable is straight up: her engine refuses a zero up, and with it the whole placement.
	/// False: a side the mask named was dropped.
	inline bool ground_from(const double left[6], const double right[6], int mask, provider::Ground &out)
	{
		const auto take = [](const double *in, double p[3], float u[3]) {
			if (in == nullptr || !provider::finite3(in))
				return false;
			const double l = std::sqrt(in[3] * in[3] + in[4] * in[4] + in[5] * in[5]);
			const bool usable = l > 1e-6 && l - l == 0.0;
			for (int i = 0; i < 3; ++i)
			{
				p[i] = in[i];
				u[i] = usable ? float(in[3 + i] / l) : (i == 1 ? 1.0f : 0.0f);
			}
			return true;
		};
		provider::Ground g;
		if ((mask & 1) && take(left, g.left, g.left_up))
			g.mask |= 1;
		if ((mask & 2) && take(right, g.right, g.right_up))
			g.mask |= 2;
		g.at_ms = out.at_ms;
		out = g;
		return (mask & 3) == g.mask;
	}

	/// Ground further than this from her placement (metres) is not under her feet: dropped. A provider's numbers are its
	/// own - a point a world away would make her engine refuse her whole placement (its coordinates are bounded), and the
	/// engine takes no ground further than a step from her floor anyway.
	constexpr double kGroundNearM = 3.0;

	/// `,"ground":{...}` for her placement - each foot's point in the engine's world (absolute - `origin`) and its up - or
	/// "" when the provider gave none. `her` is her placement (absolute): a side further than kGroundNearM is dropped.
	inline std::string ground_json(const provider::Ground &g, const double origin[3], const double her[3])
	{
		const auto near_her = [&](const double p[3]) {
			const double d[3] = { p[0] - her[0], p[1] - her[1], p[2] - her[2] };
			return d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= kGroundNearM * kGroundNearM;
		};
		const int mask = ((g.mask & 1) && near_her(g.left) ? 1 : 0) | ((g.mask & 2) && near_her(g.right) ? 2 : 0);
		if (mask == 0)
			return {};
		std::string s = ",\"ground\":{";
		const auto side = [&](const char *name, const double p[3], const float u[3]) {
			char buf[160];
			std::snprintf(buf, sizeof(buf), "\"%s\":{\"pos\":[%.4f,%.4f,%.4f],\"up\":[%.4f,%.4f,%.4f]}", name, p[0] - origin[0], p[1] - origin[1],
				p[2] - origin[2], u[0], u[1], u[2]);
			if (s.back() != '{')
				s += ",";
			s += buf;
		};
		if (mask & 1)
			side("left", g.left, g.left_up);
		if (mask & 2)
			side("right", g.right, g.right_up);
		return s + "}";
	}
}
