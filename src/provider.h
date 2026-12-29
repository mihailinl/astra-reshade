#pragma once
// The provider API's state (include/astra_provider.h exports it): what the game's mod said, for the
// present thread (link.cpp, layer.cpp).
#include "provider_core.h"

namespace provider
{
	State &state();
	/// The add-on's clock (ms, monotonic).
	int64_t now_ms();
	double now_s(); // a finer clock (its own zero): seconds between two moments
	/// astra_provider_camera2 with the game's own clock at that camera (carry::between; NaN: not told): the pipe's, or astra_provider_clock's.
	void camera(unsigned long long frame, const double pos[3], const float fwd[3], const float up[3], float fov_deg, int fov_is_horizontal,
		float aspect, float near_m, float far_m, double game_s);
	/// The present callback that runs now is for a picture the game draws, not for a generated one (astra_provider_draws).
	bool &draws();
	/// astra_provider_camera_moved's answer, for the same call.
	struct CameraMoved
	{
		bool known = false;
		float rows[16] = {}, aspect = 0.0f;
	};
	CameraMoved &camera_moved();

	/// Calls refused for bad values (NaN, parallel basis...), for the overlay.
	unsigned long long refused();
	/// Calls the provider's present callback, if one is registered (fault-contained). True: one was called.
	bool run_present_callback();
}
