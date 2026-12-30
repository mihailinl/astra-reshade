#pragma once
// What the game's picture shows around her, for her engine (BRIDGE.md `light.seen`): the effect boils its picture down to
// two colours (AstraSeenTex: around her, and the whole of it), this copies them to where the CPU can read them, in the
// effect's own command list, and reads them once the GPU is certainly past that copy - never waited for.
#include "light_rules.h"
#include <cstdint>

namespace reshade::api
{
	struct effect_runtime;
	struct command_list;
	struct device;
}

namespace seen
{
	/// The effect ran in present `frame`, drawn through `cmd`: its colours copied, and the oldest copy that is done read.
	void after_effects(reshade::api::effect_runtime *runtime, reshade::api::command_list *cmd, uint64_t frame);
	/// The newest reading. `near_her` stays the last one while she is out of the picture; false: none yet.
	bool latest(light_rules::Seen &out);
	/// Everything of the device's let go of (the GPU was waited for). The reading stays until there is a new one: a window
	/// made anew is the same place, and the engine goes on darkening her by it.
	void destroy(reshade::api::device *dev);
}
