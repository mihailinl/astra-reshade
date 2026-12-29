#pragma once
// Her size in this game as the player set it in Astra (0.5 to 2; BRIDGE.md `size`). Our hello says that we multiply it in,
// so her engine tells us the number and multiplies nothing. The provider that can fit her pace, her distances and the
// player's hand to it multiplies it into her scale itself (astra_provider_sizes_her); for any other the add-on does.
// Exactly one of the two, placement by placement: each placement keeps whether its scale has it.
// Portable: tests/core_tests.cpp runs it.
#include "gather_rules.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace size_rules
{
	/// What astra_provider_size may be: the player's number times the add-on's own `Size`.
	constexpr float kLeast = 0.25f, kMost = 4.0f;

	inline float sane(float k) { return std::isfinite(k) && k > 0.0f ? std::clamp(k, kLeast, kMost) : 1.0f; }

	inline float number_after(const std::string &m, const char *key)
	{
		const size_t at = m.find(key);
		return at == std::string::npos ? 1.0f : sane(std::strtof(m.c_str() + at + std::char_traits<char>::length(key), nullptr));
	}
	/// Of her engine's hello reply: `size`. An engine from before the word names none, and multiplies nothing either: 1.
	inline float of_reply(const std::string &m) { return number_after(m, "\"size\":"); }
	/// {"t":"size","k":0.8}: the player moved the slider.
	inline bool is(const std::string &m) { return m.rfind("{\"t\":\"size\"", 0) == 0; }
	inline float of_message(const std::string &m) { return number_after(m, "\"k\":"); }

	/// What a placement is sent at. `has_it`: the provider multiplied the size into `scale` itself.
	inline float sent_scale(float scale, bool has_it, float size) { return std::clamp(has_it ? scale : scale * size, 0.05f, 20.0f); }

	/// A pipe cannot be asked, so the size goes into a small file of the provider's (the Z line): one record, always kRecord
	/// bytes, "<n> <k> <n>", spaces, "\n". n: one more at every change, at both ends - two different ones: caught half
	/// written, look again.
	constexpr size_t kRecord = 32;
	inline std::string record(unsigned n, float k)
	{
		char text[kRecord + 1];
		const int len = std::snprintf(text, sizeof(text), "%u %.4f %u", n, double(sane(k)), n);
		std::string s(text, std::min(size_t(std::max(len, 0)), kRecord - 1));
		s.append(kRecord - 1 - s.size(), ' ');
		return s + '\n';
	}
	inline bool file_ok(const std::string &path) { return gather_rules::file_named(path, "astra-size"); }

	/// On a new connection her first picture must be at the right size. Nothing of her is sent before the engine's reply has
	/// named it, nor - when it is another than the provider last had, and the provider multiplies it in - before the
	/// provider has placed her anew: kPlaced placements, for one on the pipe reads a file and its lines are on their way.
	/// kMs at most each: an engine or a provider that keeps silent does not take her away.
	struct Hold
	{
		static constexpr uint64_t kPlaced = 3;
		static constexpr int64_t kMs = 500;
		int64_t until = 0;
		uint64_t placed = 0; // the count of placements to wait for
		bool reply = false, anew = false;

		void connected(int64_t now) { *this = {now + kMs, 0, true, false}; }
		void told(int64_t now, uint64_t count, bool changed, bool provider_multiplies)
		{
			if (!reply)
				return; // she is on the screen: a change goes with the next placement
			*this = {now + kMs, count + kPlaced, false, changed && provider_multiplies};
		}
		bool holds(int64_t now, uint64_t count)
		{
			if (now >= until || (anew && count >= placed))
				reply = anew = false;
			return reply || anew;
		}
	};
}
