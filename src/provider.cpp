#define ASTRA_PROVIDER_EXPORTS
#include "astra_provider.h"
#include "feet_rules.h"
#include "gamelink.h"
#include "log.h"
#include "provider.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <utility>

namespace provider
{
	State &state()
	{
		static State s;
		return s;
	}

	int64_t now_ms()
	{
		// (not GetTickCount64: it goes in steps of 16 ms, longer than a frame at 85 frames a second, and the camera "a frame
		// old" was then another one in two frames out of five: she jerked at every turn of the view)
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}
	double now_s()
	{
		return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	unsigned long long refused()
	{
		return state().refused;
	}

	bool &draws()
	{
		static bool on = true; // written and read on the thread that runs the callback
		return on;
	}

	CameraMoved &camera_moved()
	{
		static CameraMoved now; // as draws()
		return now;
	}

	bool run_present_callback()
	{
		// NOT under this add-on's guard: a provider built on the same fault guard (minecraft-in-death-stranding's
		// guard.cpp, compiled into each module) has a vectored handler and a thread-local resume point of its own, and
		// two guards nested across modules break - whichever handler runs first resumes ITS point, and when that is
		// ours the provider's own resume point is left dangling for the next fault on this thread. The provider
		// contains its own faults.
		const PresentCallback cb = state().present_callback();
		if (cb.fn == nullptr)
			return false;
		cb.fn(cb.context);
		return true;
	}
}

using provider::finite3;

extern "C" int astra_provider_version(void)
{
	return ASTRA_PROVIDER_VERSION;
}

namespace
{
	thread_local double g_clock = std::numeric_limits<double>::quiet_NaN(); // the next camera's, from this thread
}

extern "C" void astra_provider_camera(unsigned long long frame, const double pos[3], const float fwd[3], const float up[3], float fov_deg,
	int fov_is_horizontal, float aspect, float near_m)
{
	astra_provider_camera2(frame, pos, fwd, up, fov_deg, fov_is_horizontal, aspect, near_m, 0.0f);
}

extern "C" void astra_provider_camera2(unsigned long long frame, const double pos[3], const float fwd[3], const float up[3], float fov_deg,
	int fov_is_horizontal, float aspect, float near_m, float far_m)
{
	provider::camera(frame, pos, fwd, up, fov_deg, fov_is_horizontal, aspect, near_m, far_m, std::exchange(g_clock, std::numeric_limits<double>::quiet_NaN()));
}

extern "C" int astra_provider_draws(void)
{
	return provider::draws() ? 1 : 0;
}

extern "C" int astra_provider_camera_moved(float rows[16], float *aspect)
{
	const provider::CameraMoved &m = provider::camera_moved();
	if (!m.known || rows == nullptr)
		return 0;
	std::copy(m.rows, m.rows + 16, rows);
	if (aspect != nullptr)
		*aspect = m.aspect;
	return 1;
}

extern "C" void astra_provider_clock(double game_s)
{
	g_clock = game_s;
}

void provider::camera(unsigned long long frame, const double pos[3], const float fwd[3], const float up[3], float fov_deg, int fov_is_horizontal,
	float aspect, float near_m, float far_m, double game_s)
{
	provider::State &s = provider::state();
	++s.calls;
	if (!finite3(pos) || !finite3(fwd) || !finite3(up) || !(fov_deg > 1.0f && fov_deg < 179.0f) || !(aspect >= 0.0f && aspect < 20.0f) ||
		!(near_m >= 0.0f && near_m < 100.0f) || !(far_m == 0.0f || (far_m > near_m && far_m < 1.0e9f)))
	{
		++s.refused;
		return;
	}
	provider::Camera c;
	c.frame = frame;
	c.at_ms = provider::now_ms();
	c.at_s = provider::now_s();
	c.game_s = game_s;
	for (int i = 0; i < 3; ++i)
	{
		c.pos[i] = pos[i];
		c.fwd[i] = fwd[i];
		c.up[i] = up[i];
	}
	c.fov_deg = fov_deg;
	c.fov_horizontal = fov_is_horizontal != 0;
	c.aspect = aspect;
	c.near_m = near_m > 0.0f ? near_m : 0.1f;
	c.far_m = far_m > c.near_m ? far_m : 0.0f;
	s.cameras.push(c);
}

extern "C" void astra_provider_avatar(const double pos[3], const float fwd[3], const float up[3], const float vel[3], float speed, int airborne,
	float scale)
{
	provider::State &s = provider::state();
	++s.calls;
	if (!finite3(pos) || !finite3(fwd) || (up != nullptr && !finite3(up)) || (vel != nullptr && !finite3(vel)) || !std::isfinite(speed) ||
		!std::isfinite(scale))
	{
		++s.refused;
		return;
	}
	provider::Avatar a;
	for (int i = 0; i < 3; ++i)
	{
		a.pos[i] = pos[i];
		a.fwd[i] = fwd[i];
		if (up != nullptr)
			a.up[i] = up[i];
		if (vel != nullptr)
			a.vel[i] = vel[i];
	}
	a.has_up = provider::tilted(up); // an upright up is no up (provider::tilted: sent, it turns off her stepped turns)
	a.has_vel = vel != nullptr;
	a.speed = speed < 0.0f ? 0.0f : speed;
	a.airborne = airborne != 0;
	a.scale = scale > 0.0f ? scale : 1.0f;
	a.sized = s.sizes_her;
	a.at_ms = provider::now_ms();
	s.frame_now(a.frame_epoch, a.turn);
	a.has_look = s.look_now(a.look);
	a.cuts = s.cuts;
	s.avatar.write(a);
	++s.placed;
}

extern "C" void astra_provider_rebase(const float turn[4])
{
	provider::State &s = provider::state();
	++s.calls;
	if (turn != nullptr)
	{
		const float len = std::sqrt(turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2] + turn[3] * turn[3]);
		if (!(len > 0.99f && len < 1.01f)) // NaN fails too
		{
			++s.refused;
			return;
		}
	}
	s.rebase(turn);
}

