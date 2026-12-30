#pragma once
// The world's light as her engine is told it (BRIDGE.md `light`), portable: tests/core_tests.cpp runs it.
//   light_json()   the whole message, out of what the provider last said of its sun - or out of nothing
//
// A provider here knows its sun and no more: neither the sky's colour nor a room's lamps can be read from these games.
// Said alone, a sun makes her engine fill the rest with her light on the DESKTOP: the colour her owner set there tinted
// her in every game, and a level with no sun lit her as the desktop does, or as the last sun left her. So the message is
// whole (`ambientSrc`): the sun, if there is one, over an even light, white but for a moonlit night's. How dark the place is comes from the game's
// own picture: it is the one measure every game gives, lamps and all. What it shows is reported (`seen`), and her engine
// decides what that does to her, by one rule for every game. An engine from before the word is not told, and the effect
// darkens her itself (relight), as it did.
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

	/// The colour of the even light, of luma 1: white, but by the moon - a weak light colder than white - the moon's own. A
	/// moonlit night is blue all over, in its shades too, and she stood cream-coloured in it: so a tree between her and the
	/// moon (`visible`) changes nothing here. Where the moon does not light the place at all, under a roof or among a
	/// city's lamps, its provider says no intensity.
	inline void even_colour(const provider::Light *sun, float over, float out[3])
	{
		out[0] = out[1] = out[2] = kEven;
		if (!sun || sun->color[2] <= sun->color[0])
			return;
		const float m = std::max({sun->color[0], sun->color[1], sun->color[2], 1e-6f});
		const float y = std::max(0.2126f * sun->color[0] + 0.7152f * sun->color[1] + 0.0722f * sun->color[2], 1e-6f);
		const float weak = std::clamp((0.5f - sun->intensity * m) / 0.25f, 0.0f, 1.0f); // all of it at a moon's 0.25, none by day
		const float share = weak * over * std::clamp(sun->intensity * m / 0.05f, 0.0f, 1.0f);
		for (int i = 0; i < 3; ++i)
			out[i] = kEven * (1.0f + share * (std::min(sun->color[i] / y, 1.5f) - 1.0f));
	}

	/// What the game's picture shows without her in it, sRGB as shown: around her, and the mean of all of it.
	struct Seen
	{
		float near_her[3] = {}, all[3] = {};
	};

	/// How long the darkening takes to go over to the engine once it is told what the picture shows, and back once it is
	/// not: the engine's own second (BRIDGE.md, `seen`), straight in stops on both sides (`relight`), so that the two
	/// together stay what each is alone. With the first light of a connection it is over at once, as on the engine's side.
	constexpr int64_t kHandOverMs = 1000;

	/// How far it is over after `ms` more, from `share`: 0, the effect's; 1, the engine's.
	inline float handed_over(float share, bool told, int64_t ms)
	{
		const float step = float(std::max<int64_t>(ms, 0)) / float(kHandOverMs);
		return std::clamp(share + (told ? step : -step), 0.0f, 1.0f);
	}

	/// The message. `sun`: what the provider said, while it is fresh; null: no sun is known. `seen`: what the picture
	/// shows, to an engine that takes the word; null: not said. The even light is then named for what it is, no reading of
	/// the game's (`none`): the engine takes how dark it is from the picture alone.
	inline std::string light_json(const provider::Light *sun, const Seen *seen = nullptr)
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
		char shows[160] = "";
		if (seen)
			std::snprintf(shows, sizeof(shows), ",\"seen\":{\"near\":[%.3f,%.3f,%.3f],\"all\":[%.3f,%.3f,%.3f]}", double(seen->near_her[0]), double(seen->near_her[1]),
				double(seen->near_her[2]), double(seen->all[0]), double(seen->all[1]), double(seen->all[2]));
		char all[544];
		std::snprintf(all, sizeof(all), "{\"t\":\"light\",%s\"ambient\":[%.2f,%.2f,%.2f],\"ambientSrc\":\"%s\"%s}", s, double(even[0]), double(even[1]), double(even[2]),
			seen ? "none" : "local", shows);
		return all;
	}
}
