#pragma once
// The game's light as her engine takes it, portable (no ReShade, no Windows): tests/core_tests.cpp runs it.
//   light_json()  the `light` message (BRIDGE.md), out of what the provider said: the sun, and the sky when it is known
#include "provider_core.h"
#include <algorithm>
#include <cstdio>
#include <string>

namespace light_rules
{
	/// The sun's colour goes normalised, its strength in the intensity; the sky's colour goes as it is, on the same scale.
	inline std::string light_json(const provider::Light &l, const provider::Sky *sky)
	{
		const float m = std::max({l.color[0], l.color[1], l.color[2], 1e-6f});
		char ambient[96] = "";
		if (sky != nullptr)
			std::snprintf(ambient, sizeof(ambient), ",\"ambient\":[%.3f,%.3f,%.3f]", std::min(sky->color[0], 16.0f), std::min(sky->color[1], 16.0f),
				std::min(sky->color[2], 16.0f));
		char out[384];
		std::snprintf(out, sizeof(out), "{\"t\":\"light\",\"sun\":{\"dir\":[%.4f,%.4f,%.4f],\"color\":[%.3f,%.3f,%.3f],\"intensity\":%.3f,\"visible\":%.2f}%s}",
			l.toward[0], l.toward[1], l.toward[2], l.color[0] / m, l.color[1] / m, l.color[2] / m, l.intensity * m, l.visible, ambient);
		return out;
	}
}