extern "C" void astra_provider_look(const double pos[3])
{
	provider::State &s = provider::state();
	++s.calls;
	if (pos != nullptr && !provider::finite3(pos))
	{
		++s.refused;
		return;
	}
	s.set_look(pos);
}

extern "C" unsigned astra_provider_gather(double pos[3], int *age_ms)
{
	provider::State &s = provider::state();
	++s.calls;
	s.gathers = true;
	const gather_rules::Point p = s.gather_now(provider::now_ms());
	for (int i = 0; p.n != 0 && pos != nullptr && i < 3; ++i)
		pos[i] = p.pos[i];
	if (age_ms != nullptr)
		*age_ms = int(p.age_ms);
	return p.n;
}

extern "C" float astra_provider_size(void)
{
	return provider::state().size();
}

extern "C" void astra_provider_sizes_her(int on)
{
	provider::State &s = provider::state();
	++s.calls;
	s.sizes_her = on != 0;
}

extern "C" void astra_provider_cut(void)
{
	provider::State &s = provider::state();
	++s.calls;
	++s.cuts;
}

extern "C" void astra_provider_visible(int visible)
{
	provider::State &s = provider::state();
	++s.calls;
	s.visible = visible != 0;
}

extern "C" void astra_provider_light(const float toward[3], const float color[3], float intensity, float visible)
{
	provider::State &s = provider::state();
	++s.calls;
	if (!finite3(toward) || !finite3(color) || !std::isfinite(intensity) || !std::isfinite(visible))
	{
		++s.refused;
		return;
	}
	provider::Light l;
	for (int i = 0; i < 3; ++i)
	{
		l.toward[i] = toward[i];
		l.color[i] = color[i] < 0.0f ? 0.0f : color[i];
	}
	l.intensity = intensity < 0.0f ? 0.0f : intensity;
	l.visible = visible < 0.0f ? 0.0f : (visible > 1.0f ? 1.0f : visible);
	l.at_ms = provider::now_ms();
	s.light.write(l);
}

extern "C" void astra_provider_cue(const char *kind, const char *name)
{
	provider::State &s = provider::state();
	++s.calls;
	s.push_cue(kind, name);
}

extern "C" void astra_provider_identity(const char *integration, const char *game)
{
	provider::State &s = provider::state();
	++s.calls;
	s.set_identity(integration, game);
}

extern "C" void astra_provider_engine(const char *engine)
{
	provider::State &s = provider::state();
	++s.calls;
	if (s.set_engine(engine))
		logf("provider: the game's engine is %s", engine != nullptr && *engine != 0 ? engine : "(none)");
}

