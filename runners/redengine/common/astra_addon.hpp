// astra_addon.hpp - a native provider's binding to the astra-reshade add-on (astra.addon64) in the same process.
//
// The add-on is loaded by ReShade when the game makes its swap chain, which can be after the provider starts: bind()
// looks it up again (cheaply, at most once a second) until it is there. Every function is optional except camera and
// avatar; a missing newer one (an older add-on) is NULL and simply not called. See include/astra_provider.h.
#pragma once

#include <windows.h>

#include <cstdint>
#include <type_traits>

namespace astra
{
struct Addon
{
	HMODULE mod = nullptr;
	int (*version)(void) = nullptr;
	void (*camera)(unsigned long long, const double[3], const float[3], const float[3], float, int, float, float) = nullptr;
	void (*camera2)(unsigned long long, const double[3], const float[3], const float[3], float, int, float, float,
		float) = nullptr;
	void (*clock)(double) = nullptr;
	int (*draws)(void) = nullptr;
	void (*avatar)(const double[3], const float[3], const float[3], const float[3], float, int, float) = nullptr;
	void (*visible)(int) = nullptr;
	void (*light)(const float[3], const float[3], float, float) = nullptr;
	void (*cue)(const char *, const char *) = nullptr;
	void (*identity)(const char *, const char *) = nullptr;
	void (*engine)(const char *) = nullptr;
	void (*param)(const char *, float) = nullptr;
	void (*anchor)(const char *) = nullptr;
	void (*carried)(int) = nullptr;
	void (*time)(float) = nullptr;
	int (*feet)(double[3], double[3]) = nullptr;
	void (*ground)(const double[6], const double[6], int) = nullptr;
	void (*log)(const char *) = nullptr;
	void (*on_present)(void (*)(void *), void *) = nullptr;
	// Astra Link (provider API 7): what happens in the game, for her AI
	void (*link_context)(const char *) = nullptr;
	void (*link_event)(const char *, const char *) = nullptr;
	void (*link_quiet)(int) = nullptr;
	int (*link_state)(void) = nullptr;
	// Astra Link tools (provider API 8): what her AI asks the game for
	void (*link_tools)(const char *) = nullptr;
	int (*link_take_call)(char *, int, char *, int, char *, int) = nullptr;
	void (*link_result)(const char *, int, const char *) = nullptr;
	void (*link_world)(int) = nullptr;
	// what touches her (provider API 9): the player's hand on her head; NULL = nothing any more. Returns 1 when her engine
	// reads touches (then it raises head_stroke_start/end itself), 0 when not
	int (*touch)(const double *, float) = nullptr;
	// her head (provider API 10): the bone `head` as her picture last showed it (glTF world); 1 = written, 0 = not known
	int (*head)(double[3]) = nullptr;
	// the PLAYER's head (provider API 12), for a camera that is not his eyes: her engine takes his place and pace from it
	void (*look)(const double[3]) = nullptr;
	// (provider API 13) the next avatar PUTS her there, she did not walk; where her star flies as she comes back to a body
	void (*cut)(void) = nullptr;
	unsigned (*gather)(double pos[3], int *age_ms) = nullptr;
	// (provider API 14) her size in this game as the player set it in Astra, and "the scale of my avatars has it already"
	float (*size)(void) = nullptr;
	void (*sizes_her)(int) = nullptr;
	// (provider API 15) how the game's camera went from the picture before to this one, as it tells its upscaler
	int (*camera_moved)(float rows[16], float *aspect) = nullptr;
	ULONGLONG next_try = 0;

	/// The player's size for her; 1 with an add-on that has no such word (it, or her engine, multiplies then).
	double size_set() const { return size && sizes_her ? size() : 1.0; }
	/// Her picture is on the screen now (an add-on before provider API 10 does not say: no).
	bool seen() const
	{
		double at[3];
		return head && head(at) == 1;
	}

	/// Her engine does the rests now (the tokens rest_*): the add-on keeps a pipe of this name while it does
	/// (include/astra_provider.h). Looked for, never read; seldom.
	bool rests() const { return sign(L"\\\\.\\pipe\\astra-provider-rests"); }
	/// ...and takes `player_back`, raised instead of rest_end when he is back while she knocks: she waves to him.
	bool waves() const { return sign(L"\\\\.\\pipe\\astra-provider-player-back"); }
	bool sign(const wchar_t *name) const
	{
		if (!cue)
			return false;
		const HANDLE h = CreateFileW(name, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (h != INVALID_HANDLE_VALUE)
			return CloseHandle(h), true;
		return GetLastError() != ERROR_FILE_NOT_FOUND;
	}

	/// True once the add-on is loaded and its two required functions are found.
	bool bind()
	{
		if (mod)
			return true;
		const ULONGLONG now = GetTickCount64();
		if (now < next_try)
			return false;
		next_try = now + 1000;
		HMODULE m = GetModuleHandleW(L"astra.addon64");
		if (!m)
			return false;
		auto get = [m](auto &fn, const char *name) { fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(m, name)); };
		get(version, "astra_provider_version");
		get(camera, "astra_provider_camera");
		get(camera2, "astra_provider_camera2");
		get(clock, "astra_provider_clock");
		get(draws, "astra_provider_draws");
		get(avatar, "astra_provider_avatar");
		get(visible, "astra_provider_visible");
		get(light, "astra_provider_light");
		get(cue, "astra_provider_cue");
		get(identity, "astra_provider_identity");
		get(engine, "astra_provider_engine");
		get(param, "astra_provider_param");
		get(anchor, "astra_provider_anchor");
		get(carried, "astra_provider_carried");
		get(time, "astra_provider_time");
		get(feet, "astra_provider_feet");
		get(ground, "astra_provider_ground");
		get(touch, "astra_provider_touch");
		get(head, "astra_provider_head");
		get(look, "astra_provider_look");
		get(cut, "astra_provider_cut");
		get(gather, "astra_provider_gather");
		get(size, "astra_provider_size");
		get(sizes_her, "astra_provider_sizes_her");
		get(camera_moved, "astra_provider_camera_moved");
		get(log, "astra_provider_log");
		get(on_present, "astra_provider_on_present");
		get(link_context, "astra_provider_link_context");
		get(link_event, "astra_provider_link_event");
		get(link_quiet, "astra_provider_link_quiet");
		get(link_state, "astra_provider_link_state");
		get(link_tools, "astra_provider_link_tools");
		get(link_take_call, "astra_provider_link_take_call");
		get(link_result, "astra_provider_link_result");
		get(link_world, "astra_provider_link_world");
		if (!camera || !avatar)
			return false;
		mod = m;
		return true;
	}
};
} // namespace astra
