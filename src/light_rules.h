#pragma once
// The world's light as her engine is told it (BRIDGE.md `light`), portable: tests/core_tests.cpp runs it.
//   light_json()   the whole message, out of what the provider last said of its sun - or out of nothing
//
// A provider here knows its sun and no more: neither the sky's colour nor a room's lamps can be read from these games.
// Said alone, a sun makes her engine fill the rest with her light on the DESKTOP: the colour her owner set there tinted
// her in every game, and a level with no sun lit her as the desktop does, or as the last sun left her. So the message is
// whole (`ambientSrc`): the sun, if there is one, over an even light, white but for a moonlit night's. How dark the place is comes from the game's
// own picture, in the effect (relight): it is the one measure every game gives, lamps and all.
#include "provider_core.h"
#include <algorithm>
#include <cstdio>
#include <string>

namespace light_rules
{
	/// The even light under the sun, on the sun's scale (a clear noon: 1).
	constexpr float kEven = 1.0f;
	/// A sun gives its light in full from this far above her horizon (the sine), none from as far below it.
	constexpr float kHorizon = 0.05f;

	/// How much of a sun toward `up` (the sine of its height) there is over her horizon.
	inline float over_horizon(float up)
	{
		return std::clamp((up + kHorizon) / (2.0f * kHorizon), 0.0f, 1.0f);
	}

	/// The colour of the even light, of luma 1: white, but by the moon - a weak light colder than white, where it reaches
	/// her - the moon's own. A moonlit night is blue all over, in its shades too, and she stood cream-coloured in it.
	inline void even_colour(const provider::Light *sun, float over, float out[3])
	{
		out[0] = out[1] = out[2] = kEven;
		if (!sun || sun->color[2] <= sun->color[0])
			return;
		const float m = std::max({sun->color[0], sun->color[1], sun->color[2], 1e-6f});
		const float y = std::max(0.2126f * sun->color[0] + 0.7152f * sun->color[1] + 0.0722f * sun->color[2], 1e-6f);
		const float weak = std::clamp((0.5f - sun->intensity * m) / 0.25f, 0.0f, 1.0f); // all of it at a moon's 0.25, none by day
		const float share = weak * over * std::clamp(sun->visible, 0.0f, 1.0f);
		for (int i = 0; i < 3; ++i)
			out[i] = kEven * (1.0f + share * (std::min(sun->color[i] / y, 1.5f) - 1.0f));
	}

	/// The message. `sun`: what the provider said, while it is fresh; null: no sun is known.
	inline std::string light_json(const provider::Light *sun)
	{
		char s[256] = "";
		const float over = sun ? over_horizon(sun->toward[1]) : 0.0f;
		if (over > 0.0f)
		{
			const float m = std::max({sun->color[0], sun->color[1], sun->color[2], 1e-6f});
			std::snprintf(s, sizeof(s), "\"sun\":{\"dir\":[%.4f,%.4f,%.4f],\"color\":[%.3f,%.3f,%.3f],\"intensity\":%.3f,\"visible\":%.2f},",
				double(sun->toward[0]), double(sun->toward[1]), double(sun->toward[2]), double(sun->color[0] / m), double(sun->color[1] / m),
				double(sun->color[2] / m), double(sun->intensity * m), double(sun->visible * over));
		}
		float even[3];
		even_colour(sun, over, even);
		char all[384];
		std::snprintf(all, sizeof(all), "{\"t\":\"light\",%s\"ambient\":[%.2f,%.2f,%.2f],\"ambientSrc\":\"local\"}", s, double(even[0]), double(even[1]), double(even[2]));
		return all;
	}
}