extern "C" void astra_provider_anchor(const char *point)
{
	provider::State &s = provider::state();
	++s.calls;
	s.set_anchor(point);
}

extern "C" void astra_provider_carried(int carried)
{
	provider::State &s = provider::state();
	++s.calls;
	s.set_carried(carried != 0);
}

extern "C" void astra_provider_param(const char *name, float value)
{
	provider::State &s = provider::state();
	++s.calls;
	s.set_param(name, value);
}

extern "C" int astra_provider_feet(double left[3], double right[3])
{
	provider::State &s = provider::state();
	++s.calls;
	provider::Feet f;
	if (!s.feet.read(f) || f.mask == 0 || provider::now_ms() - f.at_ms > provider::kFeetStaleMs)
		return 0;
	for (int i = 0; i < 3; ++i)
	{
		if (left != nullptr)
			left[i] = f.left[i];
		if (right != nullptr)
			right[i] = f.right[i];
	}
	return f.mask & ((left != nullptr ? 1 : 0) | (right != nullptr ? 2 : 0));
}

extern "C" void astra_provider_ground(const double left[6], const double right[6], int mask)
{
	provider::State &s = provider::state();
	++s.calls;
	provider::Ground g;
	g.at_ms = provider::now_ms();
	if (!feet_rules::ground_from(left, right, mask, g))
		++s.refused;
	s.ground.write(g);
}

extern "C" int astra_provider_head(double pos[3])
{
	provider::State &s = provider::state();
	++s.calls;
	provider::Head h;
	if (pos == nullptr || !s.head.read(h) || h.at_ms == 0 || provider::now_ms() - h.at_ms > provider::kFeetStaleMs)
		return 0;
	for (int i = 0; i < 3; ++i)
		pos[i] = h.pos[i];
	return 1;
}

extern "C" int astra_provider_touch(const double pos[3], float r)
{
	provider::State &s = provider::state();
	++s.calls;
	const int taken = s.touch_taken.load() ? 1 : 0;
	if (!provider::touch_ok(pos, r))
	{
		++s.refused;
		return taken;
	}
	provider::Touch t;
	t.at_ms = provider::now_ms();
	t.on = pos != nullptr;
	if (t.on)
	{
		for (int i = 0; i < 3; ++i)
			t.pos[i] = pos[i];
		t.r = r;
	}
	s.touch.write(t);
	return taken;
}

extern "C" void astra_provider_time(float scale)
{
	provider::State &s = provider::state();
	++s.calls;
	s.set_time(scale);
}

extern "C" void astra_provider_log(const char *line)
{
	// a provider's own log lines: its first 1000, then every 100th (never a flood)
	static std::atomic<unsigned> lines{0};
	const unsigned n = lines++;
	if (line != nullptr && (n < 1000 || n % 100 == 0))
		logf("provider says: %.400s", line);
}

extern "C" void astra_provider_link_context(const char *json)
{
	++provider::state().calls;
	gamelink::context(json);
}

extern "C" void astra_provider_link_event(const char *word, const char *json)
{
	++provider::state().calls;
	gamelink::event(word, json);
}

extern "C" void astra_provider_link_quiet(int on)
{
	++provider::state().calls;
	gamelink::quiet(on);
}

extern "C" int astra_provider_link_state(void)
{
	return gamelink::state();
}

extern "C" void astra_provider_link_tools(const char *names)
{
	++provider::state().calls;
	gamelink::tools(names);
}

extern "C" int astra_provider_link_take_call(char *id, int id_size, char *tool, int tool_size, char *args, int args_size)
{
	return gamelink::take_call(id, id_size, tool, tool_size, args, args_size);
}

extern "C" void astra_provider_link_result(const char *id, int ok, const char *json)
{
	++provider::state().calls;
	gamelink::result(id, ok, json);
}

extern "C" void astra_provider_link_world(int alone)
{
	++provider::state().calls;
	gamelink::world(alone);
}

extern "C" void astra_provider_on_present(void (*callback)(void *context), void *context)
{
	provider::State &s = provider::state();
	++s.calls;
	s.set_present_callback(callback, context);
	logf("provider: present callback %s", callback != nullptr ? "registered" : "unregistered");
}
