// AstraRED4: Astra in Cyberpunk 2077 (REDengine 4) - the game's half, a RED4ext plugin.
//
// It is a PROVIDER of the astra-reshade add-on (include/astra_provider.h): every frame of the game's Running state,
// on the game's main thread, it reads the game's active camera (CameraSystem) and the player (PlayerSystem's local
// player object), walks Astra beside the player (common/follow.hpp), and hands camera + her placement to
// astra.addon64, loaded by ReShade in the same process. The add-on does the rest: the link to her engine, her picture,
// the re-projection onto the presented camera, the depth test against the game's depth buffer.
//
// The game is reached only through its RTTI, by NAME (CRTTISystem: classes, their script functions), never through
// addresses, so a game patch that keeps the script API keeps this working. Every function is checked against the
// signature it is called with (return type by name, no inputs) before it is called; a mismatch is logged once and
// that input is simply absent (no camera: she is hidden by the add-on after 0.3 s).
//
// Coordinates: REDengine's world is right-handed, Z up, metres (x east, y north). glTF's (the provider API's) is
// right-handed, Y up: gl = (x, z, -y).
//
// AstraRED4.ini beside the plugin (re-read every 2 s, so a running game can be tuned): [camera] FovHorizontal,
// FovScale, Near, Far; [debug] Recon (dump the RTTI the plugin reads into astra-recon.txt at the first frame).

#define _CRT_SECURE_NO_WARNINGS
#include <RED4ext/RED4ext.hpp>
#include <RED4ext/Scripting/Natives/Generated/EInputAction.hpp>
#include <RED4ext/Scripting/Natives/Generated/EInputKey.hpp>
#include <RED4ext/Scripting/Natives/Generated/ent/EntityID.hpp>
#include <RED4ext/Scripting/Natives/Generated/game/StatsObjectID.hpp>
#include <RED4ext/Scripting/Natives/Generated/game/interactions/ChoiceCaptionPart.hpp>
#include <RED4ext/Scripting/Natives/Generated/game/interactions/vis/IVisualizerTimeProvider.hpp>
#include <RED4ext/Scripting/Natives/Generated/game/interactions/vis/DialogChoiceHubs.hpp>
#include <RED4ext/Scripting/Natives/Generated/game/interactions/vis/InteractionChoiceHubData.hpp>
#include <RED4ext/Scripting/Natives/Generated/game/interactions/vis/LootData.hpp>
#include <RED4ext/Scripting/Natives/Generated/game/interactions/vis/VisualizersInfo.hpp>
#include <RED4ext/Scripting/Natives/ScriptGameInstance.hpp>
#include <RED4ext/Scripting/Natives/Transform.hpp>
#include <RED4ext/Scripting/Natives/Generated/WorldTransform.hpp>
#include <RED4ext/Scripting/Natives/Generated/red/ResourceReferenceScriptToken.hpp>
#include <RED4ext/Scripting/Stack.hpp>
#include <RED4ext/Scripting/Utils.hpp>

#include "core.h"
#include "../../common/astra_addon.hpp"
#include "../../common/feet_ground.hpp"
#include "../../common/follow.hpp"
#include "../../common/rest_places.hpp"
#include "../../common/health_rules.hpp"
#include "../../common/link_facts.hpp"
#include "../../common/link_tools.hpp"
#include "../../common/pet_approach.hpp"
#include "../../common/pet_clip.hpp"
#include "../../common/pet_prompt.hpp"
#include "../../common/sun.hpp"
#include "../../common/world_rate.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <initializer_list>
#include <vector>

namespace
{
using namespace RED4ext;

v1::PluginHandle g_handle = nullptr;
const v1::Sdk *g_sdk = nullptr;
std::wstring g_dir; // the plugin's folder, with a trailing backslash
FILE *g_log = nullptr;
int g_log_lines = 0;
astra::Addon g_addon;

void logf(const char *fmt, ...)
{
	if (!g_log || g_log_lines > 5000)
		return;
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	SYSTEMTIME t;
	GetLocalTime(&t);
	fprintf(g_log, "%02d:%02d:%02d.%03d %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, buf);
	fflush(g_log);
	g_log_lines++;
}

// ---- settings (AstraRED4.ini) ----
struct Settings
{
	int fov_horizontal = 0; // GetActiveCameraFOV spans the height (0) or the width (1)
	float fov_scale = 1.0f; // a correction factor on the FOV the game reports
	float near_m = 0.02f;   // measured on 2.5: the ground cuts her legs from below 0.02 (0.015: knees, 0.01: waist)
	float far_m = 0.0f;     // 0: infinite reversed Z
	int recon = 1;
	int follow = 1;         // 0: she stands where she was first put
	float scale = 1.0f;
	int probe = 0;          // write the camera every 100 ms into cam-now.txt (the FOV measurement)
	int ground = 1;         // trace the ground under her
	int foot_ground = 1;    // a ray under each of her feet, for her legs (stairs, a kerb, a slope; 0: she stands on one floor)
	int ride = 1;           // in V's car she sits in the passenger seat (0: hidden while he drives)
	int rest = 1;           // while V's player is away she sits down, lies down, knocks on the screen (common/rest.hpp; 0: never)
	float rest_haste = 1;   // debug: her waits for that this many times shorter
	int rest_only = 0;      // debug: always this one (rest::kind_of)
	int petting = 1;        // the game's prompt over her, by which V pets her on the head (0: never offered)
	int world_time = 1;     // her body slows with the world (a Sandevistan, the scanner): world_rate.hpp (0: never)
	int photo_mode = 1;     // in the photo mode she stays on screen, standing still (0: hidden). The game's own photo
	                        // never has her (it is taken from its render, before ReShade); a Steam or Game Bar shot has
	int cam_data = 0;       // debug: log GetActiveCameraData's raw floats every 2 s
	// her hips above (and ahead of) V's position when he drives: his position in a car is the base of his seat, at the
	// car's floor (0.13 m above the car's origin in the 2026-12-07 log), not his pelvis - her hips put there sank her
	// into the seat with only the top of her head in the window (2026-12-08). V's seated pose is the same
	// in every car, so one offset for all of them; [her] SeatHipsUp / SeatHipsForward. Measured live in a sedan
	// (2026-12-08, shots cp-seat-*): 0.35 up put the top of her head through the roof, 0.20 seats her on the cushion
	// with her head under it; 0.10 forward brings her head from behind the door pillar into the front window
	static constexpr float kSeatHipsUp = 0.20f, kSeatHipsForward = 0.10f;
	float seat_hips_up = kSeatHipsUp, seat_hips_forward = kSeatHipsForward;
	float seat_dx = 0, seat_dy = 0, seat_dz = 0; // debug: her seat moved in the car's frame (right, forward, up)
	float place_ahead = 0;  // debug: > 0 puts her this far ahead of the camera (on the ground there), once per value
	float foot_lift = 0;    // debug: the ground sent under her LEFT foot raised this far (a step where there is none: her leg must take it)
	float set_hour = -1;    // debug: >= 0 sets the game's clock to the next such hour, once per value (the sun at any hour)
	int block_probe = 0;    // debug: log what stands at her spot (rays by collision group, the human navmesh) every 2 s
	int free_spot = 1;      // her spot moved off parked cars and walls (0: she takes her spot whatever stands there)
	int paths = 1;          // her way around a car, a fence, a wall (V's trail, a corner) instead of through it
	// the follow brain's numbers (common/follow.hpp: the Unity foundation's [Follow]): her personal space, how far V
	// may walk off before she comes along, how far she strolls while he stands (Night City's streets: 4, not 5), her
	// top speed
	float keep = 1.6f, follow_start = 3.5f, roam_radius = 4.0f;
	float max_speed = 5.2f; // the pace her fast run is made for: past it her legs only spin faster, so she falls behind a sprinting V
	// V's ordinary pace is a jog, 3.5 m/s: running off is above it (the common 2.5 sent her after him at a run at his
	// every step), and while he has only just set off she walks after him (follow.hpp Player::calm)
	float run_off = 4.5f, calm = 1.6f, jog = 4.0f;
	float crouch_speed = 1.6f; // her top speed while V crouches: a little over his own sneak, 1.5 (at 1.2 she fell 0.3 m further behind every second)
	// the camera handed over at the game's Present instead of at the tick: the camera of the tick this many ticks before
	// the newest (-1: off, the tick hands it over and the add-on picks one by its age). 0, measured 2026-12-06: ticks and
	// Presents alternate 1:1 and the Present comes 1-12 ms after its tick, whose camera IS the presented frame's - with it
	// she held still against a parked truck while the view swayed (0.9 px rms, 2 px at most); the add-on's pick by age
	// (one tick-gap old) took the previous tick's camera or this one's by chance: 9 px rms, jumps of 30-80 px
	int present = 0;
	int present_timing = 0; // debug: log how ticks and Presents interleave (every 10 s)
	// the sun from the game's clock (common/sun.hpp), on the game's own path: Night City's environment
	// (cp2077_master_env_ep1_v006.env, GlobalLightingTrajectoryOverride) says latitude 35, summer, no turn, and a summer's
	// declination is 23.44. The low sun is there to 0.1 degrees; a high one the game turns to the south, 9.7 degrees at noon
	// (68.75 up, not 78.4). Tilt 10.4 meets the disc in 20 sightings from 8:30 to 17:00 (2.51, 2026-12-24) within 0.31
	int sun = 1;            // 0: no sun is sent (her light from the picture, no shadow)
	astra::sun::Path sun_path{ 35, 23.44, 0, 12, 10.4 };
	int moon_shadow = 0;    // Night City's nights are lit by the city, not the moon: no moon shadow
	float sun_hour = -1;    // debug: >= 0 is the clock the sun is computed for, whatever the game's says
	int sun_lit = 0;        // debug: 1 counts her in the sun's light wherever she stands (the sun view is sent: its
	                        // direction can be seen against the game's sun in the sky, under a roof too)
	ULONGLONG read_at = 0;
} g_set;

float ini_float(const wchar_t *sec, const wchar_t *key, float def, const std::wstring &path)
{
	wchar_t buf[64];
	GetPrivateProfileStringW(sec, key, L"", buf, 64, path.c_str());
	if (!buf[0])
		return def;
	return static_cast<float>(_wtof(buf));
}

void read_settings()
{
	const ULONGLONG now = GetTickCount64();
	if (now < g_set.read_at)
		return;
	g_set.read_at = now + 2000;
	const std::wstring p = g_dir + L"AstraRED4.ini";
	g_set.fov_horizontal = static_cast<int>(ini_float(L"camera", L"FovHorizontal", 0, p));
	g_set.fov_scale = ini_float(L"camera", L"FovScale", 1.0f, p);
	g_set.near_m = ini_float(L"camera", L"Near", 0.02f, p);
	g_set.far_m = ini_float(L"camera", L"Far", 0.0f, p);
	g_set.recon = static_cast<int>(ini_float(L"debug", L"Recon", 1, p));
	g_set.follow = static_cast<int>(ini_float(L"her", L"Follow", 1, p));
	g_set.scale = ini_float(L"her", L"Scale", 1.0f, p);
	g_set.probe = static_cast<int>(ini_float(L"debug", L"Probe", 0, p));
	g_set.ground = static_cast<int>(ini_float(L"her", L"Ground", 1, p));
	g_set.foot_ground = static_cast<int>(ini_float(L"her", L"FootGround", 1, p));
	g_set.place_ahead = ini_float(L"debug", L"PlaceAhead", 0, p);
	g_set.foot_lift = ini_float(L"debug", L"FootLift", 0, p);
	g_set.set_hour = ini_float(L"debug", L"SetHour", -1, p);
	g_set.cam_data = static_cast<int>(ini_float(L"debug", L"CamData", 0, p));
	g_set.seat_hips_up = ini_float(L"her", L"SeatHipsUp", Settings::kSeatHipsUp, p);
	g_set.seat_hips_forward = ini_float(L"her", L"SeatHipsForward", Settings::kSeatHipsForward, p);
	g_set.seat_dx = ini_float(L"debug", L"SeatX", 0, p);
	g_set.seat_dy = ini_float(L"debug", L"SeatY", 0, p);
	g_set.seat_dz = ini_float(L"debug", L"SeatZ", 0, p);
	g_set.ride = static_cast<int>(ini_float(L"her", L"Ride", 1, p));
	g_set.block_probe = static_cast<int>(ini_float(L"debug", L"BlockProbe", 0, p));
	g_set.free_spot = static_cast<int>(ini_float(L"her", L"FreeSpot", 1, p));
	g_set.paths = static_cast<int>(ini_float(L"her", L"Paths", 1, p));
	g_set.keep = ini_float(L"her", L"KeepDistance", 1.6f, p);
	g_set.follow_start = ini_float(L"her", L"FollowStart", 3.5f, p);
	g_set.roam_radius = ini_float(L"her", L"RoamRadius", 4.0f, p);
	g_set.max_speed = ini_float(L"her", L"MaxSpeed", 5.2f, p);
	g_set.run_off = ini_float(L"her", L"RunOff", 4.5f, p);
	g_set.calm = ini_float(L"her", L"Calm", 1.6f, p);
	g_set.jog = ini_float(L"her", L"Jog", 4.0f, p);
	g_set.crouch_speed = ini_float(L"her", L"CrouchSpeed", 1.6f, p);
	g_set.present = static_cast<int>(ini_float(L"camera", L"Present", 0, p));
	g_set.present_timing = static_cast<int>(ini_float(L"debug", L"PresentTiming", 0, p));
	g_set.sun = static_cast<int>(ini_float(L"sun", L"Sun", 1, p));
	g_set.sun_path.lat = ini_float(L"sun", L"Latitude", 35, p);
	g_set.sun_path.decl = ini_float(L"sun", L"Declination", 23.44f, p);
	g_set.sun_path.yaw = ini_float(L"sun", L"Yaw", 0, p);
	g_set.sun_path.noon = ini_float(L"sun", L"Noon", 12, p);
	g_set.sun_path.tilt = ini_float(L"sun", L"Tilt", 10.4f, p);
	g_set.moon_shadow = static_cast<int>(ini_float(L"sun", L"MoonShadow", 0, p));
	g_set.sun_hour = ini_float(L"sun", L"Hour", -1, p);
	g_set.sun_lit = static_cast<int>(ini_float(L"sun", L"Lit", 0, p));
	g_set.photo_mode = static_cast<int>(ini_float(L"her", L"PhotoMode", 1, p));
	g_set.world_time = static_cast<int>(ini_float(L"her", L"WorldTime", 1, p));
	g_set.petting = static_cast<int>(ini_float(L"her", L"Petting", 1, p));
	g_set.rest = static_cast<int>(ini_float(L"her", L"Rest", 1, p));
	g_set.rest_haste = std::clamp(ini_float(L"debug", L"RestHaste", 1, p), 1.0f, 30.0f);
	g_set.rest_only = static_cast<int>(ini_float(L"debug", L"RestOnly", 0, p));
}

// ---- RTTI helpers ----
std::string type_name(rtti::IType *t)
{
	if (!t)
		return "void";
	const char *s = t->GetName().ToString();
	return s ? s : "?";
}

void dump_func(FILE *f, CBaseFunction *fn, bool is_static)
{
	std::string line = is_static ? "   static " : "   ";
	line += fn->shortName.ToString() ? fn->shortName.ToString() : "?";
	line += "(";
	for (uint32_t i = 0; i < fn->params.size(); i++)
	{
		auto p = fn->params[i];
		if (i)
			line += ", ";
		if (p->flags.isOut)
			line += "out ";
		line += p->name.ToString() ? p->name.ToString() : "?";
		line += ": " + type_name(p->type);
	}
	line += ") -> ";
	line += fn->returnType ? type_name(fn->returnType->type) : "void";
	if (fn->flags.isNative)
		line += "  [native]";
	fprintf(f, "%s\n", line.c_str());
}

void dump_class(FILE *f, const char *name, bool parents)
{
	auto rtti = CRTTISystem::Get();
	CClass *cls = rtti->GetClass(name);
	if (!cls)
	{
		const CName script = rtti->ConvertScriptToNativeName(name);
		cls = rtti->GetClass(script);
	}
	if (!cls)
	{
		fprintf(f, "== %s: no such class\n", name);
		return;
	}
	for (CClass *c = cls; c; c = c->parent)
	{
		fprintf(f, "== %s\n", c->name.ToString());
		for (auto p : c->props)
			fprintf(f, "   prop %s: %s\n", p->name.ToString(), type_name(p->type).c_str());
		for (auto fn : c->funcs)
			dump_func(f, fn, false);
		for (auto fn : c->staticFuncs)
			dump_func(f, fn, true);
		if (!parents)
			break;
	}
}

bool has_any(const char *s, const char *const *words)
{
	if (!s)
		return false;
	for (; *words; words++)
		if (strstr(s, *words))
			return true;
	return false;
}

std::vector<std::string> split_list(const std::wstring &w)
{
	std::vector<std::string> out;
	std::string cur;
	for (wchar_t c : w)
	{
		if (c == L',')
		{
			if (!cur.empty())
				out.push_back(cur);
			cur.clear();
		}
		else if (c != L' ')
			cur.push_back(static_cast<char>(c));
	}
	if (!cur.empty())
		out.push_back(cur);
	return out;
}

void recon2()
{
	static std::wstring said_words, said_classes;
	const std::wstring path = g_dir + L"AstraRED4.ini";
	wchar_t wbuf[2048], cbuf[2048];
	GetPrivateProfileStringW(L"debug", L"ReconWords", L"", wbuf, 2048, path.c_str());
	GetPrivateProfileStringW(L"debug", L"ReconClasses", L"", cbuf, 2048, path.c_str());
	if (said_words == wbuf && said_classes == cbuf)
		return;
	said_words = wbuf, said_classes = cbuf;
	FILE *f = _wfopen((g_dir + L"astra-recon2.txt").c_str(), L"w");
	if (!f)
		return;
	auto rtti = CRTTISystem::Get();
	const auto words = split_list(wbuf);
	auto match = [&](const char *s) {
		if (!s)
			return false;
		for (auto &w : words)
			if (strstr(s, w.c_str()))
				return true;
		return false;
	};
	if (!words.empty())
	{
		fprintf(f, "#### types (an enum with its values)\n");
		rtti->types.for_each([&](const CName &n, rtti::IType *&t) {
			if (!match(n.ToString()))
				return;
			fprintf(f, "%s\n", n.ToString());
			if (t && t->GetType() == rtti::ERTTIType::Enum)
			{
				const CEnum *e = static_cast<const CEnum *>(t);
				for (uint32_t i = 0; i < e->hashList.size() && i < e->valueList.size(); i++)
					fprintf(f, "   %s = %lld\n", e->hashList[i].ToString() ? e->hashList[i].ToString() : "?", static_cast<long long>(e->valueList[i]));
			}
		});
		fprintf(f, "#### global functions\n");
		rtti->funcs.for_each([&](const CName &n, CGlobalFunction *&fn) {
			if (fn && match(n.ToString()))
				dump_func(f, fn, false);
		});
	}
	fprintf(f, "#### classes\n");
	for (auto &c : split_list(cbuf))
		dump_class(f, c.c_str(), false);
	fclose(f);
	logf("recon2 written");
}

void recon()
{
	FILE *f = _wfopen((g_dir + L"astra-recon.txt").c_str(), L"w");
	if (!f)
		return;
	auto rtti = CRTTISystem::Get();
	static const char *const kWords[] = { "Camera", "Weather", "TimeSystem", "PhotoMode", "SpatialQueries", "PlayerSystem",
		"Sun", "Loading", "Pause", "Braindance", nullptr };
	fprintf(f, "#### types whose name has a keyword\n");
	rtti->types.for_each([&](const CName &n, rtti::IType *&) {
		const char *s = n.ToString();
		if (has_any(s, kWords))
			fprintf(f, "%s\n", s);
	});
	static const char *const kGlobals[] = { "GetPlayer", "Camera", "IsPaused", "Weather", nullptr };
	fprintf(f, "#### global functions\n");
	rtti->funcs.for_each([&](const CName &n, CGlobalFunction *&fn) {
		const char *s = n.ToString();
		if (has_any(s, kGlobals) && fn)
			dump_func(f, fn, false);
	});
	fprintf(f, "#### classes\n");
	static const char *const kClasses[] = { "gameCameraSystem", "gameICameraSystem", "cpPlayerSystem", "gameTimeSystem",
		"gameWeatherSystem", "gameSpatialQueriesSystem", "entBaseCameraComponent", "gameCameraComponent",
		"gameFPPCameraComponent", "gameTPPCameraComponent", "worldWeatherScriptInterface", "gamePhotoModeSystem",
		"gameIGameSystem", "ScriptGameInstance", "gameuiGameSystemUI", "inkISystemRequestsHandler", "gameBlackboardSystem",
		"worldRuntimeInfo", "vehicleBaseObject", "worldWeatherScriptInterface", "gameIBlackboard", nullptr };
	for (const char *const *c = kClasses; *c; c++)
		dump_class(f, *c, false);
	dump_class(f, "PlayerPuppet", true);
	fclose(f);
	logf("recon written");
}

CClass *find_class(const char *name)
{
	auto rtti = CRTTISystem::Get();
	CClass *c = rtti->GetClass(name);
	if (!c)
		c = rtti->GetClass(rtti->ConvertScriptToNativeName(name));
	return c;
}

IScriptable *game_system(const char *const *names)
{
	auto engine = CGameEngine::Get();
	if (!engine || !engine->framework || !engine->framework->gameInstance)
		return nullptr;
	auto rtti = CRTTISystem::Get();
	for (; *names; names++)
	{
		rtti::IType *t = rtti->GetType(*names);
		if (!t)
			continue;
		IScriptable *s = engine->framework->gameInstance->GetSystem(t);
		if (s)
			return s;
	}
	return nullptr;
}

// A function of `cls` (or its parents) with no parameters that returns `ret` (by name, or a prefix ending in ':').
CBaseFunction *getter(CClass *cls, const char *name, const char *ret)
{
	if (!cls)
		return nullptr;
	CBaseFunction *fn = cls->GetFunction(name);
	if (!fn)
		return nullptr;
	if (fn->params.size() != 0 || !fn->returnType)
		return nullptr;
	const std::string t = type_name(fn->returnType->type);
	const size_t n = strlen(ret);
	const bool prefix = n && ret[n - 1] == ':';
	if (prefix ? t.compare(0, n, ret) != 0 : t != ret)
		return nullptr;
	return fn;
}

template <class T>
bool call(IScriptable *self, CBaseFunction *fn, T *out)
{
	if (!self || !fn)
		return false;
	StackArgs_t args;
	return ExecuteFunction(self, fn, out, args);
}

// A function of `cls` (or its parents) with ONE parameter of type `arg` it writes into (the native fills the reference:
// CameraSystem.GetActiveCameraWorldTransform(transform: Transform) -> Bool), returning Bool.
CBaseFunction *filler(CClass *cls, const char *name, const char *arg)
{
	if (!cls)
		return nullptr;
	CBaseFunction *fn = cls->GetFunction(name);
	if (!fn || fn->params.size() != 1 || type_name(fn->params[0]->type) != arg)
		return nullptr;
	if (fn->returnType && type_name(fn->returnType->type) != "Bool")
		return nullptr;
	return fn;
}

template <class T>
bool fill(IScriptable *self, CBaseFunction *fn, T *out)
{
	if (!self || !fn)
		return false;
	StackArgs_t args;
	args.emplace_back(fn->params[0]->type, out);
	bool ok = false;
	if (!ExecuteFunction(self, fn, fn->returnType ? &ok : nullptr, args))
		return false;
	return fn->returnType ? ok : true;
}

// Call `fn` with arguments given as pointers to values of its parameters' types (out ones are written through).
bool invoke(IScriptable *self, CBaseFunction *fn, void *ret, std::initializer_list<void *> argv)
{
	if (!fn || argv.size() != fn->params.size())
		return false;
	StackArgs_t args;
	uint32_t i = 0;
	for (void *v : argv)
		args.emplace_back(fn->params[i++]->type, v);
	return ExecuteFunction(self, fn, ret, args);
}

/// A script function registered globally (a global, or a class's static: VehicleComponent.IsSlotOccupied) found by its
/// short name AND its parameters' type names - overloads share the short name.
CBaseFunction *find_global(const char *short_name, std::initializer_list<const char *> param_types)
{
	CBaseFunction *found = nullptr;
	CRTTISystem::Get()->funcs.for_each([&](const CName &, CGlobalFunction *&fn) {
		if (found || !fn)
			return;
		const char *sn = fn->shortName.ToString();
		if (!sn || std::strcmp(sn, short_name) != 0 || fn->params.size() != param_types.size())
			return;
		uint32_t i = 0;
		for (const char *t : param_types)
		{
			const char *pn = fn->params[i++]->type->GetName().ToString();
			if (!pn || std::strcmp(pn, t) != 0)
				return;
		}
		found = fn;
	});
	return found;
}

/// A native static of a class (ScriptGameInstance.GetNavigationSystem) - those are not among the global functions.
CBaseFunction *find_class_static(const char *cls_name, const char *short_name)
{
	CClass *cls = CRTTISystem::Get()->GetClass(cls_name);
	if (!cls)
		return nullptr;
	for (auto fn : cls->staticFuncs)
	{
		const char *sn = fn ? fn->shortName.ToString() : nullptr;
		if (sn && std::strcmp(sn, short_name) == 0)
			return fn;
	}
	return nullptr;
}

/// Is the car's front passenger seat taken (a companion of the quest, a hitchhiker)? Then she is not in the car.
bool front_passenger_taken(IScriptable *vehicle)
{
	static CBaseFunction *slot_fn = nullptr, *occupied_fn = nullptr, *id_fn = nullptr;
	static bool looked = false;
	if (!looked)
	{
		looked = true;
		slot_fn = find_global("GetFrontPassengerSlotName", {});
		occupied_fn = find_global("IsSlotOccupied", { "ScriptGameInstance", "entEntityID", "CName" });
		id_fn = getter(vehicle->GetType(), "GetEntityID", "entEntityID");
		logf("passenger seat check: slot name %p, occupied %p, entity id %p", slot_fn, occupied_fn, id_fn);
	}
	if (!slot_fn || !occupied_fn || !id_fn)
		return false;
	CName slot;
	StackArgs_t none;
	if (!ExecuteFunction(static_cast<IScriptable *>(nullptr), slot_fn, &slot, none))
		return false;
	ent::EntityID id{};
	if (!call(vehicle, id_fn, &id))
		return false;
	ScriptGameInstance gi;
	bool taken = false;
	if (!invoke(nullptr, occupied_fn, &taken, { &gi, &id, &slot }))
		return false;
	return taken;
}

// ---- maths ----
struct V3
{
	double x, y, z;
};

V3 rotate(const Quaternion &q, V3 v)
{
	// v' = v + w t + q x t, t = 2 q x v
	const double qx = q.i, qy = q.j, qz = q.k, qw = q.r;
	const double tx = 2 * (qy * v.z - qz * v.y), ty = 2 * (qz * v.x - qx * v.z), tz = 2 * (qx * v.y - qy * v.x);
	return { v.x + qw * tx + (qy * tz - qz * ty), v.y + qw * ty + (qz * tx - qx * tz), v.z + qw * tz + (qx * ty - qy * tx) };
}

void to_gl(V3 r, double out[3])
{
	out[0] = r.x, out[1] = r.z, out[2] = -r.y;
}
void to_gl(V3 r, float out[3])
{
	out[0] = static_cast<float>(r.x), out[1] = static_cast<float>(r.z), out[2] = static_cast<float>(-r.y);
}

// ---- the frame ----
struct Bound
{
	CClass *cam_cls = nullptr, *player_sys_cls = nullptr, *time_cls = nullptr;
	CBaseFunction *cam_transform = nullptr, *cam_fov = nullptr, *player_obj = nullptr, *paused = nullptr;
	CBaseFunction *game_stamp = nullptr, *sim_time = nullptr, *game_time = nullptr;
	CBaseFunction *raycast = nullptr;
	bool cam_tried = false, player_tried = false, time_tried = false, sq_tried = false;
} g_b;

astra::follow::Her g_her;
astra::follow::Sized g_size; // her size as the player set it in Astra
/// What her body is drawn at: the game's own size of her times the player's.
double her_scale() { return g_set.scale * g_size.now; }
astra::follow::PuffsSeen g_puffs; // her teleport's puffs the engine was told of
double g_ground = NAN;
ULONGLONG g_ground_at = 0;
astra::follow::Motion g_motion;
astra::follow::Trail g_trail; // where V walked: a way around for her
ULONGLONG g_status_at = 0;
// The tick's clock (seconds) last tick: the game's simulation time, else the performance counter (tick_clock).
double g_last_clock = -1;
bool g_last_clock_sim = false;
bool g_identity_sent = false, g_recon_done = false;
int g_visible = -1;

// ---- the camera at presentation ([camera] Present) ----
// The tick runs on the game's main thread; the frame whose camera it read is presented later, on the render thread.
// The add-on's own pick (the newest camera at least one tick-gap old) depends on WHEN in the gap the Present lands, so
// a Present near the gap's edge got the camera of one tick or of the next by chance: she shook against the world while
// the camera turned (2026-12-06). With [camera] Present = k the tick only keeps its camera, and the Present
// callback hands over the one k ticks before the newest, so every Present gets a camera by COUNT.
struct TickCam
{
	unsigned long long tick = 0;
	LONGLONG at = 0; // QueryPerformanceCounter
	double eye[3] = {};
	float fwd[3] = {}, up[3] = {}, fov = 0, near_m = 0, far_m = 0;
	int fov_horizontal = 0;
};
constexpr int kTickCams = 8;
SRWLOCK g_cam_lock = SRWLOCK_INIT;
TickCam g_tick_cams[kTickCams];
unsigned long long g_tick_n = 0;            // ticks that kept a camera (under g_cam_lock)
std::atomic<int> g_present_k{ -1 };         // the mode the Present callback works in
std::atomic<unsigned long long> g_cam_frame{ 0 }; // the provider's camera frame counter, either thread
bool g_present_on = false;                  // the callback is registered (main thread)
LONGLONG g_qpf = 0;
// what the callback saw since the last report (main thread reads and resets)
std::atomic<long long> g_pt_presents{ 0 }, g_pt_ticks[4] = {}, g_pt_phase_sum{ 0 }, g_pt_phase_min{ 1LL << 40 }, g_pt_phase_max{ 0 },
	g_pt_sent{ 0 }, g_pt_stale{ 0 };
unsigned long long g_pt_last_n = 0; // render thread only

void on_present(void *)
{
	LARGE_INTEGER q;
	QueryPerformanceCounter(&q);
	TickCam c;
	unsigned long long n;
	LONGLONG newest_at = 0;
	const int k = g_present_k.load();
	bool have = false;
	AcquireSRWLockShared(&g_cam_lock);
	n = g_tick_n;
	if (n)
		newest_at = g_tick_cams[(n - 1) % kTickCams].at;
	if (k >= 0 && k < kTickCams - 1 && n > static_cast<unsigned long long>(k))
	{
		c = g_tick_cams[(n - 1 - k) % kTickCams];
		have = true;
	}
	ReleaseSRWLockShared(&g_cam_lock);
	const unsigned long long since = n - g_pt_last_n;
	g_pt_last_n = n;
	g_pt_presents++;
	g_pt_ticks[since > 3 ? 3 : since]++;
	if (n && g_qpf)
	{
		const long long us = (q.QuadPart - newest_at) * 1000000 / g_qpf;
		g_pt_phase_sum += us;
		long long v = g_pt_phase_min.load();
		while (us < v && !g_pt_phase_min.compare_exchange_weak(v, us)) {}
		v = g_pt_phase_max.load();
		while (us > v && !g_pt_phase_max.compare_exchange_weak(v, us)) {}
	}
	if (!have || !g_addon.camera2)
		return;
	// a camera from before a pause or a load is no frame's: the add-on hides her when cameras stop
	if (g_qpf && (q.QuadPart - c.at) * 1000 / g_qpf > 250)
	{
		g_pt_stale++;
		return;
	}
	g_addon.camera2(++g_cam_frame, c.eye, c.fwd, c.up, c.fov, c.fov_horizontal, 0.0f, c.near_m, c.far_m);
	g_pt_sent++;
}

/// The callback on (Present >= 0, or the timing log) or off, as the settings say (main thread).
void present_mode(bool bound)
{
	g_present_k = g_set.present;
	const bool want = bound && g_addon.on_present && (g_set.present >= 0 || g_set.present_timing);
	if (want == g_present_on)
		return;
	if (!g_qpf)
	{
		LARGE_INTEGER f;
		QueryPerformanceFrequency(&f);
		g_qpf = f.QuadPart;
	}
	g_addon.on_present(want ? &on_present : nullptr, nullptr);
	g_present_on = want;
	logf(want ? "the Present callback is on: the camera %s" : "the Present callback is off: the tick hands the camera over",
		g_set.present >= 0 ? "of the tick before the newest by [camera] Present" : "still from the tick (timing only)");
}

/// The game's picture, width over height, as its window is now; looked at once a second.
double picture_aspect(ULONGLONG now_ms)
{
	static double aspect = 16.0 / 9.0;
	static HWND window = nullptr;
	static ULONGLONG next = 0;
	if (now_ms < next)
		return aspect;
	next = now_ms + 1000;
	const HWND front = GetForegroundWindow();
	DWORD of = 0;
	if (front && GetWindowThreadProcessId(front, &of) && of == GetCurrentProcessId())
		window = front;
	RECT r{};
	if (window && GetClientRect(window, &r) && r.right > 200 && r.bottom > 200)
		aspect = double(r.right) / r.bottom;
	return aspect;
}

/// The game's camera for this tick: handed over now, or kept for the Present callback ([camera] Present).
void send_camera(const double eye[3], const float fwd[3], const float up[3], float fov)
{
	if (g_present_on && g_set.present >= 0)
	{
		LARGE_INTEGER q;
		QueryPerformanceCounter(&q);
		AcquireSRWLockExclusive(&g_cam_lock);
		TickCam &c = g_tick_cams[g_tick_n % kTickCams];
		c.tick = g_tick_n;
		c.at = q.QuadPart;
		std::copy(eye, eye + 3, c.eye);
		std::copy(fwd, fwd + 3, c.fwd);
		std::copy(up, up + 3, c.up);
		c.fov = fov, c.fov_horizontal = g_set.fov_horizontal, c.near_m = g_set.near_m, c.far_m = g_set.far_m;
		g_tick_n++;
		ReleaseSRWLockExclusive(&g_cam_lock);
		return;
	}
	if (g_present_on)
	{
		// timing only: the tick's moment is still what the Present phase is measured from
		LARGE_INTEGER q;
		QueryPerformanceCounter(&q);
		AcquireSRWLockExclusive(&g_cam_lock);
		g_tick_cams[g_tick_n % kTickCams].at = q.QuadPart;
		g_tick_n++;
		ReleaseSRWLockExclusive(&g_cam_lock);
	}
	if (g_addon.camera2)
		g_addon.camera2(++g_cam_frame, eye, fwd, up, fov, g_set.fov_horizontal, 0.0f, g_set.near_m, g_set.far_m);
	else
		g_addon.camera(++g_cam_frame, eye, fwd, up, fov, g_set.fov_horizontal, 0.0f, g_set.near_m);
}

/// Every 10 s while the callback is on: how ticks and Presents interleave.
void present_report()
{
	static ULONGLONG at = 0;
	const ULONGLONG now = GetTickCount64();
	if (!g_present_on || !g_set.present_timing || now < at)
		return;
	at = now + 10000;
	const long long n = g_pt_presents.exchange(0);
	if (!n)
		return;
	const long long t0 = g_pt_ticks[0].exchange(0), t1 = g_pt_ticks[1].exchange(0), t2 = g_pt_ticks[2].exchange(0), t3 = g_pt_ticks[3].exchange(0);
	const long long sum = g_pt_phase_sum.exchange(0), mn = g_pt_phase_min.exchange(1LL << 40), mx = g_pt_phase_max.exchange(0);
	logf("presents %lld in 10 s: ticks between two presents 0:%lld 1:%lld 2:%lld 3+:%lld | the present comes %.1f ms after the newest "
	     "tick (%.1f..%.1f) | cameras handed over %lld, stale %lld (Present %d)",
		n, t0, t1, t2, t3, sum / 1000.0 / n, mn / 1000.0, mx / 1000.0, g_pt_sent.exchange(0), g_pt_stale.exchange(0), g_set.present);
}

void set_visible(int v)
{
	if (v == g_visible)
		return;
	g_visible = v;
	if (g_addon.visible)
		g_addon.visible(v);
	logf("visible %d", v);
}

// Her teleport in a puff of smoke: the tokens her puffs ask for since the last call, told to her engine (her animation
// set throws the smoke: astra-companion's teleport_* rows). Every tick she is shown, in the car seat too.
void raise_her_puffs()
{
	astra::rest::raise_rests(g_her.rest, [](const char *token) {
		if (g_addon.cue)
			g_addon.cue("trigger", token);
		logf("her rest: %s at (%.2f %.2f %.2f) yaw %.0f, he has been away %.0f s", token, g_her.x, g_her.y, g_her.z, g_her.yaw, g_her.rest.away_for);
	});
	astra::follow::raise_puffs(g_her, g_puffs, [](const char *token) {
		if (g_addon.cue)
			g_addon.cue("trigger", token);
		logf("her teleport: %s at (%.2f %.2f %.2f)", token, g_her.x, g_her.y, g_her.z);
	});
}

// How fast the game's world runs, told to the add-on when it changes: the simulation clock against the wall over a
// quarter second (common/world_rate.hpp) - 0.15-0.41 while the scanner is up (measured 2026-12-08), lower under a
// Sandevistan. Her body slows with it, her voice does not. `shown`: she is in the world this tick; a hidden tick, a
// still world (a pause, a load, the photo mode) is her own time again.
void say_world_rate(bool shown, uint64_t sim_ticks)
{
	static astra::world_rate::Rate rate;
	static float said = astra::world_rate::Rate::kOwn;
	if (!g_addon.time || !g_b.sim_time)
		return;
	LARGE_INTEGER q, f;
	QueryPerformanceCounter(&q);
	QueryPerformanceFrequency(&f);
	const float s = rate.tick(double(q.QuadPart) / double(f.QuadPart), double(sim_ticks) / 1e7, shown && g_set.world_time && sim_ticks != 0);
	if ((s != s && said != said) || s == said)
		return;
	said = s;
	g_addon.time(s);
	static int lines = 0;
	if (lines++ < 200)
	{
		if (s != s)
			logf("the world runs at its own rate: her body too");
		else
			logf("the world runs at %.2f: her body with it", s);
	}
}

// The ground under (x, y): a ray down through the Static collision group, from above the higher of her and his feet
// to below the lower. A hit higher than a step above both his feet and hers is a car roof, a table, a crate - not hers
// (NaN); one at her own feet is the stair she stands on, however far down it he is already.
double trace_ground(IScriptable *sq, double x, double y, double her_z, double his_z)
{
	if (!sq || !g_b.raycast)
		return NAN;
	Vector4 a{ static_cast<float>(x), static_cast<float>(y), static_cast<float>(std::max(her_z, his_z) + 1.0), 1.0f };
	Vector4 b{ static_cast<float>(x), static_cast<float>(y), static_cast<float>(std::min(her_z, his_z) - 3.0), 1.0f };
	static const char *const kGroups[] = { "Static", "Terrain" };
	double best = NAN;
	for (const char *gname : kGroups)
	{
		CName group(gname);
		bool static_only = true, dynamic_only = false, hit = false;
		alignas(16) uint8_t res[0x80]{};
		if (!invoke(sq, g_b.raycast, &hit, { &a, &b, &group, res, &static_only, &dynamic_only }) || !hit)
			continue;
		const float z = reinterpret_cast<const Vector3 *>(res)->Z;
		if (z > his_z + 0.5 && z > her_z + 0.3)
			continue;
		if (std::isnan(best) || z > best)
			best = z;
	}
	return best;
}

// The ground under one of her feet (x, y, z: her ankle in the game's world): a ray down through the Static and Terrain
// groups from half a metre above it to most of a metre below; the highest hit that can be under her foot
// (feet::under_her: not a railing, a bench, a car's bonnet over it), with its normal. False: nothing found.
bool trace_foot(IScriptable *sq, const astra::feet::Game &f, double her_z, astra::feet::Ground &g)
{
	if (!sq || !g_b.raycast)
		return false;
	Vector4 a{ static_cast<float>(f.x), static_cast<float>(f.y), static_cast<float>(f.z + 0.5), 1.0f };
	Vector4 b{ static_cast<float>(f.x), static_cast<float>(f.y), static_cast<float>(f.z - 0.8), 1.0f };
	static const char *const kGroups[] = { "Static", "Terrain" };
	bool found = false;
	for (const char *gname : kGroups)
	{
		CName group(gname);
		bool static_only = true, dynamic_only = false, hit = false;
		alignas(16) uint8_t res[0x80]{};
		if (!invoke(sq, g_b.raycast, &hit, { &a, &b, &group, res, &static_only, &dynamic_only }) || !hit)
			continue;
		// physicsTraceResult: the point at 0x00, the surface normal at 0x0C
		const Vector3 p = *reinterpret_cast<const Vector3 *>(res);
		if (!astra::feet::under_her(p.Z, her_z) || (found && p.Z <= g.at.z))
			continue;
		const Vector3 n = *reinterpret_cast<const Vector3 *>(res + 0x0C);
		g.at = { p.X, p.Y, p.Z };
		g.up = { n.X, n.Y, n.Z };
		found = true;
	}
	return found;
}

// The ground under her feet for her legs (provider API 6, common/feet_ground.hpp): a ray down under each foot, about 30
// times a second - while she stands on them (the seat's branch never comes here). An add-on before API 6 has neither
// call: she stands on one floor at her placement, as before.
void send_feet_ground(IScriptable *sq, ULONGLONG now_ms)
{
	if (!g_set.ground || !g_set.foot_ground || !g_her.placed || !g_addon.feet || !g_addon.ground)
		return;
	static astra::feet::Pace pace;
	astra::feet::hand_off(
		pace, now_ms, { g_her.x, g_her.y, g_her.z }, her_scale(), g_set.foot_lift, g_addon.feet,
		[&](int, const astra::feet::Game &f, astra::feet::Ground &g) { return trace_foot(sq, f, g_her.z, g); },
		g_addon.ground, [](const char *fmt, auto... a) { logf(fmt, a...); });
}

// ---- her spot: free of parked cars and walls ----
// The human navmesh's point nearest (x, y, z) within `radius` (the navigation system's
// FindPointInSphereOnlyHumanNavmesh): false - none there (inside a wall, a building, a fence). ok=false: the query
// could not be made.
bool nav_find_point(double x, double y, double z, float radius, Vector4 &pt, bool &ok)
{
	ok = false;
	static CBaseFunction *nav_get = nullptr, *find_pt = nullptr;
	static bool looked = false;
	if (!looked)
	{
		looked = true;
		nav_get = find_global("GetNavigationSystem", { "ScriptGameInstance" });
		if (!nav_get)
			nav_get = find_class_static("ScriptGameInstance", "GetNavigationSystem");
		logf("navigation system getter %p", nav_get);
	}
	if (!nav_get)
		return false;
	ScriptGameInstance gi;
	Handle<IScriptable> nav;
	if (!invoke(nullptr, nav_get, &nav, { &gi }) || !nav)
		return false;
	if (!find_pt)
	{
		CBaseFunction *fn = nav->GetType()->GetFunction("FindPointInSphereOnlyHumanNavmesh");
		if (fn && fn->params.size() == 4 && fn->returnType &&
			type_name(fn->returnType->type) == "worldNavigationScriptFindPointResult")
			find_pt = fn;
		logf("FindPointInSphereOnlyHumanNavmesh %p (%s)", find_pt, nav->GetType()->name.ToString());
		if (!find_pt)
			return false;
	}
	Vector4 c{ static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), 1.0f };
	int32_t agent = 0; // NavGenAgentSize::Human
	bool detail = true;
	alignas(16) uint8_t res[0x20]{}; // status (worldNavigationRequestStatus, 0: OK) at 0, the point at 0x10
	if (!invoke(nav.GetPtr(), find_pt, res, { &c, &radius, &agent, &detail }))
		return false;
	ok = true;
	pt = *reinterpret_cast<const Vector4 *>(res + 0x10);
	return *reinterpret_cast<const int32_t *>(res) == 0;
}

// A car (any vehicle) standing at (x, y): a ray down through the Vehicle collision group from above a van's roof to her
// ankles (measured 2026-12-06: a parked car's roof 1.49 m over the road; the navmesh runs on under a car).
// `round`: how far round her it looks (her shoulders).
bool car_at(IScriptable *sq, double x, double y, double z, double round = 0.3)
{
	if (!sq || !g_b.raycast)
		return false;
	// her centre and four points her shoulders' width around it: one ray at the centre let her stand 6 cm off a door,
	// half of her inside it
	static const double kAround[][2] = { { 0, 0 }, { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	CName group("Vehicle");
	for (const auto &o : kAround)
	{
		const float px = static_cast<float>(x + o[0] * round), py = static_cast<float>(y + o[1] * round);
		Vector4 a{ px, py, static_cast<float>(z + 3.0), 1.0f };
		Vector4 b{ px, py, static_cast<float>(z + 0.15), 1.0f };
		bool static_only = false, dynamic_only = false, hit = false;
		alignas(16) uint8_t res[0x80]{};
		if (invoke(sq, g_b.raycast, &hit, { &a, &b, &group, res, &static_only, &dynamic_only }) && hit)
			return true;
	}
	return false;
}

// Is the straight way from (x0, y0, z0) to (x1, y1, z1) clear for her? Two rays along it, at her knees and her chest
// above each end's feet (so a ray climbs a stair or a slope with her), through the Static group (walls, fences, a
// lamp post) and the Vehicle group (a parked car: the navmesh runs on under it, so only a ray sees it). The Terrain
// group is left out: a rise of the ground between is not a wall.
bool line_clear(IScriptable *sq, double x0, double y0, double z0, double x1, double y1, double z1)
{
	if (!sq || !g_b.raycast)
		return true;
	static const double kHeights[] = { 0.5, 1.2 };
	static const struct
	{
		const char *name;
		bool static_only;
	} kGroups[] = { { "Static", true }, { "Vehicle", false } };
	for (double h : kHeights)
	{
		Vector4 a{ static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(z0 + h), 1.0f };
		Vector4 b{ static_cast<float>(x1), static_cast<float>(y1), static_cast<float>(z1 + h), 1.0f };
		for (const auto &g : kGroups)
		{
			CName group(g.name);
			bool static_only = g.static_only, dynamic_only = false, hit = false;
			alignas(16) uint8_t res[0x80]{};
			if (invoke(sq, g_b.raycast, &hit, { &a, &b, &group, res, &static_only, &dynamic_only }) && hit)
				return false;
		}
	}
	return true;
}

// What a line of hers meets (common/rest_places.hpp): her floor is the Static and Terrain groups, what is in her way the
// Static and Vehicle ones, a wall to lean on the Static alone.
astra::rest::Hit rest_line(IScriptable *sq, const astra::rest::Ray &r)
{
	astra::rest::Hit out;
	const char *groups[2] = { "Static", r.what == r.Floor ? "Terrain" : r.what == r.Body ? "Vehicle" : nullptr };
	Vector4 a{ static_cast<float>(r.ax), static_cast<float>(r.ay), static_cast<float>(r.az), 1.0f };
	Vector4 b{ static_cast<float>(r.bx), static_cast<float>(r.by), static_cast<float>(r.bz), 1.0f };
	double nearest = 1e9;
	for (const char *name : groups)
	{
		if (!name)
			continue;
		CName group(name);
		bool static_only = strcmp(name, "Vehicle") != 0, dynamic_only = false, hit = false;
		alignas(16) uint8_t res[0x80]{};
		if (!invoke(sq, g_b.raycast, &hit, { &a, &b, &group, res, &static_only, &dynamic_only }) || !hit)
			continue;
		const Vector3 at = *reinterpret_cast<const Vector3 *>(res);
		const double d = std::hypot(at.X - r.ax, at.Y - r.ay, at.Z - r.az);
		if (d < nearest)
			nearest = d, out = { true, at.X, at.Y, at.Z };
	}
	return out;
}

// A rest of hers is due: a place for it, some lines a tick.
void rest_look(IScriptable *sq, const astra::follow::Player &p)
{
	constexpr int kLinesATick = 32;
	static astra::rest::Finder finder;
	static double worst_ms = 0;
	static int said = 0;
	const bool looked = g_her.rest.phase == astra::rest::Phase::Look;
	if (!looked && !finder.wants(g_her, p))
		return;
	LARGE_INTEGER q0, q1, qf;
	QueryPerformanceCounter(&q0);
	for (int left = kLinesATick; left > 0 && finder.wants(g_her, p);)
	{
		astra::rest::Hit h[kLinesATick];
		int n = 0;
		for (const auto &r : finder.search().asked())
			if (n < left)
				h[n++] = rest_line(sq, r);
		finder.search().answer(h, static_cast<size_t>(n));
		left -= n;
	}
	QueryPerformanceCounter(&q1);
	QueryPerformanceFrequency(&qf);
	worst_ms = std::max(worst_ms, double(q1.QuadPart - q0.QuadPart) * 1000.0 / double(qf.QuadPart));
	if (g_her.rest.phase == astra::rest::Phase::Look || said++ >= 200)
		return;
	const auto &r = g_her.rest;
	if (r.phase == astra::rest::Phase::Walk)
		logf("her rest: %s at (%.2f %.2f %.2f) yaw %.0f, %.1f m to go%s; %zu lines, %.2f ms a tick at most", r.to.kind == astra::rest::Kind::Stand ? "a stroll" : astra::rest::token(r.to.kind), r.to.x, r.to.y, r.to.z,
			r.to.yaw, std::hypot(r.to.x - g_her.x, r.to.y - g_her.y), r.to.round ? " round him" : "", finder.search().cast(), worst_ms);
	else
		logf("her rest: no place for %s; %zu lines, %.2f ms a tick at most", r.looks_for == astra::rest::Kind::Camera ? "a visit" : r.looks_for == astra::rest::Kind::Stand ? "a stroll" : "a rest",
			finder.search().cast(), worst_ms);
	worst_ms = 0;
}

// Is the human navmesh under (x, y, z) - within 0.35 m of it? ok=false: no navigation system to ask.
bool on_navmesh(double x, double y, double z, bool &ok, double within = 0.35)
{
	Vector4 pt{};
	const bool on = nav_find_point(x, y, z, 1.0f, pt, ok);
	return ok && on && std::hypot(pt.X - x, pt.Y - y) < within;
}

// Her spot (x, y) at his height z is free: no car on it, and - `use_nav`: where he stands has the human navmesh, so it
// speaks - the navmesh under it (a wall, a building, a fence has none). Off the navmesh himself (a roof he jumped
// onto) every spot around him would be "blocked": there only cars count.
bool spot_free(IScriptable *sq, double x, double y, double z, bool use_nav)
{
	if (car_at(sq, x, y, z))
		return false;
	if (!use_nav)
		return true;
	bool ok = false;
	return on_navmesh(x, y, z, ok) || !ok;
}

// debug: what stands at (x, y) between her feet and her head - a vertical ray per collision group (any hit, static or
// dynamic), and the human navmesh's nearest point within 0.5 m
void block_probe(IScriptable *sq, double x, double y, double z)
{
	if (!sq || !g_b.raycast)
		return;
	char line[1024];
	int n = std::snprintf(line, sizeof line, "  block probe at (%.2f %.2f %.2f):", x, y, z);
	static const char *const kGroups[] = { "Vehicle", "Chassis", "Dynamic", "Static", "Terrain", "Destructible", "PlayerBlocker",
		"Interaction", "AI" };
	Vector4 a{ static_cast<float>(x), static_cast<float>(y), static_cast<float>(z + 1.7), 1.0f };
	Vector4 b{ static_cast<float>(x), static_cast<float>(y), static_cast<float>(z + 0.1), 1.0f };
	for (const char *gname : kGroups)
	{
		CName group(gname);
		bool static_only = false, dynamic_only = false, hit = false;
		alignas(16) uint8_t res[0x80]{};
		if (!invoke(sq, g_b.raycast, &hit, { &a, &b, &group, res, &static_only, &dynamic_only }))
			n += std::snprintf(line + n, sizeof line - n, " %s:err", gname);
		else if (hit)
			n += std::snprintf(line + n, sizeof line - n, " %s:%.2f", gname, reinterpret_cast<const Vector3 *>(res)->Z - z);
	}
	Vector4 pt{};
	bool ok = false;
	const bool on = nav_find_point(x, y, z, 0.5f, pt, ok);
	if (!ok)
		n += std::snprintf(line + n, sizeof line - n, " | navmesh query failed");
	else
		n += std::snprintf(line + n, sizeof line - n, " | navmesh %s (%.2f %.2f %.2f) off %.2f", on ? "point" : "none", pt.X, pt.Y, pt.Z,
			on ? std::hypot(pt.X - x, pt.Y - y) : 0.0);
	logf("%s", line);
}

// ---- the sun ----
// How clear the sky is in the weather now (1 clear .. 0.1 rain, fog, a sandstorm): the weather system's state's name
// (24h_weather_sunny, _light_clouds, _cloudy, _heavy_clouds, _fog, _rain, _toxic_rain, _pollution, _sandstorm ...),
// read every 2 s. 1 when it cannot be read.
// The game's 2.5 script interface (worldWeatherScriptInterface) has no GetWeatherState: only the rain
// (GetRainIntensity 0..1, measured live 2026-12-06). Then the sky is 1 - the rain, at least 0.1; clouds and fog unseen.
double sky_from_rain(IScriptable *ws)
{
	static CBaseFunction *get_rain = nullptr;
	static bool looked = false;
	static int said = -1;
	if (!looked)
	{
		looked = true;
		get_rain = getter(ws->GetType(), "GetRainIntensity", "Float");
		logf("GetRainIntensity %p", get_rain);
	}
	float rain = 0;
	if (!get_rain || !call(ws, get_rain, &rain) || !std::isfinite(rain))
		return 1.0;
	const double clear = std::clamp(1.0 - rain, 0.1, 1.0);
	const int tenth = static_cast<int>(std::lround(rain * 10));
	if (tenth != said)
	{
		said = tenth;
		logf("the rain: %.2f -> the sky %.2f clear", rain, clear);
	}
	return clear;
}

double sky_clear()
{
	static ULONGLONG at = 0;
	static double clear = 1.0;
	static CBaseFunction *get_ws = nullptr, *get_state = nullptr;
	static bool looked = false, looked_state = false;
	static std::string said;
	const ULONGLONG now = GetTickCount64();
	if (now < at)
		return clear;
	at = now + 2000;
	if (!looked)
	{
		looked = true;
		get_ws = find_class_static("ScriptGameInstance", "GetWeatherSystem");
		logf("weather system getter %p", get_ws);
	}
	if (!get_ws)
		return clear;
	ScriptGameInstance gi;
	Handle<IScriptable> ws;
	if (!invoke(nullptr, get_ws, &ws, { &gi }) || !ws)
		return clear;
	if (!looked_state)
	{
		looked_state = true;
		get_state = getter(ws->GetType(), "GetWeatherState", "handle:");
		logf("GetWeatherState %p (%s)", get_state, ws->GetType()->name.ToString());
	}
	if (!get_state)
		return clear = sky_from_rain(ws.GetPtr());
	Handle<IScriptable> state;
	if (!call(ws.GetPtr(), get_state, &state) || !state)
		return clear;
	CProperty *np = state->GetType()->GetProperty("name");
	if (!np)
		return clear;
	const char *name = np->GetValuePtr<CName>(state.GetPtr())->ToString();
	const std::string w = name ? name : "";
	auto has = [&](const char *k) { return w.find(k) != std::string::npos; };
	if (has("sunny") || has("clear"))
		clear = 1.0;
	else if (has("light_clouds"))
		clear = 0.85;
	else if (has("heavy_clouds"))
		clear = 0.25;
	else if (has("cloudy"))
		clear = 0.5;
	else if (has("rain") || has("fog") || has("pollution") || has("sandstorm") || has("storm"))
		clear = 0.1;
	else
		clear = 0.7;
	if (w != said)
	{
		said = w;
		logf("the weather: %s -> the sky %.2f clear", w.c_str(), clear);
	}
	return clear;
}

// Is (x, y, z) in the light from `toward` (Z up)? A ray 300 m toward it (a low sun is hidden by what is far) through
// the Static and Terrain groups (a building, an overpass, a hill) and, with `cars`, the Vehicle group. -1: no raycast to ask.
double in_light(IScriptable *sq, double x, double y, double z, const double toward[3], bool cars)
{
	if (!sq || !g_b.raycast)
		return -1;
	Vector4 a{ static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), 1.0f };
	Vector4 b{ static_cast<float>(x + toward[0] * 300), static_cast<float>(y + toward[1] * 300), static_cast<float>(z + toward[2] * 300),
		1.0f };
	static const struct
	{
		const char *name;
		bool car;
	} kGroups[] = { { "Static", false }, { "Terrain", false }, { "Vehicle", true } };
	for (const auto &g : kGroups)
	{
		if (g.car && !cars)
			continue;
		CName group(g.name);
		bool static_only = !g.car, dynamic_only = false, hit = false;
		alignas(16) uint8_t res[0x80]{};
		if (invoke(sq, g_b.raycast, &hit, { &a, &b, &group, res, &static_only, &dynamic_only }) && hit)
			return 0;
	}
	return 1;
}

// The game's sun (or moon) for her light and her shadow: from the game's clock and its sky, and whether it reaches her
// (rays up her body, one every 40 ms: `sun::Reach`). `cars` shade her too, but for the one she sits in
void send_sun(IScriptable *sq, IScriptable *times, double x, double y, double z, bool cars)
{
	if (!g_set.sun || !g_addon.light)
		return;
	uint32_t secs = 0;
	if (g_set.sun_hour < 0 && !(g_b.game_time && call(times, g_b.game_time, &secs)))
		return;
	const double hour = g_set.sun_hour >= 0 ? g_set.sun_hour : (secs % 86400u) / 3600.0;
	static float hour_set = -1;
	if (g_set.set_hour >= 0 && g_set.set_hour < 24 && g_set.set_hour != hour_set && g_b.game_time)
	{
		hour_set = g_set.set_hour;
		if (!secs) call(times, g_b.game_time, &secs);
		CBaseFunction *set = times->GetType()->GetFunction("SetGameTimeBySeconds");
		const uint32_t day = secs - secs % 86400u, at = uint32_t(g_set.set_hour * 3600.0f);
		int32_t to = int32_t(day + at + (day + at <= secs ? 86400u : 0u));
		const bool ok = set && set->params.size() == 1 && invoke(times, set, nullptr, { &to });
		logf("the game's clock set to %.2f h (%d s): %s", g_set.set_hour, to, ok ? "done" : "FAILED");
	}
	static ULONGLONG ray_at = 0, said = 0;
	static astra::sun::Reach reach;
	static double at[3] = {}, in_sun = -1;
	const ULONGLONG now = GetTickCount64();
	astra::sun::Light l = astra::sun::light_at(g_set.sun_path, hour, sky_clear(), -1, g_set.moon_shadow != 0);
	if (std::hypot(x - at[0], y - at[1], z - at[2]) > 2.0) // she was put somewhere else, not walked there
		reach.forget();
	at[0] = x, at[1] = y, at[2] = z;
	if (g_set.sun_lit)
		in_sun = 1.0;
	else if (now >= ray_at || !reach.full())
	{
		ray_at = now + 40;
		do
		{
			double from[3];
			reach.next_from(l.toward, from);
			const double lit = in_light(sq, x + from[0] * her_scale(), y + from[1] * her_scale(), z + from[2] * her_scale(), l.toward, cars);
			if (lit < 0)
				break;
			reach.say(lit > 0.5);
		} while (!reach.full());
		in_sun = reach.part();
	}
	if (in_sun >= 0)
		l.visible *= static_cast<float>(in_sun);
	float toward[3];
	to_gl({ l.toward[0], l.toward[1], l.toward[2] }, toward);
	g_addon.light(toward, l.color, l.intensity, l.visible);
	if (now >= said)
	{
		said = now + 2000;
		logf("  %s at %.2f h: azimuth %.1f (from +y, toward +x), %.1f up | in its light %.2f -> intensity %.2f, shadow %.2f",
			l.moon ? "the moon" : "the sun", hour, std::atan2(l.toward[0], l.toward[1]) * 180.0 / astra::sun::PI,
			std::asin(std::clamp(l.toward[2], -1.0, 1.0)) * 180.0 / astra::sun::PI, in_sun, l.intensity, l.visible);
	}
}

// GetAllBlackboardDefs().<def_name>: the definition (into `all`, which must outlive both) and the id of its <field>
// (inside the definition). Null: something on the way was not there.
void *bb_field_id(Handle<IScriptable> &all, const char *def_name, const char *field, Handle<IScriptable> **def_out)
{
	StackArgs_t none;
	if (!ExecuteGlobalFunction("GetAllBlackboardDefs", &all, none) || !all)
		return nullptr;
	CProperty *dp = all->GetType()->GetProperty(def_name);
	if (!dp)
		return nullptr;
	Handle<IScriptable> *def = dp->GetValuePtr<Handle<IScriptable>>(all.GetPtr());
	if (!def || !*def)
		return nullptr;
	CProperty *fp = (*def)->GetType()->GetProperty(field);
	if (!fp)
		return nullptr;
	if (def_out)
		*def_out = def;
	return fp->GetValuePtr<uint8_t>(def->GetPtr());
}

// An Int32 field of the player's own state machine blackboard (PlayerStateMachine.<field>: Combat, Locomotion,
// HighLevel, Vision, Zones - a local blackboard, not BlackboardSystem.Get's), read through
// PlayerPuppet.GetPlayerStateMachineBlackboard. ok=false: something on the way was not there.
int32_t psm_int(IScriptable *player, const char *field, bool &ok)
{
	ok = false;
	if (!player)
		return 0;
	Handle<IScriptable> all;
	void *id = bb_field_id(all, "PlayerStateMachine", field, nullptr);
	CBaseFunction *gb = id ? player->GetType()->GetFunction("GetPlayerStateMachineBlackboard") : nullptr;
	Handle<IScriptable> board;
	if (!gb || !invoke(player, gb, &board, {}) || !board)
		return 0;
	CBaseFunction *gi = board->GetType()->GetFunction("GetInt");
	int32_t v = 0;
	if (!gi || !invoke(board.GetPtr(), gi, &v, { id }))
		return 0;
	ok = true;
	return v;
}

// The player's state for her animation set: RAW facts - the game's own enum values under the names of their fields;
// what a value means is her animation set's call (`when = ["combat == 1"]`), never this provider's. Kept in the add-on
// as parameters (a level, sent with every placement), so each goes out only when it changes. The values of the game's
// enums: astra-recon2.txt with [debug] ReconWords = gamePSM.
struct PlayerFacts
{
	static constexpr int kCount = 5;
	static constexpr const char *kFields[kCount] = { "Combat", "Locomotion", "HighLevel", "Vision", "Zones" };
	static constexpr const char *kParams[kCount] = { "combat", "locomotion", "high_level", "vision", "zones" };
	int32_t value[kCount] = {};
	bool ok[kCount] = {}, sent[kCount] = {};
	ULONGLONG at = 0;
};
PlayerFacts g_facts;

// V's health as a fraction of his max: StatPoolsSystem.GetStatPoolValue(StatsObjectID of V, Health, perc = true) / 100
// (gameStatPoolsSystem's natives and gamedataStatPoolType.Health = 17: astra-recon2.txt, CP 2.5). ok=false: something
// on the way was not there.
float v_health(IScriptable *player, bool &ok)
{
	ok = false;
	static const char *const kPools[] = { "gameStatPoolsSystem", "gameIStatPoolsSystem", nullptr };
	IScriptable *pools = player ? game_system(kPools) : nullptr;
	if (!pools)
		return 0.0f;
	static CBaseFunction *get = nullptr, *id_fn = nullptr;
	static bool looked = false;
	if (!looked)
	{
		looked = true;
		get = pools->GetType()->GetFunction("GetStatPoolValue");
		if (get && (get->params.size() != 3 || type_name(get->params[0]->type) != "gameStatsObjectID"))
			get = nullptr;
		id_fn = getter(player->GetType(), "GetEntityID", "entEntityID");
		logf("health: StatPoolsSystem.GetStatPoolValue %p, V's entity id %p", get, id_fn);
	}
	if (!get || !id_fn)
		return 0.0f;
	ent::EntityID id{};
	if (!call(player, id_fn, &id))
		return 0.0f;
	game::StatsObjectID of{};
	of.entityHash = id.hash;
	of.idType = game::StatIDType::EntityID;
	int32_t pool = 17; // gamedataStatPoolType.Health
	bool perc = true;
	float v = 0.0f;
	if (!invoke(pools, get, &v, { &of, &pool, &perc }))
		return 0.0f;
	ok = true;
	return v / 100.0f;
}

// V's health for her pack: the `health` parameter and the pack's own `hurt` token (common/health_rules.hpp). Read only
// while she is shown: the main menu's world has a V of its own at 0 health (seen 2026-12-08 13:07, `health 0.000` before
// the save loaded). A gap in the reads (a load, a menu) starts over, so a loaded save's lower health is no hurt.
// Returns this call's read for Astra Link (send_link): value < 0 when it did not read (between reads, or it failed).
struct HealthRead
{
	float value = -1;
	bool hurt = false;
};
HealthRead send_health(IScriptable *player, ULONGLONG now)
{
	static astra::health_rules::Health rules;
	static ULONGLONG next = 0;
	static int said = 0;
	if (now < next)
		return {};
	next = now + 250;
	bool ok = false;
	const float h = v_health(player, ok);
	if (!ok)
		return {};
	const auto step = rules.read(now, h); // a gap in the reads (a load) makes it a first read: health_rules::kLoadMs
	if (step.say && g_addon.param)
		g_addon.param("health", step.value);
	if (step.hurt && g_addon.cue)
		g_addon.cue("trigger", "hurt");
	if ((step.hurt || (step.say && said < 6)) && said < 60)
	{
		++said;
		logf("health %.3f%s", double(step.value), step.hurt ? ": hurt" : "");
	}
	return { std::clamp(h, 0.0f, 1.0f), step.hurt };
}

/// The name of `value` in the enum `type` by its RTTI (no table of the game's numbers here), or nullptr.
const char *enum_name(const rtti::IType *type, int64_t value)
{
	if (!type || const_cast<rtti::IType *>(type)->GetType() != rtti::ERTTIType::Enum)
		return nullptr;
	const CEnum *e = static_cast<const CEnum *>(type);
	for (uint32_t i = 0; i < e->hashList.size() && i < e->valueList.size(); i++)
		if (e->valueList[i] == value)
			return e->hashList[i].ToString();
	return nullptr;
}

/// A scriptable system by its class name (GameInstance.GetScriptableSystemsContainer(gi).Get(n"PreventionSystem")).
Handle<IScriptable> scriptable_system(const char *name)
{
	static CBaseFunction *get_container = nullptr, *get = nullptr;
	static bool looked = false, looked_get = false;
	if (!looked)
	{
		looked = true;
		get_container = find_class_static("ScriptGameInstance", "GetScriptableSystemsContainer");
		logf("scriptable systems container getter %p", get_container);
	}
	Handle<IScriptable> container, sys;
	ScriptGameInstance gi;
	if (!get_container || !invoke(nullptr, get_container, &container, { &gi }) || !container)
		return sys;
	if (!looked_get)
	{
		looked_get = true;
		CBaseFunction *fn = container->GetType()->GetFunction("Get");
		get = fn && fn->params.size() == 1 && type_name(fn->params[0]->type) == "CName" ? fn : nullptr;
		logf("scriptable systems Get(CName) %p (%s)", get, container->GetType()->name.ToString());
	}
	CName n(name);
	if (get)
		invoke(container.GetPtr(), get, &sys, { &n });
	return sys;
}

// What the context and goal_reached read beyond V himself (CP 2.x; recon\recon2-s2-notes.md in the lane):
//   PreventionSystem.GetHeatStageAsInt() -> Uint32 (NCPD's heat, 0..5) and GetCurrentDistrict() -> whandle:District;
//   District.GetDistrictRecord() -> handle:gamedataDistrict_Record, the record's Type() -> gamedataDistrict, told by its
//   name (link_facts::district_id);
//   GameInstance.GetJournalManager(gi): GetTrackedEntry() -> whandle:gameJournalEntry, GetEntryHash(entry) -> Int32,
//   GetEntry(hash: Uint32) -> whandle:gameJournalEntry, GetEntryState(entry) -> gameJournalEntryState.
// Each function is looked up once and logged; one the game does not have leaves its fact out.
struct WorldRead
{
	const char *district = nullptr;
	int wanted = -1;
	uint32_t tracked = 0;
	bool journal = false;
};

struct Journal
{
	Handle<IScriptable> jm;
	CBaseFunction *tracked = nullptr, *hash = nullptr, *entry = nullptr, *state = nullptr;

	/// The state of the entry `h` names (gameJournalEntryState), or -1.
	int state_of(uint32_t h) const
	{
		WeakHandle<IScriptable> e;
		if (!jm || !entry || !state || !invoke(jm.GetPtr(), entry, &e, { &h }) || !e.Lock())
			return -1;
		int64_t s = 0;
		return invoke(jm.GetPtr(), state, &s, { &e }) ? int(s) : -1;
	}
};

Journal journal()
{
	static CBaseFunction *get_jm = nullptr, *tracked = nullptr, *hash = nullptr, *entry = nullptr, *state = nullptr;
	static bool looked = false, looked_fns = false;
	if (!looked)
	{
		looked = true;
		get_jm = find_class_static("ScriptGameInstance", "GetJournalManager");
		logf("journal manager getter %p", get_jm);
	}
	Journal j;
	ScriptGameInstance gi;
	if (!get_jm || !invoke(nullptr, get_jm, &j.jm, { &gi }) || !j.jm)
		return j;
	if (!looked_fns)
	{
		looked_fns = true;
		CClass *c = j.jm->GetType();
		auto one = [&](const char *n) {
			CBaseFunction *fn = c->GetFunction(n);
			return fn && fn->params.size() == 1 && fn->returnType ? fn : nullptr;
		};
		tracked = getter(c, "GetTrackedEntry", "whandle:");
		hash = one("GetEntryHash");
		entry = one("GetEntry");
		state = one("GetEntryState");
		logf("journal (%s): GetTrackedEntry %p GetEntryHash %p GetEntry %p GetEntryState %p", c->name.ToString(), tracked,
			hash, entry, state);
	}
	j.tracked = tracked, j.hash = hash, j.entry = entry, j.state = state;
	return j;
}

WorldRead read_world(const Journal &j)
{
	static CBaseFunction *heat = nullptr, *district = nullptr, *record = nullptr, *type = nullptr;
	static bool looked = false, looked_record = false;
	WorldRead r;
	Handle<IScriptable> prevention = scriptable_system("PreventionSystem");
	if (prevention && !looked)
	{
		looked = true;
		CClass *c = prevention->GetType();
		heat = getter(c, "GetHeatStageAsInt", "Uint32");
		district = getter(c, "GetCurrentDistrict", "whandle:");
		CClass *dc = find_class("District");
		record = dc ? getter(dc, "GetDistrictRecord", "handle:") : nullptr;
		logf("prevention (%s): GetHeatStageAsInt %p GetCurrentDistrict %p District.GetDistrictRecord %p", c->name.ToString(),
			heat, district, record);
	}
	uint32_t stage = 0;
	if (prevention && heat && call(prevention.GetPtr(), heat, &stage))
		r.wanted = astra::link_facts::wanted(stage);
	WeakHandle<IScriptable> dw;
	if (prevention && district && record && call(prevention.GetPtr(), district, &dw))
	{
		Handle<IScriptable> d = dw.Lock(), rec;
		if (d && call(d.GetPtr(), record, &rec) && rec)
		{
			if (!looked_record)
			{
				looked_record = true;
				type = getter(rec->GetType(), "Type", "gamedataDistrict");
				logf("district record (%s): Type %p", rec->GetType()->name.ToString(), type);
			}
			int64_t v = 0;
			if (type && call(rec.GetPtr(), type, &v))
				r.district = astra::link_facts::district_id(enum_name(type->returnType->type, v));
		}
	}
	WeakHandle<IScriptable> t;
	if (j.jm && j.tracked && j.hash && call(j.jm.GetPtr(), j.tracked, &t) && t.Lock())
	{
		int32_t h = 0;
		if (invoke(j.jm.GetPtr(), j.hash, &h, { &t }))
			r.tracked = uint32_t(h);
	}
	r.journal = j.jm && j.tracked && j.hash && j.entry && j.state;
	return r;
}

// Astra Link (provider API 7, AstraPlugins spec/games/link-v1.md): what happens in Night City, for her AI - the add-on
// keeps the session, and only when Astra started the game from its catalogue; otherwise these calls do nothing.
//   the context (astra/context.json): hour, health_pct, combat (calm / fighting / sneaking: PlayerStateMachine.Combat
//   1 and 3), in_vehicle, raining (the rain at 0.2 or more), zone (PlayerStateMachine.Zones 1..4: public / safe /
//   restricted / dangerous), district (read_world: the part of the city), wanted (NCPD's heat 0..5) - the game's enums
//   as ids, never its own text; 8 keys, the most link-v1.md section 6 allows (money is a question for a tool, stage C);
//   quiet while a menu, a pause, a load, the photo mode or a cinematic scene (HighLevel SceneTier3..5) is up, and
//   until V's world has held 2 s (link_facts::Steady: nothing of the main menu's world reaches her AI);
//   the events of common/link_facts.hpp (session_started, player_hurt, player_died, player_revived, goal_reached: an
//   objective V tracks done, link_facts::Goals over the journal).
void send_link(bool shown, bool quiet, const HealthRead &health, IScriptable *times, bool in_vehicle)
{
	if (!g_addon.link_context || !g_addon.link_event || !g_addon.link_quiet)
		return; // an add-on before provider API 7
	static int quiet_said = -1;
	if (int(quiet) != quiet_said)
	{
		quiet_said = int(quiet);
		g_addon.link_quiet(quiet ? 1 : 0);
	}
	const bool live = g_addon.link_state && g_addon.link_state() == 2;
	static astra::link_facts::Lifecycle life;
	for (const auto &e : life.step(GetTickCount64(), shown, health.value, health.hurt, live))
	{
		g_addon.link_event(e.word, e.data.c_str());
		logf("Astra Link: %s %s", e.word, e.data.c_str());
	}
	if (!shown)
		return;
	static ULONGLONG next = 0;
	static int health_pct = -1;
	const ULONGLONG now = GetTickCount64();
	if (health.value >= 0)
		health_pct = astra::link_facts::pct(health.value);
	if (now < next)
		return;
	next = now + 500;
	const Journal j = journal();
	const WorldRead w = read_world(j);
	static astra::link_facts::Goals goals;
	if (w.journal && goals.step(now, shown, w.tracked, live, [&](uint32_t h) { return j.state_of(h); }))
	{
		g_addon.link_event("goal_reached", "{}");
		logf("Astra Link: goal_reached {}");
	}
	astra::link_facts::Object c;
	uint32_t secs = 0;
	if (times && g_b.game_time && call(times, g_b.game_time, &secs))
		c.set("hour", int((secs % 86400u) / 3600u));
	if (health_pct >= 0)
		c.set("health_pct", health_pct);
	if (g_facts.ok[0])
		c.set_id("combat", g_facts.value[0] == 1 ? "fighting" : g_facts.value[0] == 3 ? "sneaking" : "calm");
	c.set("in_vehicle", in_vehicle);
	c.set("raining", sky_clear() <= 0.8);
	static const char *const kZones[] = { nullptr, "public", "safe", "restricted", "dangerous" };
	if (g_facts.ok[4] && g_facts.value[4] >= 1 && g_facts.value[4] <= 4)
		c.set_id("zone", kZones[g_facts.value[4]]);
	if (w.district)
		c.set_id("district", w.district);
	if (w.wanted >= 0)
		c.set("wanted", w.wanted);
	static std::string said;
	static int logged = 0;
	const std::string json = c.json();
	if (json != said)
	{
		said = json;
		g_addon.link_context(json.c_str());
		if (logged < 200)
			++logged, logf("Astra Link: context %s", json.c_str());
	}
}

// Astra Link's tools (provider API 8; common/link_tools.hpp, the [[integration.link.tools]] of astra-gi.toml): a call
// is taken on the game's thread, at most 4 a frame. Each tool acts once or only reads: nothing goes on after its
// answer. Each one's game functions are looked up once and logged; a tool whose functions the game lacks is not named
// to the add-on, which then answers its calls `unknown_tool`. What each reads or calls (CP 2.x, the stage C recon
// recon\recon3-c.txt in the lane, 2026-12-11):
//   money      TransactionSystem.GetItemQuantity(V, ItemID.CreateQuery(t"Items.money")) -> Int32
//   time       the game's clock (TimeSystem.GetGameTime, as the context's hour) and the sun's path (common/sun.hpp, as
//              her light)
//   objective  JournalManager.GetTrackedEntry (as goal_reached) and GetDistanceToNearestMappin(objective, a filter of
//              its pins not finished: inactive + active) -> Float metres; a tracked entry that is no
//              gameJournalQuestObjective has no distance
//   call_car   V's own call: PlayerPuppet.IsCallingVehicleRestricted() -> `not_allowed_here`, else
//              SendSummonVehicleQuickSlotsManagerRequest() (what the call button sends); `in_vehicle` when V rides
//   radio      the radio of the car V is in (vehicleBaseObject): ToggleRadioReceiver(on), NextRadioReceiverStation(),
//              then - 0.6 s later, once the car has switched - IsRadioReceiverActive() and GetCurrentRadioIndex(), an
//              ERadioStationList value whose name is the station's id
//   stop       `stopped`, always
using astra::link_tools::Tool;

struct ToolGame
{
	CBaseFunction *quantity = nullptr, *query = nullptr;                            // money
	CBaseFunction *distance = nullptr;                                             // objective
	CClass *objective = nullptr, *filter = nullptr;
	CBaseFunction *restricted = nullptr, *summon = nullptr;                         // call_car
	CBaseFunction *radio_active = nullptr, *radio_toggle = nullptr, *radio_next = nullptr, *radio_index = nullptr;
	rtti::IType *stations = nullptr;
	bool looked = false;
};

bool is_handle(rtti::IType *type)
{
	return type && type_name(type).rfind("handle:", 0) == 0;
}

// Has `fn` these parameter types and this return type (nullptr: none; `any_handle`: a handle of any class)?
bool sig_is(CBaseFunction *fn, std::initializer_list<const char *> params, const char *ret, bool any_handle = false)
{
	if (!fn || fn->params.size() != params.size())
		return false;
	uint32_t i = 0;
	for (const char *p : params)
		if (type_name(fn->params[i++]->type) != p)
			return false;
	if (any_handle)
		return fn->returnType && is_handle(fn->returnType->type);
	return ret ? fn->returnType && type_name(fn->returnType->type) == ret : fn->returnType == nullptr;
}

CBaseFunction *fn_of(CClass *cls, const char *name, std::initializer_list<const char *> params, const char *ret)
{
	CBaseFunction *fn = cls ? cls->GetFunction(name) : nullptr;
	return sig_is(fn, params, ret) ? fn : nullptr;
}

IScriptable *transactions()
{
	static const char *const kTx[] = { "gameTransactionSystem", "gameITransactionSystem", nullptr };
	return game_system(kTx);
}

ToolGame g_tools;

// Looked up once, the first time V is in his world (his class names the call's functions; the journal manager is there).
void look_up_tools(IScriptable *player, const Journal &j)
{
	ToolGame &g = g_tools;
	if (g.looked || !player)
		return;
	g.looked = true;
	auto rtti = CRTTISystem::Get();
	IScriptable *tx = transactions();
	g.quantity = tx ? fn_of(tx->GetType(), "GetItemQuantity", { "handle:gameObject", "gameItemID" }, "Int32") : nullptr;
	g.query = find_class_static("gameItemID", "CreateQuery");
	if (g.query && (g.query->params.size() != 1 || type_name(g.query->params[0]->type) != "TweakDBID" || !g.query->returnType ||
					   type_name(g.query->returnType->type) != "gameItemID"))
		g.query = nullptr;
	g.objective = rtti->GetClass("gameJournalQuestObjective");
	g.filter = rtti->GetClass("gameJournalRequestStateFilter");
	if (g.filter && g.filter->size > 64)
		g.filter = nullptr;
	g.distance = j.jm ? fn_of(j.jm->GetType(), "GetDistanceToNearestMappin",
							  { "whandle:gameJournalQuestObjective", "gameJournalRequestStateFilter" }, "Float")
					  : nullptr;
	CClass *pc = player->GetType();
	g.restricted = getter(pc, "IsCallingVehicleRestricted", "Bool");
	g.summon = fn_of(pc, "SendSummonVehicleQuickSlotsManagerRequest", {}, nullptr);
	CClass *vc = rtti->GetClass("vehicleBaseObject");
	g.radio_active = getter(vc, "IsRadioReceiverActive", "Bool");
	g.radio_toggle = fn_of(vc, "ToggleRadioReceiver", { "Bool" }, nullptr);
	g.radio_next = fn_of(vc, "NextRadioReceiverStation", {}, nullptr);
	g.radio_index = getter(vc, "GetCurrentRadioIndex", "Uint32");
	g.stations = rtti->GetType("ERadioStationList");
	logf("tools: money %p %p (%s) | objective %p %p %p | call_car %p %p | radio %p %p %p %p %p", g.quantity, g.query,
		tx ? tx->GetType()->name.ToString() : "no transaction system", g.distance, g.objective, g.filter, g.restricted,
		g.summon, g.radio_active, g.radio_toggle, g.radio_next, g.radio_index, g.stations);
}

bool tool_found(Tool t, const ToolGame &g, const Journal &j, IScriptable *times)
{
	switch (t)
	{
	case Tool::money: return g.quantity && g.query;
	case Tool::time: return times && g_b.game_time;
	case Tool::objective: return g.distance && g.objective && g.filter && j.jm && j.tracked;
	case Tool::call_car: return g.restricted && g.summon;
	case Tool::radio: return g.radio_active && g.radio_toggle && g.radio_next && g.radio_index && g.stations;
	case Tool::stop: return true;
	case Tool::none: break;
	}
	return false;
}

std::string tool_money(const ToolGame &g, const Handle<IScriptable> &player, const char *&refused)
{
	IScriptable *tx = transactions();
	TweakDBID money("Items.money");
	alignas(16) uint8_t item[32] = {};
	int32_t eddies = 0;
	Handle<IScriptable> v = player;
	if (!tx || !invoke(nullptr, g.query, item, { &money }) || !invoke(tx, g.quantity, &eddies, { &v, item }))
	{
		refused = "failed";
		return std::string();
	}
	return astra::link_tools::result_money(eddies);
}

std::string tool_time(IScriptable *times, const char *&refused)
{
	uint32_t secs = 0;
	if (!times || !g_b.game_time || !call(times, g_b.game_time, &secs))
	{
		refused = "failed";
		return std::string();
	}
	const int minutes = int((secs % 86400u) / 60u);
	return astra::link_tools::result_time(minutes, astra::link_tools::sun_times(g_set.sun_path, minutes / 60.0));
}

std::string tool_objective(const ToolGame &g, const Journal &j, const char *&refused)
{
	WeakHandle<IScriptable> t;
	if (!call(j.jm.GetPtr(), j.tracked, &t))
	{
		refused = "failed";
		return std::string();
	}
	Handle<IScriptable> e = t.Lock();
	if (!e)
		return astra::link_tools::result_objective(false, -1);
	if (!e->GetType()->IsA(g.objective))
	{
		logf("objective: the tracked entry is a %s", e->GetType()->GetName().ToString());
		return astra::link_tools::result_objective(true, -1);
	}
	// the objective's pins not finished yet: inactive AND active. A tracked objective's map pins stay "inactive" in the
	// journal (2026-12-11, live: active alone gave -1, any state 1443.1 m with the HUD at 1.4 km); a succeeded or
	// failed pin is a place already done with
	std::vector<astra::link_tools::Field> fields;
	for (auto p : g.filter->props)
		if (p)
		{
			const char *n = p->name.ToString();
			fields.push_back({ n ? n : "", type_name(p->type), size_t(p->valueOffset) });
		}
	alignas(16) uint8_t filter[64] = {};
	astra::link_tools::pins_not_finished(fields, filter, sizeof(filter));
	float metres = -1;
	if (!invoke(j.jm.GetPtr(), g.distance, &metres, { &t, filter }))
	{
		refused = "failed";
		return std::string();
	}
	logf("objective: nearest pin %.1f m", metres);
	return astra::link_tools::result_objective(true, metres < 0 || metres > 1e7f ? -1.0 : double(metres));
}

std::string tool_call_car(const ToolGame &g, IScriptable *player, IScriptable *vehicle, const char *&refused)
{
	if (vehicle)
		return astra::link_tools::result_status("in_vehicle");
	bool restricted = true;
	if (!call(player, g.restricted, &restricted))
	{
		refused = "failed";
		return std::string();
	}
	if (restricted)
		return astra::link_tools::result_status("not_allowed_here");
	if (!invoke(player, g.summon, nullptr, {}))
	{
		refused = "failed";
		return std::string();
	}
	return astra::link_tools::result_status("called");
}

// A radio call answered once the car has switched (its state changes a frame or more after the call).
struct RadioAnswer
{
	std::string id;
	ULONGLONG at = 0;
};

/// The radio as the car says it is now, 0.6 s after the switch - never what the call asked for (#8's review): V out of
/// the car by then is `not_in_vehicle`, a car not read is `failed`.
std::string radio_now(const ToolGame &g, IScriptable *vehicle, const char *&refused)
{
	bool on = false;
	const bool read = vehicle && call(vehicle, g.radio_active, &on);
	uint32_t index = 0;
	std::string station;
	if (read && on && call(vehicle, g.radio_index, &index))
		station = astra::link_tools::station_id(enum_name(g.stations, int64_t(index)));
	astra::link_tools::Answer a = astra::link_tools::radio_answer(vehicle != nullptr, read, on, station);
	refused = a.refused;
	return a.data;
}

void serve_tools(astra::link_tools::Moment m, const Handle<IScriptable> &player, IScriptable *vehicle, IScriptable *times)
{
	if (!g_addon.link_tools || !g_addon.link_take_call || !g_addon.link_result || !g_addon.link_world)
		return; // an add-on before provider API 8
	static bool world_said = false;
	if (!world_said)
	{
		world_said = true;
		g_addon.link_world(1); // one player, alone in V's world (the add-on says it again at every new session)
	}
	const ToolGame &g = g_tools;
	const ULONGLONG now = GetTickCount64();
	// the journal only when it is asked for: at the names' look (every 2 s) and for a call
	Journal j;
	bool have_j = false;
	const auto jr = [&]() -> const Journal & {
		if (!have_j && player)
			have_j = true, j = journal();
		return j;
	};
	if (!g.looked && m.in_world && player)
		look_up_tools(player.GetPtr(), jr());
	static ULONGLONG names_at = 0;
	static std::string named;
	if (now >= names_at)
	{
		names_at = now + 2000;
		const std::string names = astra::link_tools::names([&](Tool t) { return tool_found(t, g, jr(), times); });
		if (names != named)
		{
			named = names;
			g_addon.link_tools(names.c_str());
			logf("Astra Link: tools %s", names.c_str());
		}
	}
	static RadioAnswer radio;
	if (!radio.id.empty() && now >= radio.at)
	{
		const char *refused = nullptr;
		const std::string data = radio_now(g, vehicle, refused);
		g_addon.link_result(radio.id.c_str(), refused ? 0 : 1, refused ? refused : data.c_str());
		logf("Astra Link: call radio -> %s", refused ? refused : data.c_str());
		radio.id.clear();
	}
	char id[129], tool[33], args[1024];
	for (int n = 0; n < 4 && g_addon.link_take_call(id, sizeof id, tool, sizeof tool, args, sizeof args) == 1; ++n)
	{
		if (n == 0 && m.in_world && player)
		{
			bool ok = false;
			m.dead = v_health(player.GetPtr(), ok) <= 0.0f && ok;
		}
		const Tool t = astra::link_tools::tool_of(tool);
		astra::link_tools::CallFacts facts;
		facts.found = tool_found(t, g, jr(), times);
		facts.in_vehicle = vehicle != nullptr;
		facts.radio_waiting = !radio.id.empty();
		astra::link_tools::Plan p = astra::link_tools::plan(t, m, args, facts); // the decision: link_tools.hpp
		const char *refused = p.refused;
		std::string data = std::move(p.data);
		if (p.run)
			switch (t)
			{
			case Tool::money: data = tool_money(g, player, refused); break;
			case Tool::time: data = tool_time(times, refused); break;
			case Tool::objective: data = tool_objective(g, jr(), refused); break;
			case Tool::call_car: data = tool_call_car(g, player.GetPtr(), vehicle, refused); break;
			default: refused = "unknown_tool"; break;
			}
		else if (p.radio != astra::link_tools::RadioDo::bad)
		{
			bool on = false;
			if (!call(vehicle, g.radio_active, &on))
				refused = "failed";
			else
			{
				astra::link_tools::RadioSwitch w = astra::link_tools::radio_switch(p.radio, on);
				bool done = !w.toggle || invoke(vehicle, g.radio_toggle, nullptr, { &w.want });
				if (done && w.next)
					done = invoke(vehicle, g.radio_next, nullptr, {});
				if (!done)
					refused = "failed";
				else
				{
					radio.id = id, radio.at = now + 600;
					logf("Astra Link: call radio (%s) - answered in 0.6 s", // its word, never the daemon's raw args
						p.radio == astra::link_tools::RadioDo::on ? "on" : p.radio == astra::link_tools::RadioDo::next ? "next" : "off");
					continue;
				}
			}
		}
		g_addon.link_result(id, refused ? 0 : 1, refused ? refused : data.c_str());
		logf("Astra Link: call %s -> %s", tool, refused ? refused : data.c_str());
	}
}

void send_facts(IScriptable *player)
{
	const ULONGLONG now = GetTickCount64();
	if (now < g_facts.at)
		return;
	g_facts.at = now + 250;
	for (int i = 0; i < PlayerFacts::kCount; ++i)
	{
		bool ok = false;
		const int32_t v = psm_int(player, PlayerFacts::kFields[i], ok);
		g_facts.ok[i] = ok;
		if (!ok || (g_facts.sent[i] && v == g_facts.value[i]))
			continue;
		g_facts.value[i] = v;
		if (g_addon.param)
		{
			g_addon.param(PlayerFacts::kParams[i], static_cast<float>(v));
			g_facts.sent[i] = true;
		}
	}
}

// A Bool field of one of the game's script blackboards: GetAllBlackboardDefs().<def>.<field> read from
// BlackboardSystem.Get(<def>) - e.g. UI_System.IsInMenu. ok=false: something on the way was not there.
bool bb_bool(IScriptable *bbs, const char *def_name, const char *field, bool &ok)
{
	ok = false;
	if (!bbs)
		return false;
	Handle<IScriptable> all, *def = nullptr;
	void *id = bb_field_id(all, def_name, field, &def);
	if (!id)
		return false;
	CBaseFunction *get = bbs->GetType()->GetFunction("Get");
	Handle<IScriptable> board;
	if (!get || !invoke(bbs, get, &board, { def }) || !board)
		return false;
	CBaseFunction *gb = board->GetType()->GetFunction("GetBool");
	bool v = false;
	if (!gb || !invoke(board.GetPtr(), gb, &v, { id }))
		return false;
	ok = true;
	return v;
}

ULONGLONG now_ms_for_log()
{
	return GetTickCount64();
}

// PetCamTrace (s, a diagnostic): V's camera every frame for this long after the pet begins and after V leaves it, to see how the
// entry and the exit move it (a jerk is a jump of its turn from one frame to the next). 0 (the default): nothing.
ULONGLONG g_cam_trace_until = 0, g_cam_trace_t0 = 0;
const char *g_cam_trace_what = "";

void cam_trace_start(const char *what)
{
	const float secs = std::clamp(ini_float(L"debug", L"PetCamTrace", 0.0f, g_dir + L"AstraRED4.ini"), 0.0f, 10.0f);
	if (secs <= 0)
		return;
	g_cam_trace_t0 = GetTickCount64();
	g_cam_trace_until = g_cam_trace_t0 + static_cast<ULONGLONG>(secs * 1000);
	g_cam_trace_what = what;
}

void cam_trace(const Transform &cam)
{
	const ULONGLONG now = GetTickCount64();
	if (now >= g_cam_trace_until)
		return;
	const V3 fw = rotate(cam.orientation, { 0, 1, 0 });
	constexpr double deg = 180.0 / 3.14159265358979;
	logf("pet cam %s +%llu ms: pos %.3f %.3f %.3f yaw %.2f pitch %.2f", g_cam_trace_what,
		static_cast<unsigned long long>(now - g_cam_trace_t0), cam.position.X, cam.position.Y, cam.position.Z,
		std::atan2(fw.x, fw.y) * deg, std::asin(std::clamp(fw.z, -1.0, 1.0)) * deg);
	g_log_lines--; // a line a frame, only when asked for: it may not use up the log's lines
}

void probe(const Transform &cam, float fov)
{
	static ULONGLONG at = 0;
	const ULONGLONG now = GetTickCount64();
	if (now < at)
		return;
	at = now + 100;
	FILE *f = _wfopen((g_dir + L"cam-now.txt").c_str(), L"w");
	if (!f)
		return;
	const V3 fw = rotate(cam.orientation, { 0, 1, 0 });
	fprintf(f, "%llu %.6f %.6f %.6f %.7f %.7f %.7f %.5f\n", static_cast<unsigned long long>(now), cam.position.X, cam.position.Y,
		cam.position.Z, fw.x, fw.y, fw.z, fov);
	fclose(f);
}

// the slowest tick since the last status line (ms): the rays and navmesh queries are paid on the game's frame
double g_tick_worst_ms = 0;
struct TickTimer
{
	LARGE_INTEGER q0{};
	TickTimer() { QueryPerformanceCounter(&q0); }
	~TickTimer()
	{
		LARGE_INTEGER q1, qf;
		QueryPerformanceCounter(&q1);
		QueryPerformanceFrequency(&qf);
		g_tick_worst_ms = std::max(g_tick_worst_ms, double(q1.QuadPart - q0.QuadPart) * 1000.0 / double(qf.QuadPart));
	}
};

/// The performance counter, in seconds.
double qpc_seconds()
{
	static const double freq = [] {
		LARGE_INTEGER f;
		QueryPerformanceFrequency(&f);
		return double(f.QuadPart);
	}();
	LARGE_INTEGER c;
	QueryPerformanceCounter(&c);
	return double(c.QuadPart) / freq;
}

/// The clock her steps and his samples are timed by (seconds): the game's own simulation time while it is read (10 M
/// ticks a second, in step with V and the world - slowed with it, still while it stands still), else the performance
/// counter. Never GetTickCount64: it moves in 15.6 ms steps, so at 60-100 frames a second a tick read 0, 16 or 31 ms,
/// her step jumped between none and double, and she shook as she walked - the more the faster (2026-12-06).
/// `sim`: which one it is.
double tick_clock(uint64_t sim_ticks, bool &sim)
{
	sim = g_b.sim_time && sim_ticks != 0;
	return sim ? double(sim_ticks) / 1e7 : qpc_seconds();
}

// ---- V pets her (stage D) ----
// One pet: she walks to the spot under his palm (common/pet_approach.hpp), our device (astra_pet.ent, a workspot of one
// clip: common/pet_clip.hpp) is made at his feet, the game's workspot system plays it on him, his hand aimed at her
// real head (pet_hand); its end lets him go, and the device is taken out of the world a moment later.
// The player starts it by the game's own prompt over her (pet_prompt_step); [debug] PetLab = <a new non-zero n> starts
// it for a test, PetLab = 0 ends it early. Every signature it calls is logged; a parameter of a type it cannot fill
// stops it with a log line (no guessing at a native's ABI).
constexpr const char *kPetEnt = "astra\\pet\\astra_pet.ent";
constexpr double kPetRight = 0.10, kPetAhead = 0.50; // m, in V's frame: her feet under the clip's head
constexpr double kPetWalkOff = 1.0;                  // m: he walked off while she came: no pet
constexpr double kPetNearEnough = 0.15;              // m: she has not got there in time, but his hand's aim covers it
struct Pet
{
	enum class Phase
	{
		None,
		Coming,  // she walks to the spot, which follows him as he turns or steps
		Making,  // the device is on its way into the world
		Playing, // his clip
	} phase = Phase::None;
	bool there = false;              // Coming: she stands under his palm
	bool late = false;               // Coming: she did not get there
	const IScriptable *who = nullptr; // V as it began (compared, never used: a load makes another)
	double spot_x = 0, spot_y = 0, v_x = 0, v_y = 0; // her spot and V now
	double from_x = 0, from_y = 0;                   // V as it began
	ULONGLONG come_until = 0;
	ent::EntityID id{}; // the device
	WeakHandle<IScriptable> dev;    // weak: a load takes it with its world
	WeakHandle<IScriptable> player; // V as it began, for the core's exit to let him go
	ULONGLONG made_at = 0, drop_at = 0, seen_at = 0;
	uint64_t made_sim = 0; // the simulation clock as the device was asked for (0: not read)
	int fails = 0;         // pets in a row that failed on the way to the clip (pet_failed)
	int drop_tries = 0;    // times the device's removal waited for V to leave its workspot
	double clip_t0 = 0; // when his clip began (clock_s)
	int lab = 0;        // [debug] PetLab as last read
	ULONGLONG lab_at = 0;
	bool looked = false;
	CBaseFunction *find = nullptr, *get_ws = nullptr;
} g_pet;

// The game's own prompt over her, «[F] Погладить» (common/pet_prompt.hpp: when): the hub its interaction widget draws
// for a door (the UIInteractions blackboard's InteractionChoiceHub), so the key shown and pressed is the player's own
// binding, on the keyboard or the gamepad. The key comes to the plugin's listener by Codeware (plugin.cpp, AstraPetInput).
struct PetPrompt
{
	astra::pet_prompt::Prompt when;
	bool looked = false;
	bool able = false;   // every part of it is there: Codeware, our archive, the listener's class, the game's types
	bool benched = false; // off after repeated failures (pet_failed, a widget it will not stay in), until a load
	bool up = false;     // our hub is in the game's blackboard
	std::atomic<bool> up_now{ false }, pressed{ false }; // the keys come on the game's input thread
	std::atomic<int> key{ 0 };                           // his key for the first choice (EInputKey)
	int down = 0;                                        // the key he holds since the prompt is up (that thread's)
	CClass *hub = nullptr, *info = nullptr, *dialogs = nullptr, *loot = nullptr;
	CBaseFunction *event_key = nullptr, *event_action = nullptr, *hear = nullptr, *unhear = nullptr; // Codeware's
	CClass *event_cls = nullptr; // KeyInputEvent: what the listener is told of
	Handle<IScriptable> listener;
	WeakHandle<IScriptable> widget; // the game's, that draws it
	CBaseFunction *move = nullptr;
	float aside = 0; // how far it is moved off its own place, half-heights of the screen (pet_prompt.hpp)
	ULONGLONG at = 0, widget_at = 0, covered_at = 0;
	unsigned said = 0, puts = 0; // log lines; times it was put there and not found the next time
} g_prompt;
constexpr int32_t kPromptId = -77041; // no hub of the game's has it
constexpr int32_t kInCombat = 1, kLocomotionDefault = 0, kSceneTier1 = 1, kVisionFocus = 1; // gamePSM*, game 2.5
// As the last frame read them (core_tick): V's world on screen and running (no menu, load, photo mode, pop-up or
// vehicle), and the simulation clock (10 M ticks a second in play, still in a menu or on a loading screen)
bool g_world_now = false;
uint64_t g_sim_now = 0;
// The core is going (astra_core_exit): a key on the game's input thread does nothing more
std::atomic<bool> g_core_exiting{ false };
// `petting` as last said to her engine (pet_petting); -1: never
int g_petting_said = -1;

// The clock his clip is timed by (seconds): the world's, as the last frame read it (tick_clock), so a menu over the pet
// holds it with his clip; the performance counter where the game's own is not read.
double clock_s()
{
	return g_last_clock >= 0 ? g_last_clock : qpc_seconds();
}

std::string fn_sig(CBaseFunction *fn)
{
	if (!fn)
		return "(missing)";
	std::string s = fn->shortName.ToString() ? fn->shortName.ToString() : "?";
	s += "(";
	for (uint32_t i = 0; i < fn->params.size(); i++)
	{
		if (i)
			s += ", ";
		auto p = fn->params[i];
		if (p->flags.isOut)
			s += "out ";
		if (p->flags.isOptional)
			s += "opt ";
		s += p->name.ToString() ? p->name.ToString() : "?";
		s += ": " + type_name(p->type);
	}
	s += ") -> ";
	s += fn->returnType ? type_name(fn->returnType->type) : "void";
	return s;
}

struct ArgBox
{
	alignas(16) uint8_t b[64];
};

// Fill `fn`'s arguments: pick(type name, how many of that type came before) gives a pointer or nullptr; an unpicked
// parameter gets zeroes when zeroes are a valid value of its type (an enum, a number, a Bool, a CName = None, a null
// handle, a zero vector), else the call is refused.
template <class Pick>
bool pet_args(CBaseFunction *fn, StackArgs_t &args, std::vector<ArgBox> &boxes, Pick pick)
{
	boxes.clear();
	boxes.reserve(fn->params.size());
	std::vector<std::string> seen;
	for (uint32_t i = 0; i < fn->params.size(); i++)
	{
		rtti::IType *t = fn->params[i]->type;
		const std::string tn = type_name(t);
		int nth = 0;
		for (auto &s : seen)
			if (s == tn)
				nth++;
		seen.push_back(tn);
		void *v = pick(tn, nth);
		if (!v)
		{
			const bool zero_ok = (t && t->GetType() == rtti::ERTTIType::Enum) || tn == "Bool" || tn == "Float" ||
				tn == "Int32" || tn == "Uint32" || tn == "Int64" || tn == "Uint64" || tn == "Uint8" || tn == "CName" ||
				tn == "Vector4" || tn == "Vector3" || tn == "Quaternion" || tn == "EulerAngles" || tn == "TweakDBID" || tn == "entEntityID" ||
				tn.rfind("handle:", 0) == 0 || tn.rfind("whandle:", 0) == 0;
			if (!zero_ok)
			{
				logf("pet: %s - parameter %u of type %s: no value, the call is not made", fn_sig(fn).c_str(), i, tn.c_str());
				return false;
			}
			boxes.push_back(ArgBox{});
			std::memset(boxes.back().b, 0, sizeof(ArgBox));
			v = boxes.back().b;
		}
		args.emplace_back(t, v);
	}
	return true;
}

// Codeware's DynamicEntitySystem (a RED4ext plugin; the vanilla game has no script spawner of an .ent - CET's
// exEntitySpawner is CET's): a DynamicEntitySpec (templatePath, position, orientation, ...) handed to CreateEntity. Every
// property is set only when its RTTI type is the one expected; the spec's properties and CreateEntity's signature are
// logged once.
IScriptable *codeware_des()
{
	static const char *const kDes[] = { "DynamicEntitySystem", nullptr };
	return game_system(kDes);
}

bool pet_spawn_codeware(const char *ent_path, const Vector4 &pos, const Quaternion &rot, ent::EntityID &out)
{
	CClass *spec_cls = find_class("DynamicEntitySpec");
	IScriptable *des = codeware_des();
	if (!spec_cls || !des)
	{
		logf("pet: no Codeware (DynamicEntitySpec %p, DynamicEntitySystem %p)", spec_cls, des);
		return false;
	}
	CBaseFunction *create = des->GetType()->GetFunction("CreateEntity");
	static bool said = false;
	if (!said)
	{
		said = true;
		DynArray<CProperty *> props;
		spec_cls->GetProperties(props);
		std::string line;
		for (CProperty *pr : props)
			line += std::string(" ") + (pr->name.ToString() ? pr->name.ToString() : "?") + ":" + type_name(pr->type);
		logf("pet: DynamicEntitySpec props:%s", line.c_str());
		logf("pet: DynamicEntitySystem %s", fn_sig(create).c_str());
	}
	if (!create || create->params.size() != 1 || type_name(create->params[0]->type) != "handle:DynamicEntitySpec" ||
		!create->returnType || type_name(create->returnType->type) != "entEntityID")
	{
		logf("pet: CreateEntity not as expected - not called");
		return false;
	}
	Handle<IScriptable> spec(static_cast<IScriptable *>(spec_cls->CreateInstance(true)));
	if (!spec)
		return false;
	red::ResourceReferenceScriptToken tok{};
	tok.resource = RaRef<CResource>(ResourcePath(ent_path));
	bool yes = true, no = false;
	auto put = [&](const char *name, const char *want, void *v) {
		CProperty *pr = spec_cls->GetProperty(name);
		if (!pr || type_name(pr->type) != want)
		{
			logf("pet: spec.%s: %s, not %s - not set", name, pr ? type_name(pr->type).c_str() : "missing", want);
			return;
		}
		pr->type->Assign(pr->GetValuePtr<uint8_t>(spec.GetPtr()), v);
	};
	Vector4 p = pos;
	Quaternion q = rot;
	put("templatePath", "raRef:CResource", &tok.resource);
	put("position", "Vector4", &p);
	put("orientation", "Quaternion", &q);
	put("alwaysSpawned", "Bool", &yes);
	put("spawnInView", "Bool", &yes);
	put("persistState", "Bool", &no);
	put("persistSpawn", "Bool", &no);
	StackArgs_t args;
	args.emplace_back(create->params[0]->type, &spec);
	out = ent::EntityID{};
	const bool ok = ExecuteFunction(des, create, &out, args);
	logf("pet: Codeware CreateEntity(%s) ok=%d id=%llu", ent_path, ok, static_cast<unsigned long long>(out.hash));
	return ok && out.hash;
}

void pet_despawn_codeware(ent::EntityID id)
{
	IScriptable *des = codeware_des();
	CBaseFunction *del = des ? des->GetType()->GetFunction("DeleteEntity") : nullptr;
	if (!del || del->params.size() != 1 || type_name(del->params[0]->type) != "entEntityID")
	{
		logf("pet: DeleteEntity %s - not called", fn_sig(del).c_str());
		return;
	}
	StackArgs_t args;
	args.emplace_back(del->params[0]->type, &id);
	bool ok = false;
	const bool ran = ExecuteFunction(des, del, del->returnType ? &ok : nullptr, args);
	logf("pet: Codeware DeleteEntity ran=%d ok=%d", ran, ok);
}

// WorkspotGameSystem.IsActorInWorkspot(V)
bool pet_in_workspot(const Handle<IScriptable> &ws, const Handle<IScriptable> &player)
{
	CBaseFunction *is = ws ? ws->GetType()->GetFunction("IsActorInWorkspot") : nullptr;
	if (!is || !player || !is->returnType || type_name(is->returnType->type) != "Bool")
		return false;
	Handle<IScriptable> pl = player;
	StackArgs_t args;
	std::vector<ArgBox> boxes;
	bool in = false;
	return pet_args(is, args, boxes, [&](const std::string &tn, int nth) -> void * {
		return (tn.rfind("handle:", 0) == 0 || tn.rfind("whandle:", 0) == 0) && nth == 0 ? &pl : nullptr;
	}) && ExecuteFunction(ws.GetPtr(), is, &in, args) && in;
}

// SendFastExitSignal(V): out of the workspot now (a short blend), the slow exit when the fast one fails
void pet_fast_exit(const Handle<IScriptable> &ws, const Handle<IScriptable> &player)
{
	CBaseFunction *fast = ws ? ws->GetType()->GetFunction("SendFastExitSignal") : nullptr;
	if (!fast || !player)
		return;
	Handle<IScriptable> pl = player;
	StackArgs_t args;
	std::vector<ArgBox> boxes;
	bool no = false, yes = true;
	if (pet_args(fast, args, boxes, [&](const std::string &tn, int nth) -> void * {
			if (tn.rfind("handle:", 0) == 0 || tn.rfind("whandle:", 0) == 0)
				return nth == 0 ? &pl : nullptr;
			if (tn == "Bool")
				return nth == 1 ? &yes : &no; // playSlowExitIfFailed
			return nullptr;
		}))
		logf("pet: SendFastExitSignal %d", ExecuteFunction(ws.GetPtr(), fast, nullptr, args));
}

// V's hand on her head, as the add-on's touch (provider API 9): every frame from his clip's start until his palm is off
// her (pet_clip::touching), the world position
// of the RightHand slot of his ItemAttachmentSlots - the slot his weapons hang on, so it follows the first-person arms - as
// a sphere of PetTouchR metres (the wrist bone; the palm reaches ahead of it). A raw fact: whether it is on her head, and
// how her head and hair give under it, is her engine's reading - and whether it is a STROKE: an engine that reads touches
// raises head_stroke_start/end itself. Only when it does not (an older engine, an older add-on, PetTouch = 0, no hand
// found) does the core cue them, as before the touch (PetCue = 0: never). The two natives are looked up once and their
// signatures logged; a call that does not fit them is not made.
struct PetHand
{
	bool looked = false, on = false, said = false, warned = false, cued = false, cue_ok = true;
	CBaseFunction *find = nullptr, *slot = nullptr;
	CClass *slot_class = nullptr;
	WeakHandle<IScriptable> comp; // weak: a load takes it with V
	float r = 0.12f;
	ULONGLONG log_at = 0;
	bool touch_over = false; // his palm has left her (pet_clip::touching), the clip still takes his arm back
	unsigned logged = 0, failed = 0;
	// PetIK: V's hand aimed at her real head by the game's own hand IK: the graph holds his wrist at the clip's wrist +
	// playerIK's point (the clip keys rightHandWorldSpace = 1 all through). The point is V's own place until the hand goes
	// out, then her head bone - the clip's head bone (C), eased over by pet_clip::aim, and back as the hand leaves her.
	int ik = 0; // 0 off, 1 playerIK + WorkspotIK (in the game the wrist within 0.03 m), 2 playerIK only, 3 WorkspotIK only
	bool ik_looked = false, ik_said = false, ik_gone = false;
	CBaseFunction *apply = nullptr;
	CClass *ik_cls = nullptr, *wik_cls = nullptr;
	double root[3] = {}; // V's place when he began
	float fx = 0, fy = 1, rx = 1, ry = 0; // V's forward and right when he began
	float cx = 0.10f, cy = 0.50f, cz = 1.15f; // the clip's head bone in V's model space (right, forward, up)
	// her head (provider API 10), smoothed; the hand lies `head_up` higher (PetIKHeadUp) than in the clip
	float head_up = -0.035f, head_tau = 0.5f;
	bool head_known = false, head_said = false;
	double head[3] = {};
	ULONGLONG head_at = 0;
	// PetTouchLead: the touch sent `lead` seconds ahead along the hand's (low-passed) velocity
	float lead = 0;
	double last[3] = {}, vel[3] = {};
	ULONGLONG last_at = 0;
} g_hand;

// The pet's stroke said as cues, when her engine does not make it of the touch itself.
void pet_cue_start(const char *why)
{
	if (g_hand.cued || !g_hand.cue_ok || !g_addon.cue)
		return;
	g_addon.cue("trigger", "head_stroke_start");
	g_hand.cued = true;
	logf("pet: cue head_stroke_start (%s)", why);
}

void pet_cue_end()
{
	if (!g_hand.cued)
		return;
	if (g_addon.cue)
		g_addon.cue("trigger", "head_stroke_end");
	g_hand.cued = false;
	logf("pet: cue head_stroke_end");
}

// The raw fact `petting` (V's hand is on her, from his first frame in the workspot to his hand off her): her game
// pack holds her still on it, so her own idles do not move her head from under his hand. Said when it changes.
void pet_petting(bool on)
{
	int &said = g_petting_said;
	if (int(on) == said || !g_addon.param)
		return;
	said = int(on);
	g_addon.param("petting", on ? 1.0f : 0.0f);
	logf("pet: petting %d", int(on));
}

// Set a property of an RTTI instance only when its type is the one expected (else logged once by the caller's look).
bool put_prop(CClass *cls, IScriptable *inst, const char *name, const char *want, void *v)
{
	CProperty *pr = cls ? cls->GetProperty(name) : nullptr;
	if (!pr || type_name(pr->type) != want)
		return false;
	pr->type->Assign(pr->GetValuePtr<uint8_t>(inst), v);
	return true;
}

std::string class_props(CClass *cls)
{
	std::string line;
	if (!cls)
		return " (no class)";
	DynArray<CProperty *> props;
	cls->GetProperties(props);
	for (CProperty *pr : props)
		line += std::string(" ") + pr->name.ToString() + ":" + type_name(pr->type);
	return line;
}

// AnimationControllerComponent.ApplyFeature(V, name, feature): one anim feature for his graph, now.
bool pet_apply_feature(const Handle<IScriptable> &player, const char *input, const Handle<IScriptable> &feature)
{
	if (!g_hand.apply || !feature)
		return false;
	CName name(input);
	Handle<IScriptable> who = player;
	WeakHandle<IScriptable> weak = player;
	StackArgs_t args;
	std::vector<ArgBox> boxes;
	const bool made = pet_args(g_hand.apply, args, boxes, [&](const std::string &tn, int nth) -> void * {
		if (tn == "CName" && nth == 0)
			return &name;
		if (tn.find("AnimFeature") != std::string::npos)
			return const_cast<Handle<IScriptable> *>(&feature);
		if (tn.rfind("handle:", 0) == 0 && nth == 0)
			return &who;
		if (tn.rfind("whandle:", 0) == 0 && nth == 0)
			return &weak;
		return nullptr;
	});
	return made && ExecuteFunction(static_cast<IScriptable *>(nullptr), g_hand.apply, nullptr, args);
}

// The IK features for this frame: `on` false lets go of his hand (weight 0, not at a device).
void pet_ik_apply(const Handle<IScriptable> &player, bool on, const double world[3])
{
	if (!g_hand.ik_looked)
	{
		g_hand.ik_looked = true;
		g_hand.apply = find_class_static("entAnimationControllerComponent", "ApplyFeature");
		if (!g_hand.apply) // a class's script-visible static is registered among the global functions
			CRTTISystem::Get()->funcs.for_each([&](const CName &, CGlobalFunction *&fn) {
				const char *sn = fn ? fn->shortName.ToString() : nullptr;
				if (g_hand.apply || !sn || std::strcmp(sn, "ApplyFeature") != 0 || fn->params.size() < 3)
					return;
				if (type_name(fn->params[1]->type) == "CName" &&
					type_name(fn->params[2]->type).find("AnimFeature") != std::string::npos)
					g_hand.apply = fn;
			});
		g_hand.ik_cls = CRTTISystem::Get()->GetClass("animAnimFeature_IK");
		g_hand.wik_cls = CRTTISystem::Get()->GetClass("AnimFeature_WorkspotIK");
		logf("pet: ik: %s", fn_sig(g_hand.apply).c_str());
		logf("pet: ik: animAnimFeature_IK%s", class_props(g_hand.ik_cls).c_str());
		logf("pet: ik: AnimFeature_WorkspotIK%s", class_props(g_hand.wik_cls).c_str());
	}
	if (!g_hand.apply)
		return;
	Vector4 point{ static_cast<float>(world[0]), static_cast<float>(world[1]), static_cast<float>(world[2]), 1.0f };
	if (g_hand.ik != 3 && g_hand.ik_cls)
	{
		Handle<IScriptable> f(static_cast<IScriptable *>(g_hand.ik_cls->CreateInstance(true)));
		Vector4 normal{ 0, 0, 1, 0 };
		float weight = on ? 1.0f : 0.0f;
		const bool set = f && put_prop(g_hand.ik_cls, f.GetPtr(), "point", "Vector4", &point) &&
			put_prop(g_hand.ik_cls, f.GetPtr(), "normal", "Vector4", &normal) &&
			put_prop(g_hand.ik_cls, f.GetPtr(), "weight", "Float", &weight);
		const bool ok = set && pet_apply_feature(player, "playerIK", f);
		if (!g_hand.ik_said)
			logf("pet: ik: playerIK set %d applied %d", set, ok);
	}
	if (g_hand.ik != 2 && g_hand.wik_cls)
	{
		Handle<IScriptable> f(static_cast<IScriptable *>(g_hand.wik_cls->CreateInstance(true)));
		bool device = on;
		const bool a = f && put_prop(g_hand.wik_cls, f.GetPtr(), "isInteractingWithDevice", "Bool", &device);
		const bool b = f && put_prop(g_hand.wik_cls, f.GetPtr(), "rightHandPosition", "Vector4", &point);
		const bool ok = (a || b) && pet_apply_feature(player, "WorkspotIK", f);
		if (!g_hand.ik_said)
			logf("pet: ik: WorkspotIK device %d hand %d applied %d", a, b, ok);
	}
	g_hand.ik_said = true;
}

// V starts petting her: the touch from the next frame on, and the stroke cued only if her engine reads no touch (a NULL
// touch asks without saying anything).
void pet_hand_begin(const std::wstring &path, const Vector4 &ppos, const Quaternion &prot)
{
	g_hand.ik = static_cast<int>(ini_float(L"debug", L"PetIK", 1, path));
	{
		const float x = prot.i, y = prot.j, z = prot.k, w = prot.r;
		g_hand.fx = 2 * (x * y - w * z), g_hand.fy = 1 - 2 * (x * x + z * z);
		g_hand.rx = 1 - 2 * (y * y + z * z), g_hand.ry = 2 * (x * y + w * z);
	}
	g_hand.cx = ini_float(L"debug", L"PetIKCx", 0.10f, path);
	g_hand.cy = ini_float(L"debug", L"PetIKCy", 0.50f, path);
	g_hand.cz = ini_float(L"debug", L"PetIKCz", 1.15f, path);
	g_hand.root[0] = ppos.X, g_hand.root[1] = ppos.Y, g_hand.root[2] = ppos.Z;
	g_hand.head_up = std::clamp(ini_float(L"debug", L"PetIKHeadUp", -0.035f, path), -0.2f, 0.6f);
	g_hand.head_tau = std::clamp(ini_float(L"debug", L"PetIKHeadTau", 0.5f, path), 0.0f, 2.0f);
	g_hand.head_known = false;
	g_hand.head_said = false;
	g_hand.ik_said = false;
	g_hand.ik_gone = false;
	if (g_hand.ik)
		logf("pet: ik %d: the clip's hand aimed at her head bone %+.2f m (smoothed over %.2f s); the clip's head bone %.3f %.3f %.3f",
			g_hand.ik, g_hand.head_up, g_hand.head_tau, g_hand.cx, g_hand.cy, g_hand.cz);
	g_hand.on = ini_float(L"debug", L"PetTouch", 1, path) > 0;
	g_hand.r = std::clamp(ini_float(L"debug", L"PetTouchR", 0.12f, path), 0.0f, 0.5f);
	g_hand.lead = std::clamp(ini_float(L"debug", L"PetTouchLead", 0.06f, path), 0.0f, 0.25f);
	g_hand.last_at = 0;
	for (double &v : g_hand.vel)
		v = 0;
	if (g_hand.lead > 0)
		logf("pet: the touch %.3f s ahead of the hand (PetTouchLead)", g_hand.lead);
	g_hand.cue_ok = ini_float(L"debug", L"PetCue", 1, path) > 0;
	g_hand.touch_over = false;
	g_hand.logged = g_hand.failed = 0;
	g_hand.comp = WeakHandle<IScriptable>();
	pet_cue_end();
	if (!g_hand.on)
		pet_cue_start("PetTouch = 0");
	else if (!g_addon.touch)
		pet_cue_start("the add-on has no touch");
	else if (g_addon.touch(nullptr, 0.0f) != 1)
		pet_cue_start("her engine reads no touch");
	else
		logf("pet: her engine reads the touch: its own stroke");
}

// His palm is off her: her engine's stroke ends, and she may move again.
void pet_touch_over(const char *why)
{
	if (g_hand.touch_over)
		return;
	g_hand.touch_over = true;
	if (g_hand.said && g_addon.touch)
		g_addon.touch(nullptr, 0.0f);
	g_hand.said = false;
	pet_cue_end();
	pet_petting(false);
	logf("pet: touch over (%s)", why);
}

// V is out of the clip: his arm is his own again.
void pet_hand_end(const Handle<IScriptable> &player, const char *why)
{
	if (g_hand.on && g_hand.ik && !g_hand.ik_gone)
	{
		g_hand.ik_gone = true;
		pet_ik_apply(player, false, g_hand.root);
		logf("pet: ik: let go (%s)", why);
	}
	pet_touch_over(why);
	g_hand.on = false;
	g_hand.comp = WeakHandle<IScriptable>();
}

// One frame of her walk to the spot under the palm, in place of her follow step; true while she walks. Got there (or
// nearly, when her time is up): she stands facing V. Too far still: Pet::late, and there is no pet.
bool pet_approach_step(double dt)
{
	if (g_pet.phase != Pet::Phase::Coming || g_pet.there || g_pet.late)
		return false;
	astra::pet_approach::Her h;
	h.x = g_her.x, h.y = g_her.y, h.yaw = g_her.yaw, h.speed = g_her.speed;
	const bool there = astra::pet_approach::step(h, g_pet.spot_x, g_pet.spot_y, g_pet.v_x, g_pet.v_y, dt);
	if (dt > 0)
		g_her.vx = (h.x - g_her.x) / dt, g_her.vy = (h.y - g_her.y) / dt;
	g_her.x = h.x, g_her.y = h.y, g_her.yaw = h.yaw, g_her.speed = h.speed;
	const bool over = !there && GetTickCount64() >= g_pet.come_until;
	if (there || over)
	{
		const double left = std::hypot(g_pet.spot_x - g_her.x, g_pet.spot_y - g_her.y);
		astra::follow::halt(g_her);
		(there || left <= kPetNearEnough ? g_pet.there : g_pet.late) = true;
		logf("pet: she stands %.2f m from the spot under his palm%s", left, there ? "" : " (her time is up)");
	}
	return true;
}

Handle<IScriptable> pet_workspots()
{
	ScriptGameInstance gi;
	Handle<IScriptable> ws;
	if (g_pet.get_ws)
		invoke(nullptr, g_pet.get_ws, &ws, { &gi });
	return ws;
}

// Her spot under his palm, from where he stands and faces now.
void pet_spot(const Vector4 &ppos, const Quaternion &prot)
{
	const V3 fwd = rotate(prot, { 0, 1, 0 }), right = rotate(prot, { 1, 0, 0 });
	g_pet.v_x = ppos.X, g_pet.v_y = ppos.Y;
	g_pet.spot_x = ppos.X + fwd.x * kPetAhead + right.x * kPetRight;
	g_pet.spot_y = ppos.Y + fwd.y * kPetAhead + right.y * kPetRight;
}

void pet_drop_device()
{
	g_pet.drop_at = 0;
	g_pet.drop_tries = 0;
	if (g_pet.id.hash)
		pet_despawn_codeware(g_pet.id);
	g_pet.id = ent::EntityID{};
	g_pet.dev = WeakHandle<IScriptable>();
}

// The device's removal, when it is due: never from under V. Still in its workspot (a fast exit the game turned down), he
// is sent out again and the removal waits a second, five times at most; then it goes all the same.
void pet_drop_when_out(const Handle<IScriptable> &player, ULONGLONG now)
{
	const Handle<IScriptable> ws = pet_workspots();
	if (g_pet.drop_tries < 5 && player && pet_in_workspot(ws, player))
	{
		++g_pet.drop_tries;
		logf("pet: V is still in the workspot as the device is due to go: out again (%d)", g_pet.drop_tries);
		pet_fast_exit(ws, player);
		g_pet.drop_at = now + 1000;
		return;
	}
	pet_drop_device();
}

void pet_begin(const Handle<IScriptable> &player, const Vector4 &ppos, const Quaternion &prot, const char *why)
{
	if (g_pet.phase != Pet::Phase::None || !player || !g_her.placed)
		return;
	if (!g_pet.looked)
	{
		g_pet.looked = true;
		g_pet.find = find_class_static("ScriptGameInstance", "FindEntityByID");
		g_pet.get_ws = find_class_static("ScriptGameInstance", "GetWorkspotSystem");
		// only the shapes read here: FindEntityByID(ScriptGameInstance, entEntityID) -> handle:entEntity,
		// GetWorkspotSystem(ScriptGameInstance) -> handle:gameWorkspotGameSystem
		if (!sig_is(g_pet.find, { "ScriptGameInstance", "entEntityID" }, "handle:entEntity"))
			logf("pet: not as expected, not called: %s", fn_sig(g_pet.find).c_str()), g_pet.find = nullptr;
		if (!sig_is(g_pet.get_ws, { "ScriptGameInstance" }, "handle:gameWorkspotGameSystem"))
			logf("pet: not as expected, not called: %s", fn_sig(g_pet.get_ws).c_str()), g_pet.get_ws = nullptr;
		const Handle<IScriptable> ws = pet_workspots();
		logf("pet: %s", fn_sig(g_pet.find).c_str());
		for (const char *n : { "PlayInDevice", "SendFastExitSignal", "IsActorInWorkspot" })
			logf("pet: workspot %s", fn_sig(ws ? ws->GetType()->GetFunction(n) : nullptr).c_str());
	}
	if (g_pet.drop_at)
		pet_drop_device(); // the last one's, still standing
	g_her.rest.drop();
	const ULONGLONG now = GetTickCount64();
	g_pet.phase = Pet::Phase::Coming;
	g_pet.there = g_pet.late = false;
	g_pet.who = player.GetPtr();
	g_pet.player = player;
	g_pet.from_x = ppos.X, g_pet.from_y = ppos.Y;
	g_pet.come_until = now + 3500;
	pet_spot(ppos, prot);
	logf("pet: %s: she comes under his palm, %.2f m", why, std::hypot(g_pet.spot_x - g_her.x, g_pet.spot_y - g_her.y));
}

void pet_end(const Handle<IScriptable> &player, const char *why)
{
	const Pet::Phase was = g_pet.phase;
	if (was == Pet::Phase::None)
		return;
	g_pet.phase = Pet::Phase::None;
	logf("pet: over: %s", why);
	if (was == Pet::Phase::Playing)
	{
		// the clip's end lets him go by itself; before it, or with the game still holding him, the workspot's fast exit
		const Handle<IScriptable> ws = pet_workspots();
		const bool in = pet_in_workspot(ws, player);
		logf("pet: V is %s the workspot %.2f s into the clip", in ? "still in" : "out of", clock_s() - g_pet.clip_t0);
		if (in)
			pet_fast_exit(ws, player);
		pet_hand_end(player, "V left the clip");
		cam_trace_start("exit");
	}
	if (g_pet.id.hash)
		g_pet.drop_at = GetTickCount64() + 3000; // he is well out of it by then
}

// V into the device's workspot
bool pet_play(const Handle<IScriptable> &player)
{
	const Handle<IScriptable> ws = pet_workspots();
	CBaseFunction *play = ws ? ws->GetType()->GetFunction("PlayInDevice") : nullptr;
	if (!play)
		return false;
	// the workspot's camera "flavour" (the game's scripts name freeCamera, lockedCamera, unlockedCamera): freeCamera
	// leaves the player his own look, no lower than 12.5 degrees down; the clip looks down by the rest
	CName flavour("freeCamera"), comp("playerWorkspot");
	Handle<IScriptable> pl = player, dev(g_pet.dev);
	if (!dev)
		return false;
	StackArgs_t args;
	std::vector<ArgBox> boxes;
	return pet_args(play, args, boxes, [&](const std::string &tn, int nth) -> void * {
		if (tn.rfind("handle:", 0) == 0 || tn.rfind("whandle:", 0) == 0)
			return nth == 0 ? &dev : nth == 1 ? &pl : nullptr;
		if (tn == "CName") // workspotStateFlavourName, actorDataCompName (then deviceDataCompName, syncSlotName: none)
			return nth == 0 ? &flavour : nth == 1 ? &comp : nullptr;
		return nullptr;
	}) && ExecuteFunction(ws.GetPtr(), play, nullptr, args);
}

bool hand_full(const Handle<IScriptable> &player);

// Why V may not be taken into the pet now, or kept in it (`in_clip`: in its workspot); nullptr when he may. Before the
// clip it is what the prompt asks (pet_prompt_step), asked again between the press and the workspot: a fight, a car, a
// scene, a menu or a weapon drawn after the press puts no V into it. In the clip only a fight is asked: his locomotion,
// scene tier and hand slots are then the workspot's to set, and a scene that wants him takes him out of it, which
// Playing reads apart (pet_in_workspot).
const char *pet_busy(const Handle<IScriptable> &player, bool in_clip)
{
	const auto &v = g_facts.value;
	const auto &ok = g_facts.ok;
	if (!player)
		return "no V";
	if (ok[0] && v[0] == kInCombat)
		return "a fight";
	if (in_clip)
		return nullptr;
	if (!g_world_now)
		return "his world is not on screen";
	if (!ok[0] || !ok[1] || !ok[2])
		return "his state is not known";
	if (v[2] > kSceneTier1)
		return "a scene";
	if (v[1] != kLocomotionDefault)
		return "he is not on foot";
	if (hand_full(player))
		return "his hands are full";
	return nullptr;
}

// A pet that failed on the way to the clip ends; three in a row and the prompt is offered no more until a load (the
// game refusing our device, its workspot not taking V: a cause that comes back at every press).
void pet_failed(const Handle<IScriptable> &player, const char *why)
{
	pet_end(player, why);
	if (++g_pet.fails >= 3 && !g_prompt.benched)
	{
		g_prompt.benched = true;
		logf("prompt: %d pets in a row did not come to the clip: offered no more until a load", g_pet.fails);
	}
}

void pet_step(const Handle<IScriptable> &player, const Vector4 &ppos, const Quaternion &prot)
{
	const ULONGLONG now = GetTickCount64();
	if (g_pet.who != player.GetPtr() && (g_pet.phase != Pet::Phase::None || g_pet.drop_at))
	{
		// a load, another session: the device and his workspot went with the old one
		logf("pet: V is another: let go");
		g_pet.phase = Pet::Phase::None;
		g_pet.id = ent::EntityID{};
		g_pet.dev = WeakHandle<IScriptable>();
		g_pet.drop_at = 0;
		pet_hand_end(player, "another V");
	}
	// a load (another V) gives back what failures took
	static const IScriptable *seen = nullptr;
	if (player.GetPtr() != seen)
	{
		seen = player.GetPtr();
		g_pet.fails = 0;
		if (g_prompt.benched)
		{
			g_prompt.benched = false;
			g_prompt.puts = 0;
			logf("prompt: another V: offered again");
		}
	}
	if (now >= g_pet.lab_at)
	{
		g_pet.lab_at = now + 300;
		const int lab = static_cast<int>(ini_float(L"debug", L"PetLab", 0, g_dir + L"AstraRED4.ini"));
		if (lab != g_pet.lab)
		{
			g_pet.lab = lab;
			lab ? pet_begin(player, ppos, prot, "PetLab") : pet_end(player, "PetLab = 0");
		}
	}
	if (g_prompt.pressed.exchange(false))
		pet_begin(player, ppos, prot, "the player's press");
	// [her] Petting = 0 while one is under way: it ends now, not at the clip's end
	if (!g_set.petting && !g_pet.lab && g_pet.phase != Pet::Phase::None)
		pet_end(player, "Petting = 0");
	switch (g_pet.phase)
	{
	case Pet::Phase::None:
		break;
	case Pet::Phase::Coming:
		pet_spot(ppos, prot);
		if (g_pet.late)
			pet_end(player, "she could not get to him in time");
		else if (std::hypot(ppos.X - g_pet.from_x, ppos.Y - g_pet.from_y) > kPetWalkOff)
			pet_end(player, "he walked off");
		else if (const char *busy = pet_busy(player, false))
			pet_end(player, busy);
		else if (g_pet.there)
		{
			g_pet.phase = Pet::Phase::Making;
			g_pet.made_at = now;
			g_pet.made_sim = g_sim_now;
			if (!pet_spawn_codeware(kPetEnt, ppos, prot, g_pet.id))
				pet_failed(player, "no device");
		}
		break;
	case Pet::Phase::Making:
	{
		ScriptGameInstance gi;
		Handle<IScriptable> dev;
		if (g_pet.find)
			invoke(nullptr, g_pet.find, &dev, { &gi, &g_pet.id });
		if (!dev)
		{
			// 3 s of the world's time (a menu or a load in between holds it); the wall's where it is not read
			const bool over = g_pet.made_sim && g_sim_now ? g_sim_now - g_pet.made_sim > 30000000ull : now - g_pet.made_at > 3000;
			if (over)
				pet_failed(player, "the device did not appear in 3 s"); // astra_pet.archive is not there, or the game refused it
			break;
		}
		g_pet.dev = dev;
		logf("pet: device %s after %llu ms", dev->GetType()->name.ToString(), now - g_pet.made_at);
		if (const char *busy = pet_busy(player, false))
		{
			pet_end(player, busy);
			break;
		}
		if (!pet_play(player))
		{
			pet_failed(player, "PlayInDevice was not made");
			break;
		}
		g_pet.fails = 0;
		g_pet.phase = Pet::Phase::Playing;
		g_pet.clip_t0 = clock_s();
		g_pet.seen_at = now + 500;
		cam_trace_start("pet");
		pet_petting(true);
		// her half: the touch of V's hand, from which her engine makes the stroke her desktop's pointer makes (her
		// animation set's petted state answers it) - or, with an engine that reads no touch, the stroke cued
		pet_hand_begin(g_dir + L"AstraRED4.ini", ppos, prot);
		break;
	}
	case Pet::Phase::Playing:
		// a few frames on top: the clip starts a frame or two after PlayInDevice
		if (clock_s() - g_pet.clip_t0 >= astra::pet_clip::kLength + 0.1)
			pet_end(player, "the clip is over");
		else if (g_facts.ok[0] && g_facts.value[0] == kInCombat)
			pet_end(player, "a fight");
		else if (now >= g_pet.seen_at)
		{
			g_pet.seen_at = now + 100;
			if (const char *busy = pet_busy(player, true))
				pet_end(player, busy);
			else if (!pet_in_workspot(pet_workspots(), player))
				pet_end(player, "the game took him out");
		}
		break;
	}
	if (g_pet.drop_at && now >= g_pet.drop_at)
		pet_drop_when_out(player, now);
}

// A struct of the game's is read and written by the SDK's layout only when the game's own says the same.
bool laid_as(CClass *cls, size_t size, std::initializer_list<std::pair<const char *, size_t>> fields)
{
	if (!cls || cls->GetSize() != size)
		return false;
	for (const auto &[name, at] : fields)
	{
		CProperty *p = cls->GetProperty(name);
		if (!p || p->valueOffset != at)
			return false;
	}
	return true;
}

using HubData = game::interactions::vis::InteractionChoiceHubData;
using ChoiceData = game::interactions::vis::InteractionChoiceData;
using InfoData = game::interactions::vis::VisualizersInfo;
using DialogData = game::interactions::vis::DialogChoiceHubs;
using LootData = game::interactions::vis::LootData;

// Our archive, where the launcher lays it. Without it the device would never come, so there is no prompt either.
bool pet_archive_there()
{
	WIN32_FIND_DATAW f{};
	const HANDLE h = FindFirstFileW((g_dir + L"..\\..\\..\\archive\\pc\\mod\\astra_pet*.archive").c_str(), &f);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	FindClose(h);
	return true;
}

IScriptable *codeware_callbacks()
{
	static const char *const kCallbacks[] = { "CallbackSystem", nullptr };
	return game_system(kCallbacks);
}

// Once, for good ("sticky": Codeware drops the others with the world): telling it the keys costs nothing while the
// prompt is down, and every change of its list may put its hook into the game's input or take it out.
void pet_prompt_listen(bool on)
{
	IScriptable *keys = codeware_callbacks();
	CName what("Input/Key"), how("OnKey");
	if (!on)
	{
		if (keys && g_prompt.listener && g_prompt.unhear)
			invoke(keys, g_prompt.unhear, nullptr, { &what, &g_prompt.listener, &how });
		g_prompt.listener = Handle<IScriptable>();
		return;
	}
	g_prompt.listener = Handle<IScriptable>(static_cast<IScriptable *>(find_class("AstraPetInput")->CreateInstance(true)));
	Handle<IScriptable> handler;
	bool sticky = true;
	if (!keys || !g_prompt.listener || !invoke(keys, g_prompt.hear, &handler, { &what, &g_prompt.listener, &how, &sticky }) || !handler)
		g_prompt.able = false;
	logf("prompt: listening to the keys %d", g_prompt.able);
}

bool pet_board_ok();

void pet_prompt_look()
{
	g_prompt.looked = true;
	g_prompt.hub = find_class(HubData::NAME);
	g_prompt.info = find_class(InfoData::NAME);
	g_prompt.dialogs = find_class(DialogData::NAME);
	g_prompt.loot = find_class(LootData::NAME);
	const bool types =
		laid_as(g_prompt.hub, sizeof(HubData),
			{ { "id", offsetof(HubData, id) }, { "active", offsetof(HubData, active) }, { "title", offsetof(HubData, title) },
				{ "choices", offsetof(HubData, choices) } }) &&
		laid_as(find_class(ChoiceData::NAME), sizeof(ChoiceData),
			{ { "inputAction", offsetof(ChoiceData, inputAction) }, { "localizedName", offsetof(ChoiceData, localizedName) } }) &&
		laid_as(g_prompt.info, sizeof(InfoData),
			{ { "activeVisId", offsetof(InfoData, activeVisId) }, { "visIds", offsetof(InfoData, visIds) } }) &&
		laid_as(g_prompt.dialogs, sizeof(DialogData), { { "choiceHubs", offsetof(DialogData, choiceHubs) } }) &&
		laid_as(g_prompt.loot, sizeof(LootData), { { "isActive", offsetof(LootData, isActive) } });
	// Codeware's callback system tells our listener of the keys
	CClass *listener = find_class("AstraPetInput"), *event = find_class("KeyInputEvent");
	IScriptable *keys = codeware_callbacks();
	CClass *sys = keys ? keys->GetType() : nullptr;
	g_prompt.event_key = fn_of(event, "GetKey", {}, "EInputKey");
	g_prompt.event_action = fn_of(event, "GetAction", {}, "EInputAction");
	g_prompt.hear = fn_of(sys, "RegisterCallback", { "CName", "handle:IScriptable", "CName", "Bool" }, "handle:CallbackSystemHandler");
	g_prompt.unhear = fn_of(sys, "UnregisterCallback", { "CName", "handle:IScriptable", "CName" }, nullptr);
	const bool hears = listener && listener->GetFunction("OnKey") && g_prompt.event_key && g_prompt.event_action && g_prompt.hear && g_prompt.unhear;
	if (!hears && sys)
		logf("prompt: Codeware's %s, %s; %s, %s", fn_sig(sys->GetFunction("RegisterCallback")).c_str(), fn_sig(sys->GetFunction("UnregisterCallback")).c_str(),
			fn_sig(event ? event->GetFunction("GetKey") : nullptr).c_str(), fn_sig(event ? event->GetFunction("GetAction") : nullptr).c_str());
	const bool codeware = find_class("DynamicEntitySpec") && codeware_des(), archive = pet_archive_there();
	// the four fields of the game's UIInteractions board read and written here, each by its name: one renamed by an
	// update, and our hub could stand over a dialogue's choices it no longer sees
	const bool board = pet_board_ok();
	g_prompt.event_cls = event;
	g_prompt.able = types && hears && codeware && archive && board;
	logf("prompt: %s (the game's types %d, the listener %d, Codeware %d, astra_pet.archive %d, its board %d)",
		g_prompt.able ? "V can pet her" : "not offered", types, hears, codeware, archive, board);
	if (g_prompt.able)
		pet_prompt_listen(true);
}

// The UIInteractions blackboard and its definition.
struct UiBoard
{
	Handle<IScriptable> all, board;
	Handle<IScriptable> *def = nullptr;

	bool open()
	{
		static const char *const kBb[] = { "gameBlackboardSystem", nullptr };
		IScriptable *bbs = game_system(kBb);
		if (!bbs || !bb_field_id(all, "UIInteractions", "InteractionChoiceHub", &def))
			return false;
		// Get(the definition, a handle) -> the board, a handle
		CBaseFunction *get = bbs->GetType()->GetFunction("Get");
		if (!get || get->params.size() != 1 || !is_handle(get->params[0]->type) || !get->returnType || !is_handle(get->returnType->type))
			return false;
		return invoke(bbs, get, &board, { def }) && board;
	}
	CProperty *field_of(const char *field)
	{
		return (*def)->GetType()->GetProperty(field);
	}
	void *id(const char *field)
	{
		CProperty *p = field_of(field);
		return p ? p->GetValuePtr<uint8_t>(def->GetPtr()) : nullptr;
	}
	// GetVariant(id) -> Variant and SetVariant(id, Variant, Bool), the id of the type the definition's fields have
	CBaseFunction *get_variant(CProperty *f)
	{
		CBaseFunction *fn = board->GetType()->GetFunction("GetVariant");
		return fn && f && fn->params.size() == 1 && fn->params[0]->type == f->type && fn->returnType &&
				type_name(fn->returnType->type) == "Variant"
			? fn
			: nullptr;
	}
	CBaseFunction *set_variant(CProperty *f)
	{
		CBaseFunction *fn = board->GetType()->GetFunction("SetVariant");
		return fn && f && fn->params.size() == 3 && fn->params[0]->type == f->type && type_name(fn->params[1]->type) == "Variant" &&
				type_name(fn->params[2]->type) == "Bool"
			? fn
			: nullptr;
	}
	// the board's two calls have the shapes used here
	bool typed()
	{
		CProperty *f = field_of("InteractionChoiceHub");
		return get_variant(f) && set_variant(f);
	}
	// `field`'s value, when it holds a T (nothing was ever written there: an empty Variant)
	template <class T, class Read>
	void read(const char *field, CClass *cls, Read use)
	{
		CProperty *f = field_of(field);
		void *at = id(field);
		CBaseFunction *get = get_variant(f);
		Variant v;
		if (at && get && invoke(board.GetPtr(), get, &v, { at }) && !v.IsEmpty() && v.GetType() == cls)
			use(*static_cast<const T *>(v.GetDataPtr()));
	}
	// `field` set to a T made by the game's own constructor, then filled
	template <class T, class Fill>
	bool write(const char *field, CClass *cls, Fill fill)
	{
		CProperty *f = field_of(field);
		void *at = id(field);
		CBaseFunction *set = set_variant(f);
		Variant v(cls);
		if (!at || !set || v.IsEmpty())
			return false;
		fill(*static_cast<T *>(v.GetDataPtr()));
		bool fire = true;
		return invoke(board.GetPtr(), set, nullptr, { at, &v, &fire });
	}
};

// The game's UIInteractions board has the four fields read and written here, by their names, and its calls the shapes
// used: one renamed by an update, and our hub could stand over a dialogue's choices it no longer sees.
bool pet_board_ok()
{
	UiBoard b;
	return b.open() && b.id("InteractionChoiceHub") && b.id("VisualizersInfo") && b.id("DialogChoiceHubs") && b.id("LootData") &&
		b.typed();
}

// A setting of the game's that is a name: "ru-ru", "IK_F". Empty: not read.
std::string game_setting(const char *group_path, const char *var_name)
{
	ScriptGameInstance gi;
	Handle<IScriptable> settings, var;
	CName group(group_path), name(var_name), value;
	CBaseFunction *get_settings = find_class_static("ScriptGameInstance", "GetSettingsSystem");
	if (!get_settings || get_settings->params.size() != 1 || type_name(get_settings->params[0]->type) != "ScriptGameInstance" ||
		!get_settings->returnType || !is_handle(get_settings->returnType->type))
		return {};
	if (!invoke(nullptr, get_settings, &settings, { &gi }) || !settings)
		return {};
	// GetVar(CName, CName) -> a handle
	CBaseFunction *get_var = settings->GetType()->GetFunction("GetVar");
	if (!sig_is(get_var, { "CName", "CName" }, nullptr, true))
		return {};
	if (!invoke(settings.GetPtr(), get_var, &var, { &group, &name }) || !var)
		return {};
	if (!call(var.GetPtr(), getter(var->GetType(), "GetValue", "CName"), &value))
		return {};
	return value.ToString() ? value.ToString() : "";
}

// The key the player has given the game's first choice (Choice1 in its inputUserMappings.xml), which is the key its
// widget draws. On a gamepad it is always X / square.
int choice_key()
{
	const std::string key = game_setting("/key_bindings/SettingsLocomotion", "selectChoice");
	const CName name(key.c_str());
	if (const CEnum *keys = CRTTISystem::Get()->GetEnum("EInputKey"); keys && !key.empty())
		for (uint32_t i = 0; i < keys->hashList.size() && i < keys->valueList.size(); i++)
			if (keys->hashList[i] == name)
				return static_cast<int>(keys->valueList[i]);
	return static_cast<int>(EInputKey::IK_F);
}

// Is a thing in his right hand - a weapon, a tool? She is petted with an empty one.
bool hand_full(const Handle<IScriptable> &player)
{
	IScriptable *tx = transactions();
	CBaseFunction *get = tx ? fn_of(tx->GetType(), "GetItemInSlot", { "handle:gameObject", "TweakDBID" }, "handle:gameItemObject") : nullptr;
	Handle<IScriptable> pl = player, item;
	TweakDBID slot("AttachmentSlots.WeaponRight");
	return !get || !invoke(tx, get, &item, { &pl, &slot }) || item;
}

// Our hub into the game's widget, or out of it. What the game has put there itself is never touched.
void pet_prompt_put(UiBoard &b, bool on)
{
	const std::string lang = on ? game_setting("/language", "OnScreen") : std::string();
	const char *text = astra::pet_prompt::choice(lang);
	bool hub_ours = on, info_ours = on;
	if (!on)
	{
		b.read<HubData>("InteractionChoiceHub", g_prompt.hub, [&](const HubData &h) { hub_ours = h.id == kPromptId; });
		b.read<InfoData>("VisualizersInfo", g_prompt.info, [&](const InfoData &i) { info_ours = i.activeVisId == kPromptId; });
	}
	bool hub_ok = true, info_ok = true;
	if (hub_ours)
		hub_ok = b.write<HubData>("InteractionChoiceHub", g_prompt.hub, [&](HubData &h) {
			h.id = kPromptId;
			h.active = on;
			if (!on)
				return;
			h.title = CString("Astra");
			ChoiceData c{};
			c.inputAction = CName("Choice1");
			c.localizedName = CString(text);
			h.choices.PushBack(c);
		});
	if (info_ours)
		info_ok = b.write<InfoData>("VisualizersInfo", g_prompt.info, [&](InfoData &i) {
			i.activeVisId = on ? kPromptId : -1;
			if (on)
				i.visIds.PushBack(kPromptId);
		});
	const bool ok = hub_ok && info_ok;
	// up while our hub is in the board: put there, or not taken out of it (then the next step takes it out again)
	g_prompt.up = on ? hub_ok : hub_ours && !hub_ok;
	if (g_prompt.up && on)
		g_prompt.key = choice_key();
	g_prompt.up_now = on && ok;
	if (g_prompt.said++ < 40)
		logf("prompt: %s %d (%s: %s, key %d)", on ? "shown" : "taken away", ok, lang.c_str(), on ? text : "", g_prompt.key.load());
}

// The root of the game's widget that draws the prompt, found through Codeware (the HUD layer's controllers).
Handle<IScriptable> pet_prompt_widget()
{
	if (Handle<IScriptable> w(g_prompt.widget); w)
		return w;
	const ULONGLONG now = GetTickCount64();
	if (now < g_prompt.widget_at)
		return {};
	g_prompt.widget_at = now + 5000;
	static const char *const kInk[] = { "inkSystem", nullptr };
	IScriptable *ink = game_system(kInk);
	CName hud("inkHUDLayer");
	Handle<IScriptable> layer;
	DynArray<WeakHandle<IScriptable>> all;
	if (!ink || !invoke(ink, fn_of(ink->GetType(), "GetLayer", { "CName" }, "handle:inkLayerWrapper"), &layer, { &hud }) || !layer ||
		!call(layer.GetPtr(), getter(layer->GetType(), "GetGameControllers", "array:whandle:"), &all))
	{
		logf("prompt: the game's HUD is not read (Codeware's inkSystem %p; %s; %s): it stands at its own place", ink,
			fn_sig(ink ? ink->GetType()->GetFunction("GetLayer") : nullptr).c_str(),
			fn_sig(layer ? layer->GetType()->GetFunction("GetGameControllers") : nullptr).c_str());
		return {};
	}
	for (auto &one : all)
	{
		const Handle<IScriptable> c(one);
		if (!c || c->GetType()->name != CName("interactionWidgetGameController"))
			continue;
		WeakHandle<IScriptable> root;
		if (!call(c.GetPtr(), getter(c->GetType(), "GetRootWidget", "whandle:inkWidget"), &root))
		{
			logf("prompt: its widget is not read (%s): it stands at its own place", fn_sig(c->GetType()->GetFunction("GetRootWidget")).c_str());
			return {};
		}
		Handle<IScriptable> w(root);
		g_prompt.move = nullptr;
		for (CClass *cls = w ? w->GetType() : nullptr; cls && !g_prompt.move; cls = cls->parent)
			for (CClassFunction *fn : cls->funcs)
				if (fn->shortName == CName("SetTranslation") && fn->params.size() == 1 && type_name(fn->params[0]->type) == "Vector2")
					g_prompt.move = fn;
		logf("prompt: its widget %s, SetTranslation %p", w ? w->GetType()->name.ToString() : "none", g_prompt.move);
		if (g_prompt.move)
			g_prompt.widget = root;
		return w;
	}
	std::string names;
	for (auto &one : all)
		if (const Handle<IScriptable> c(one); c && names.size() < 1500)
			names += std::string(names.empty() ? "" : ", ") + c->GetType()->name.ToString();
	logf("prompt: its widget is not among the HUD's %u (%s): it stands at its own place", all.size(), names.c_str());
	return {};
}

// Beside her, not under her (common/pet_prompt.hpp, aside); 0 is its own place, where the game's own prompts stand.
void pet_prompt_move(float to)
{
	const Handle<IScriptable> w = pet_prompt_widget();
	if (!w || !g_prompt.move)
		return;
	Vector2 by{ to * 1080.0f, 0.0f }; // the HUD is laid out 2160 units high
	if (invoke(w.GetPtr(), g_prompt.move, nullptr, { &by }) && to != g_prompt.aside && g_prompt.said++ < 60)
		logf("prompt: moved %.2f half-heights aside", to);
	g_prompt.aside = to;
}

// Her span across the picture of the game's camera.
astra::pet_prompt::Span pet_prompt_her(const Transform &cam, float fov)
{
	const V3 f = rotate(cam.orientation, { 0, 1, 0 }), r = rotate(cam.orientation, { 1, 0, 0 });
	const V3 to{ g_her.x - cam.position.X, g_her.y - cam.position.Y, g_her.z + 0.95 * her_scale() - cam.position.Z }; // her chest
	return astra::pet_prompt::span_of_her(static_cast<float>(to.x * r.x + to.y * r.y + to.z * r.z),
		static_cast<float>(to.x * f.x + to.y * f.y + to.z * f.z), fov, static_cast<float>(her_scale()));
}

// Ten times a second while she is near: may the prompt show now, and is it there.
void pet_prompt_step(const Handle<IScriptable> &player, const Vector4 &ppos, const Transform &cam, float fov, bool world)
{
	const V3 look = rotate(cam.orientation, { 0, 1, 0 });
	const ULONGLONG now = GetTickCount64();
	if (now < g_prompt.at)
		return;
	g_prompt.at = now + 100;
	if (!g_prompt.up && (!g_set.petting || !player || !g_her.placed ||
							std::hypot(g_her.x - ppos.X, g_her.y - ppos.Y) > astra::pet_prompt::Prompt::kFar))
		return;
	if (!g_prompt.looked && player)
		pet_prompt_look();
	if ((!g_prompt.able || g_prompt.benched) && !g_prompt.up)
		return;
	UiBoard b;
	if (!b.open())
		return;
	astra::pet_prompt::Facts f;
	f.to_her_x = static_cast<float>(g_her.x - ppos.X), f.to_her_y = static_cast<float>(g_her.y - ppos.Y);
	f.rise = static_cast<float>(g_her.z - ppos.Z);
	f.look_x = static_cast<float>(look.x), f.look_y = static_cast<float>(look.y);
	f.petting = g_pet.phase != Pet::Phase::None;
	const auto &v = g_facts.value;
	const auto &ok = g_facts.ok;
	const bool full = player && hand_full(player);
	// her picture on screen now (provider API 10: none for a quarter of a second, her engine closed or gone, says 0):
	// with no Astra to see there is nothing to pet, and the hand's aim needs her head anyway
	double head_gl[3];
	const bool seen = g_addon.head && g_addon.head(head_gl) == 1;
	f.free = world && g_set.petting && !g_her.rest.resting() && astra::pet_prompt::within_reach(her_scale()) && g_prompt.able && !g_prompt.benched && seen && player && g_her.placed && ok[0] && ok[1] && ok[2] &&
		v[0] != kInCombat && v[1] == kLocomotionDefault && v[2] <= kSceneTier1 && !(ok[3] && v[3] == kVisionFocus) && !full;
	// the same widgets show the game's own: a door's hub, a dialogue's list, the loot's
	bool ours = false;
	int hubs = 0, loot = 0, theirs = 0;
	b.read<HubData>("InteractionChoiceHub", g_prompt.hub, [&](const HubData &h) {
		ours = h.active && h.id == kPromptId;
		theirs = h.active && h.id != kPromptId && h.choices.Size() > 0;
	});
	b.read<DialogData>("DialogChoiceHubs", g_prompt.dialogs, [&](const DialogData &d) { hubs = static_cast<int>(d.choiceHubs.Size()); });
	b.read<LootData>("LootData", g_prompt.loot, [&](const LootData &l) { loot = l.isActive; });
	f.game_choices = theirs || hubs || loot;
	const bool show = g_prompt.when.step(now, f);
	// what decides it, when that changes: the one line to read when the prompt does not come
	static unsigned was = ~0u;
	const unsigned is = (show ? 1u : 0u) | (f.free ? 2u : 0u) | (theirs ? 4u : 0u) | (hubs ? 8u : 0u) | (loot ? 16u : 0u) |
		(f.petting ? 32u : 0u) | (full ? 64u : 0u) | (seen ? 128u : 0u);
	if (is != was && g_prompt.said < 60)
	{
		was = is, ++g_prompt.said;
		logf("prompt: show %d: her %.2f m, free %d (world %d, her picture %d, combat %d, locomotion %d, high level %d, vision %d, "
			 "hand full %d), the game's own: hub %d, dialogues %d, loot %d; petting %d",
			show, std::hypot(f.to_her_x, f.to_her_y), f.free, world, seen, v[0], v[1], v[2], v[3], full, theirs, hubs, loot, f.petting);
	}
	if (ours)
		g_prompt.puts = 0;
	if (show && (!g_prompt.up || !ours))
	{
		if (++g_prompt.puts > 20) // it never stays there: not a widget of this game's shape
		{
			logf("prompt: it does not stay in the game's widget: offered no more until a load");
			g_prompt.benched = true;
			if (g_prompt.up)
				pet_prompt_put(b, false);
			pet_prompt_move(0); // the game's own prompts (a door, the loot) back in their place
			return;
		}
		pet_prompt_move(astra::pet_prompt::aside(pet_prompt_her(cam, fov), g_prompt.aside));
		g_prompt.covered_at = now;
		pet_prompt_put(b, true);
	}
	else if (!show && g_prompt.up)
	{
		pet_prompt_put(b, false);
		pet_prompt_move(0);
	}
	else if (show)
	{
		// she walked over it: it steps out from under her, once she has stood there a moment
		const float to = astra::pet_prompt::aside(pet_prompt_her(cam, fov), g_prompt.aside);
		if (to == g_prompt.aside)
			g_prompt.covered_at = now;
		else if (now - g_prompt.covered_at >= 300)
			pet_prompt_move(to);
	}
}

// Codeware told the listener of a key. The game takes a choice when its button comes up, and so does this: down and up
// while the prompt is there.
void pet_prompt_key(void *event)
{
	if (g_core_exiting || !g_prompt.up_now || !g_prompt.event_key || !g_prompt.event_action || !g_prompt.event_cls || !event)
	{
		g_prompt.down = 0;
		return;
	}
	IScriptable *ev = static_cast<Handle<IScriptable> *>(event)->GetPtr();
	if (!ev || !ev->GetType()->IsA(g_prompt.event_cls))
		return;
	auto key = EInputKey::IK_None;
	auto action = EInputAction::IACT_None;
	if (!invoke(ev, g_prompt.event_key, &key, {}) || !invoke(ev, g_prompt.event_action, &action, {}))
		return;
	static std::atomic<bool> came{ false };
	if (!came.exchange(true))
		logf("prompt: the keys come"); // once, and never which: they are the player's
	const int k = static_cast<int>(key);
	if (k != g_prompt.key && key != EInputKey::IK_Pad_X_SQUARE)
		return;
	if (action == EInputAction::IACT_Press)
		g_prompt.down = k;
	else if (action == EInputAction::IACT_Release && g_prompt.down == k)
		g_prompt.down = 0, g_prompt.pressed = true;
}

// The core goes (the game's end, a dev build's swap): nothing of ours stays in the game's widget or among its listeners.
void pet_prompt_gone()
{
	if (g_prompt.up)
	{
		UiBoard b;
		if (b.open())
			pet_prompt_put(b, false);
		pet_prompt_move(0);
	}
	if (g_prompt.listener)
		pet_prompt_listen(false);
}

void pet_hand(const Handle<IScriptable> &player)
{
	if (!g_hand.on || g_pet.phase != Pet::Phase::Playing)
		return;
	const double t = clock_s() - g_pet.clip_t0;
	if (!astra::pet_clip::touching(t))
		pet_touch_over("his palm is off her");
	const ULONGLONG now = GetTickCount64();
	// his hand cannot be read: the stroke is cued instead, the clip goes on at its own place; its end ends the stroke
	auto stop = [&player](const char *why) {
		logf("pet: no hand to aim or to tell (%s)", why);
		if (g_hand.ik && !g_hand.ik_gone)
			pet_ik_apply(player, false, g_hand.root);
		g_hand.ik_gone = true;
		if (g_hand.said && g_addon.touch)
			g_addon.touch(nullptr, 0.0f);
		g_hand.said = g_hand.on = false;
		g_hand.comp = WeakHandle<IScriptable>();
		pet_cue_start(why);
	};
	if (!g_addon.touch)
	{
		if (!g_hand.warned)
			logf("pet: the add-on has no astra_provider_touch (older than provider API 9): no touch");
		g_hand.warned = true;
		g_hand.on = false;
		return;
	}
	if (!g_hand.looked)
	{
		g_hand.looked = true;
		g_hand.find = player->GetType()->GetFunction("FindComponentByName");
		g_hand.slot_class = CRTTISystem::Get()->GetClass("entSlotComponent");
		g_hand.slot = g_hand.slot_class ? g_hand.slot_class->GetFunction("GetSlotTransform") : nullptr;
		logf("pet: hand: %s", fn_sig(g_hand.find).c_str());
		logf("pet: hand: %s", fn_sig(g_hand.slot).c_str());
		// only the shapes read here: FindComponentByName(CName) -> a handle, GetSlotTransform(CName, out WorldTransform) -> Bool
		if (g_hand.find && (g_hand.find->params.size() != 1 || type_name(g_hand.find->params[0]->type) != "CName" ||
							   !g_hand.find->returnType || type_name(g_hand.find->returnType->type).rfind("handle:", 0) != 0))
			g_hand.find = nullptr;
		if (g_hand.slot && (!g_hand.slot->returnType || type_name(g_hand.slot->returnType->type) != "Bool"))
			g_hand.slot = nullptr;
	}
	if (!g_hand.find || !g_hand.slot)
		return stop("no hand natives");
	Handle<IScriptable> comp = g_hand.comp.Lock();
	if (!comp)
	{
		CName name("ItemAttachmentSlots");
		invoke(player.GetPtr(), g_hand.find, &comp, { &name });
		if (!comp || !comp->GetType()->IsA(g_hand.slot_class))
			return stop(comp ? "ItemAttachmentSlots is not a slot component" : "V has no ItemAttachmentSlots");
		logf("pet: hand: V's ItemAttachmentSlots is a %s", comp->GetType()->GetName().ToString());
		g_hand.comp = comp;
	}
	WorldTransform wt{};
	CName bone("RightHand");
	bool ok = false;
	StackArgs_t args;
	std::vector<ArgBox> boxes;
	const bool made = pet_args(g_hand.slot, args, boxes, [&](const std::string &tn, int nth) -> void * {
		if (tn == "CName" && nth == 0)
			return &bone;
		if (tn == "WorldTransform" && nth == 0)
			return &wt;
		return nullptr;
	});
	if (!made)
		return stop("GetSlotTransform takes what is not given");
	if (!ExecuteFunction(comp.GetPtr(), g_hand.slot, &ok, args) || !ok)
	{
		if (g_hand.failed++ < 5)
			logf("pet: hand: GetSlotTransform(RightHand) gave nothing");
		return;
	}
	const double x = wt.Position.x.Bits / 131072.0, y = wt.Position.y.Bits / 131072.0, z = wt.Position.z.Bits / 131072.0;
	if (g_hand.ik && !g_hand.ik_gone)
	{
		// her head as her picture last showed it (glTF world), smoothed: she leans into the palm and it follows her, the
		// quick sway of her head under it is not chased (it is the hand's own doing)
		double gl[3];
		if (g_addon.head && g_addon.head(gl) == 1)
		{
			const astra::feet::Game h = astra::feet::from_gl(gl);
			const double k = g_hand.head_known && g_hand.head_tau > 0
				? 1.0 - std::exp(-double(now - g_hand.head_at) / 1000.0 / g_hand.head_tau)
				: 1.0;
			g_hand.head[0] += (h.x - g_hand.head[0]) * k;
			g_hand.head[1] += (h.y - g_hand.head[1]) * k;
			g_hand.head[2] += (h.z - g_hand.head[2]) * k;
			g_hand.head_known = true;
			g_hand.head_at = now;
		}
		if (!g_hand.head_said)
		{
			g_hand.head_said = true;
			logf("pet: ik: %s", g_hand.head_known ? "her head from her picture"
				: g_addon.head ? "no head in her picture yet: the clip's own place until there is"
				: "the add-on has no astra_provider_head (older than provider API 10): the clip's own place");
		}
		const double w = g_hand.head_known ? astra::pet_clip::aim(t) : 0.0;
		const double real[3] = { g_hand.head[0] - (g_hand.rx * g_hand.cx + g_hand.fx * g_hand.cy),
			g_hand.head[1] - (g_hand.ry * g_hand.cx + g_hand.fy * g_hand.cy), g_hand.head[2] + g_hand.head_up - g_hand.cz };
		double point[3];
		for (int i = 0; i < 3; ++i)
			point[i] = g_hand.root[i] + (real[i] - g_hand.root[i]) * w;
		pet_ik_apply(player, true, point);
	}
	double at[3];
	{
		const double p[3] = { x, y, z };
		double ahead[3] = { x, y, z };
		if (g_hand.lead > 0)
		{
			const double dt = g_hand.last_at ? double(now - g_hand.last_at) / 1000.0 : 0;
			if (dt > 0 && dt < 0.25)
			{
				const double k = 1.0 - std::exp(-dt / 0.06);
				for (int i = 0; i < 3; ++i)
					g_hand.vel[i] += ((p[i] - g_hand.last[i]) / dt - g_hand.vel[i]) * k;
			}
			else if (dt >= 0.25)
				for (double &v : g_hand.vel)
					v = 0;
			if (dt > 0 || !g_hand.last_at)
			{
				for (int i = 0; i < 3; ++i)
					g_hand.last[i] = p[i];
				g_hand.last_at = now;
			}
			for (int i = 0; i < 3; ++i)
				ahead[i] = p[i] + g_hand.vel[i] * g_hand.lead;
		}
		to_gl({ ahead[0], ahead[1], ahead[2] }, at);
	}
	if (!g_hand.touch_over)
	{
		if (g_addon.touch(at, g_hand.r) != 1)
			pet_cue_start("her engine reads no touch"); // an engine that came without touch mid-pet
		g_hand.said = true;
	}
	// where the hand is against her feet: a test's reading of whether it reaches her head (her engine says no more)
	if (now >= g_hand.log_at && g_hand.logged < 40)
	{
		g_hand.log_at = now + 250;
		++g_hand.logged;
		// the wrist against her head in V's frame: bl_pet.py prints the clip's own numbers per frame (up: + PetIKHeadUp)
		const double dx = x - g_hand.head[0], dy = y - g_hand.head[1];
		logf("pet: %.2f s: hand from V's feet up %+.3f, from her feet %+.2f %+.2f %+.2f; aim %.2f; wrist from her head: right "
			 "%+.3f fwd %+.3f up %+.3f",
			t, z - g_hand.root[2], x - g_her.x, y - g_her.y, z - g_her.z, g_hand.head_known ? astra::pet_clip::aim(t) : 0.0,
			dx * g_hand.rx + dy * g_hand.ry, dx * g_hand.fx + dy * g_hand.fy, z - g_hand.head[2]);
	}
}

void tick()
{
	TickTimer timer;
	read_settings();
	if (!g_recon_done && g_set.recon)
	{
		g_recon_done = true;
		recon();
	}
	{
		static ULONGLONG at = 0;
		const ULONGLONG now = GetTickCount64();
		if (now >= at)
		{
			at = now + 2000;
			recon2();
		}
	}
	static const char *const kCam[] = { "gameICameraSystem", "gameCameraSystem", nullptr };
	static const char *const kPlayer[] = { "cpPlayerSystem", "gameIPlayerSystem", nullptr };
	static const char *const kTime[] = { "gameITimeSystem", "gameTimeSystem", nullptr };
	IScriptable *cams = game_system(kCam);
	IScriptable *players = game_system(kPlayer);
	IScriptable *times = game_system(kTime);
	if (cams && !g_b.cam_tried)
	{
		g_b.cam_tried = true;
		g_b.cam_cls = cams->GetType();
		g_b.cam_transform = filler(g_b.cam_cls, "GetActiveCameraWorldTransform", "Transform");
		g_b.cam_fov = getter(g_b.cam_cls, "GetActiveCameraFOV", "Float");
		logf("camera system %s: transform %p fov %p", g_b.cam_cls ? g_b.cam_cls->name.ToString() : "?", g_b.cam_transform,
			g_b.cam_fov);
	}
	if (players && !g_b.player_tried)
	{
		g_b.player_tried = true;
		g_b.player_sys_cls = players->GetType();
		g_b.player_obj = getter(g_b.player_sys_cls, "GetLocalPlayerMainGameObject", "handle:");
		if (!g_b.player_obj)
			g_b.player_obj = getter(g_b.player_sys_cls, "GetLocalPlayerControlledGameObject", "handle:");
		logf("player system %s: object %p", g_b.player_sys_cls ? g_b.player_sys_cls->name.ToString() : "?", g_b.player_obj);
	}
	if (times && !g_b.time_tried)
	{
		g_b.time_tried = true;
		g_b.time_cls = times->GetType();
		g_b.paused = getter(g_b.time_cls, "IsPausedState", "Bool");
		g_b.game_stamp = getter(g_b.time_cls, "GetGameTimeStamp", "Float");
		g_b.sim_time = getter(g_b.time_cls, "GetSimTime", "EngineTime");
		g_b.game_time = getter(g_b.time_cls, "GetGameTime", "GameTime");
		logf("time system %s: paused %p stamp %p sim %p clock %p", g_b.time_cls ? g_b.time_cls->name.ToString() : "?", g_b.paused,
			g_b.game_stamp, g_b.sim_time, g_b.game_time);
	}

	static const char *const kSq[] = { "gameSpatialQueriesSystem", nullptr };
	IScriptable *sq = game_system(kSq);
	if (sq && !g_b.sq_tried)
	{
		g_b.sq_tried = true;
		CBaseFunction *fn = sq->GetType()->GetFunction("SyncRaycastByCollisionGroup");
		if (fn && fn->params.size() == 6 && type_name(fn->params[3]->type) == "physicsTraceResult")
			g_b.raycast = fn;
		logf("spatial queries %s: raycast %p", sq->GetType()->name.ToString(), g_b.raycast);
	}

	const bool bound = g_addon.bind();
	if (bound && !g_identity_sent)
	{
		g_identity_sent = true;
		if (g_addon.identity)
		{
			// [debug] Integration: the [integration] id this game's integration is installed under when it is not Astra's
			// own - a test release in another repository may not carry the astra. prefix (the catalogue refuses it
			// reserved-id) - for Astra Link's hello and its link file name the installed id
			char id[64] = "astra.cyberpunk2077";
			wchar_t w[64];
			GetPrivateProfileStringW(L"debug", L"Integration", L"", w, 64, (g_dir + L"AstraRED4.ini").c_str());
			if (w[0])
				WideCharToMultiByte(CP_UTF8, 0, w, -1, id, sizeof id, nullptr, nullptr);
			logf("identity %s", id);
			g_addon.identity(id, "Cyberpunk 2077");
		}
		if (g_addon.engine)
			g_addon.engine("redengine4");
		// her rests are asked for in here (rest_look): her engine is not to start one of its own
		if (g_addon.param)
			g_addon.param("own_rests", 1.0f);
		// a core loaded again (hot reload, a new session) starts on her feet: the seat it may have left her in is undone
		if (g_addon.anchor)
			g_addon.anchor("feet");
		if (g_addon.carried)
			g_addon.carried(0);
		logf("add-on bound, provider API version %d", g_addon.version ? g_addon.version() : 0);
	}
	present_mode(bound);
	present_report();

	// the camera
	Transform cam{};
	float fov = 0;
	const bool have_cam = fill(cams, g_b.cam_transform, &cam) && call(cams, g_b.cam_fov, &fov) && fov > 1 && fov < 179;
	if (g_set.cam_data && cams)
	{
		static ULONGLONG at = 0;
		static CBaseFunction *gd = nullptr;
		static bool tried = false;
		if (!tried)
		{
			tried = true;
			gd = getter(cams->GetType(), "GetActiveCameraData", "entCameraData");
			logf("GetActiveCameraData %p", gd);
		}
		const ULONGLONG now = GetTickCount64();
		if (gd && now >= at)
		{
			at = now + 2000;
			alignas(16) struct Raw
			{
				uint8_t b[0x90];
			} raw{};
			if (call(cams, gd, &raw))
			{
				char line[2048];
				int n = std::snprintf(line, sizeof(line), "camdata:");
				for (int i = 0; i < 0x90; i += 4)
				{
					float fv;
					std::memcpy(&fv, raw.b + i, 4);
					n += std::snprintf(line + n, sizeof(line) - n, " %02x:%g", i, fv);
				}
				logf("%s", line);
			}
		}
	}

	// the player
	Handle<IScriptable> player;
	bool have_player = call(players, g_b.player_obj, &player) && player;
	Vector4 ppos{};
	Quaternion prot{};
	if (have_player)
	{
		CClass *pc = player->GetType();
		CBaseFunction *gp = getter(pc, "GetWorldPosition", "Vector4");
		CBaseFunction *go = getter(pc, "GetWorldOrientation", "Quaternion");
		have_player = call(player.GetPtr(), gp, &ppos) && call(player.GetPtr(), go, &prot);
	}
	if (have_player)
		send_facts(player.GetPtr());
	if (have_player)
	{
		pet_step(player, ppos, prot);
		pet_hand(player);
	}
	bool paused = false;
	if (g_b.paused)
		call(times, g_b.paused, &paused);
	static const char *const kBb[] = { "gameBlackboardSystem", nullptr };
	bool in_menu_ok = false;
	const bool in_menu = bb_bool(game_system(kBb), "UI_System", "IsInMenu", in_menu_ok);
	float game_stamp = 0;
	uint64_t sim_ticks = 0;
	if (g_b.game_stamp)
		call(times, g_b.game_stamp, &game_stamp);
	if (g_b.sim_time)
		call(times, g_b.sim_time, &sim_ticks);
	bool photo_ok = false, popup_ok = false, ft_ok = false, ft2_ok = false;
	const bool photo = bb_bool(game_system(kBb), "PhotoMode", "IsActive", photo_ok);
	const bool popup = bb_bool(game_system(kBb), "UIGameData", "Popup_IsShown", popup_ok);
	const bool ft_load = bb_bool(game_system(kBb), "FastTRavelSystem", "FastTravelLoadingScreenStarted", ft_ok);
	const bool ft_done = bb_bool(game_system(kBb), "FastTRavelSystem", "FastTravelLoadingScreenFinished", ft2_ok);
	// the world stands still while frames go on - a loading screen ("press to continue" after a save loads, a fast
	// travel), the start screen: the simulation clock stops (measured 2026-12-06: GetSimTime frozen on the loading screen,
	// 10 M ticks a second in play). Neither IsInMenu nor IsPausedState says so there.
	static uint64_t last_sim = 0;
	static ULONGLONG sim_moved_at = 0;
	{
		const ULONGLONG t = GetTickCount64();
		if (sim_ticks != last_sim || !sim_moved_at)
			last_sim = sim_ticks, sim_moved_at = t;
	}
	const bool world_still = g_b.sim_time && (sim_ticks == 0 || GetTickCount64() - sim_moved_at > 250); // 0: a session being torn down or made
	// A LOAD (the world stood still with no menu and no pause to explain it) ends with the clock running ~1 s before the
	// loading screen lifts off a black frame (seen 2026-12-06: her alone on black, the progress bar still up): she waits
	// a little after one. A pause menu's stillness gives no wait - the world is there the moment it closes.
	static ULONGLONG still_since = 0, settle_until = 0;
	static bool still_was_load = false;
	{
		const ULONGLONG t = GetTickCount64();
		if (world_still)
		{
			if (!still_since)
				still_since = t, still_was_load = false;
			if (!in_menu && !paused)
				still_was_load = true;
		}
		else if (still_since)
		{
			if (still_was_load && t - still_since > 1000)
				settle_until = t + 1500;
			still_since = 0;
		}
	}
	const bool settling = GetTickCount64() < settle_until;
	// in a vehicle: his position is his seat (hidden for now - she does not stand in the road beside the car)
	bool mounted = false;
	Handle<IScriptable> vehicle;
	if (have_player)
	{
		CBaseFunction *gm = getter(player->GetType(), "GetMountedVehicle", "handle:");
		if (gm && call(player.GetPtr(), gm, &vehicle) && vehicle)
			mounted = true;
	}
	// her seat: V's seat mirrored across the car's centre line, her hips raised off its base (seat_hips_up) - only when
	// V drives (his seat on the car's left) and the vehicle is a car (a bike has no seat beside him)
	bool seated = false;
	V3 seat{}, vfwd{}, vup{};
	if (mounted && g_set.ride)
	{
		Vector4 vpos{};
		Quaternion vrot{};
		CClass *vc = vehicle->GetType();
		const char *vname = vc->name.ToString();
		const bool bike = vname && strstr(vname, "Bike");
		if (!bike && call(vehicle.GetPtr(), getter(vc, "GetWorldPosition", "Vector4"), &vpos) &&
			call(vehicle.GetPtr(), getter(vc, "GetWorldOrientation", "Quaternion"), &vrot))
		{
			const V3 right = rotate(vrot, { 1, 0, 0 }), fwd = rotate(vrot, { 0, 1, 0 }), up = rotate(vrot, { 0, 0, 1 });
			const V3 d{ ppos.X - vpos.X, ppos.Y - vpos.Y, ppos.Z - vpos.Z };
			const double lx = d.x * right.x + d.y * right.y + d.z * right.z;
			const double ly = d.x * fwd.x + d.y * fwd.y + d.z * fwd.z;
			const double lz = d.x * up.x + d.y * up.y + d.z * up.z;
			const bool taken = front_passenger_taken(vehicle.GetPtr());
			if (lx < -0.15 && !taken)
			{
				const double mx = -lx + g_set.seat_dx, my = ly + g_set.seat_hips_forward + g_set.seat_dy, mz = lz + g_set.seat_hips_up + g_set.seat_dz;
				seat = { vpos.X + right.x * mx + fwd.x * my + up.x * mz, vpos.Y + right.y * mx + fwd.y * my + up.y * mz,
					vpos.Z + right.z * mx + fwd.z * my + up.z * mz };
				vfwd = fwd, vup = up;
				seated = true;
			}
			static ULONGLONG said = 0;
			if (now_ms_for_log() >= said)
			{
				said = now_ms_for_log() + 2000;
				logf("  vehicle %s: V local (%.2f %.2f %.2f), front passenger seat %s -> %s", vname ? vname : "?", lx, ly, lz,
					taken ? "taken" : "free", seated ? "she rides beside him" : "no seat for her");
			}
		}
	}
	if (have_cam && g_set.probe)
		probe(cam, fov);
	if (have_cam)
		cam_trace(cam);

	const ULONGLONG now_ms = GetTickCount64();
	bool clock_sim = false;
	const double clock = tick_clock(sim_ticks, clock_sim);
	// a clock that changed kind (the simulation time read, or lost) starts over: the two count from different origins
	const double dt =
		g_last_clock >= 0 && clock_sim == g_last_clock_sim ? std::clamp(clock - g_last_clock, 0.0, 0.1) : 1.0 / 60;
	g_last_clock = clock, g_last_clock_sim = clock_sim;
	// how even her steps are, every 10 s, beside what GetTickCount64 would have read (the shake of 2026-12-06)
	{
		static ULONGLONG said = 0, t_prev = 0;
		static int n = 0, t_zero = 0;
		static double lo = 1, hi = 0, t_hi = 0;
		if (t_prev)
		{
			++n;
			t_zero += now_ms == t_prev;
			t_hi = std::max(t_hi, double(now_ms - t_prev));
			lo = std::min(lo, dt), hi = std::max(hi, dt);
		}
		t_prev = now_ms;
		if (now_ms >= said && n)
		{
			said = now_ms + 10000;
			logf("  her clock (%s): %d ticks, steps %.1f-%.1f ms; GetTickCount64 read 0 ms in %d of them, up to %.0f ms",
				clock_sim ? "game sim time" : "performance counter", n, lo * 1000, hi * 1000, t_zero, t_hi);
			n = t_zero = 0, lo = 1, hi = 0, t_hi = 0;
		}
	}

	if (now_ms >= g_status_at)
	{
		g_status_at = now_ms + 2000;
		const V3 f = rotate(cam.orientation, { 0, 1, 0 });
		logf("cam %d (%.2f %.2f %.2f) fwd (%.3f %.3f %.3f) fov %.2f | player %d (%.2f %.2f %.2f) | paused %d | addon %d | "
		     "her (%.2f %.2f %.2f) v %.2f %s | slowest tick %.2f ms",
			have_cam, cam.position.X, cam.position.Y, cam.position.Z, f.x, f.y, f.z, fov, have_player, ppos.X, ppos.Y, ppos.Z,
			paused, bound, g_her.x, g_her.y, g_her.z, g_her.speed,
			g_her.mode == astra::follow::Mode::Follow ? "follow" : g_her.mode == astra::follow::Mode::Roam ? "roam" : "idle", g_tick_worst_ms);
		g_tick_worst_ms = 0;
		if (have_player)
		{
			logf("  player class %s, mounted %d, ground %.2f, in menu %d (%d)", player->GetType()->name.ToString(), mounted, g_ground,
				in_menu, in_menu_ok);
			// the facts sent, and how fast the world's simulation runs against the wall clock (a Sandevistan slows the
			// world, not V: whether the simulation clock slows with it is what this line shows) and V's own dilation
			static uint64_t sim_was = 0;
			static LONGLONG qpc_was = 0;
			LARGE_INTEGER q, fq;
			QueryPerformanceCounter(&q);
			QueryPerformanceFrequency(&fq);
			const double wall = qpc_was ? double(q.QuadPart - qpc_was) / double(fq.QuadPart) : 0.0;
			const double world_speed = wall > 0.5 && sim_ticks > sim_was ? double(sim_ticks - sim_was) / 1e7 / wall : -1.0;
			sim_was = sim_ticks, qpc_was = q.QuadPart;
			float v_dilation = -1.0f;
			call(player.GetPtr(), getter(player->GetType(), "GetTimeDilationValue", "Float"), &v_dilation);
			std::string facts;
			for (int i = 0; i < PlayerFacts::kCount; ++i)
			{
				char one[48];
				std::snprintf(one, sizeof(one), " %s %d%s", PlayerFacts::kParams[i], g_facts.value[i], g_facts.ok[i] ? "" : "(?)");
				facts += one;
			}
			logf("  facts:%s | world speed %.2f, V's dilation %.2f", facts.c_str(), world_speed, v_dilation);
		}
		logf("  time stamp %.3f sim %llu still %d settling %d | photo %d (%d) popup %d (%d) ft loading %d (%d) done %d (%d)", game_stamp,
			static_cast<unsigned long long>(sim_ticks), world_still, settling, photo, photo_ok, popup, popup_ok, ft_load, ft_ok, ft_done,
			ft2_ok);
	}
	if (!bound)
		return;
	// the photo mode stops the world too (and may pause it): she stays, if [her] PhotoMode wants her there
	const bool photo_shown = photo && g_set.photo_mode;
	if (photo && !photo_shown)
		paused = true;
	// ...and a raw fact for her pack, said when it changes: `photo` (she poses there - the pack's choice)
	static int photo_said = -1;
	if (int(photo_shown) != photo_said && g_addon.param)
	{
		photo_said = int(photo_shown);
		g_addon.param("photo", photo_shown ? 1.0f : 0.0f);
	}
	const bool hidden = !have_cam || !have_player || ((paused || in_menu || world_still || settling) && !photo_shown) || (mounted && !seated);
	g_world_now = !hidden && !photo && !popup && !mounted;
	g_sim_now = sim_ticks;
	pet_prompt_step(have_player ? player : Handle<IScriptable>(), ppos, cam, fov * g_set.fov_scale, g_world_now);
	// the photo mode holds the world still: her own time there (she poses)
	say_world_rate(!hidden && !photo, sim_ticks);
	// Astra Link: she does not speak on her own over a menu, a load, the photo mode or a cinematic scene, and her AI
	// hears of V's world only once it has held a moment (link_facts::Steady: the main menu's world and a load's start
	// flicker - seen in the Link run k2, 2026-12-10)
	const bool scene = g_facts.ok[2] && g_facts.value[2] >= 3 && g_facts.value[2] <= 5;
	static astra::link_facts::Steady steady;
	const bool in_world =
		steady.step(GetTickCount64(), have_cam && have_player && !(paused || in_menu || world_still || settling));
	const bool link_quiet = !in_world || photo || scene;
	// her tools: V's world counts from the moment it held (as the context's) until a load or V gone - a pause or a menu
	// keeps it, so the player who stops to talk can still ask; an action then is `busy`
	static bool played = false;
	if (in_world)
		played = true;
	else if (!have_player || (world_still && !in_menu && !paused))
		played = false;
	astra::link_tools::Moment moment;
	moment.in_world = played && have_player;
	moment.busy = paused || in_menu || photo || scene || settling || world_still;
	serve_tools(moment, have_player ? player : Handle<IScriptable>(), mounted ? vehicle.GetPtr() : nullptr, times);
	if (hidden)
	{
		g_her.rest.away_for = 0; // a menu, a load, a car: somebody is there
		set_visible(0);
		// V is still in the world on a bike or in a full car: the context goes on (his health is read only while she is
		// shown, the main menu's world having a V of its own)
		send_link(in_world, link_quiet, {}, times, mounted);
		return;
	}
	set_visible(1);
	send_link(in_world, link_quiet, send_health(player.GetPtr(), GetTickCount64()), times, mounted);

	static bool was_seated = false;
	if (seated != was_seated)
	{
		was_seated = seated;
		g_her.rest.drop();
		if (g_addon.anchor)
			g_addon.anchor(seated ? "hips" : "feet");
		// in the car the air rides with her: her hair does not stream with the car
		if (g_addon.carried)
			g_addon.carried(seated ? 1 : 0);
		if (g_addon.cue)
			g_addon.cue(seated ? "play" : "resume", seated ? "seat" : "");
		if (!seated)
		{
			// out of the car: she gets out on her side, a metre beyond her seat, and follows from there
			const double ox = g_her.x - ppos.X, oy = g_her.y - ppos.Y;
			const double l = std::hypot(ox, oy);
			if (l > 1e-3)
				g_her.x += ox / l * 1.0, g_her.y += oy / l * 1.0;
			g_her.z = ppos.Z;
			astra::follow::halt(g_her);
		}
		logf(seated ? "she sits in the passenger seat" : "she gets out of the car");
	}
	if (seated)
	{
		g_her.x = seat.x, g_her.y = seat.y, g_her.z = seat.z;
		// not stepped here, but her arrival's puff is still let go (a save that starts in the car: live 2026-12-08)
		if (dt > 0)
			astra::follow::count_puffs(g_her, dt);
		raise_her_puffs();
		send_sun(sq, times, seat.x, seat.y, seat.z - 0.6, false);
		g_her.yaw = std::atan2(vfwd.y, vfwd.x) * 180.0 / astra::follow::PI;
		double hips[3];
		float hf[3], hu[3], zero[3] = { 0, 0, 0 };
		to_gl(seat, hips);
		to_gl(vfwd, hf);
		to_gl(vup, hu);
		// a seat is made for a person: bigger than her usual size, her head would go through the car's roof
		if (g_addon.sizes_her)
			g_addon.sizes_her(1);
		g_addon.avatar(hips, hf, hu, zero, 0.0f, 0, static_cast<float>(g_set.scale * std::min(g_addon.size_set(), 1.0)));
		double eye[3];
		float cf[3], cu[3];
		to_gl({ cam.position.X, cam.position.Y, cam.position.Z }, eye);
		to_gl(rotate(cam.orientation, { 0, 1, 0 }), cf);
		to_gl(rotate(cam.orientation, { 0, 0, 1 }), cu);
		send_camera(eye, cf, cu, fov * g_set.fov_scale);
		return;
	}

	// her placement first, then the camera (the API's order)
	const V3 pfwd = rotate(prot, { 0, 1, 0 });
	astra::follow::Player p;
	p.x = ppos.X, p.y = ppos.Y, p.z = ppos.Z;
	p.yaw = std::atan2(pfwd.y, pfwd.x) * 180.0 / astra::follow::PI;
	p.camera_dist = std::hypot(cam.position.X - ppos.X, cam.position.Y - ppos.Y);
	p.keep = g_set.keep, p.follow_start = g_set.follow_start, p.roam_radius = g_set.roam_radius, p.max_speed = g_set.max_speed, p.over = 1.0;
	p.run_off = g_set.run_off, p.calm = g_set.calm, p.jog = g_set.jog;
	g_size.fit(p, g_her, g_set.scale, g_addon.size_set(), g_addon.seen(), dt);
	static double size_said = 1;
	if (std::fabs(g_size.now - size_said) > 0.005 && g_size.now == g_addon.size_set())
	{
		size_said = g_size.now;
		logf("her size is %.0f%%: her pace x%.2f, her distances x%.2f", size_said * 100, p.pace_by, p.wider);
	}
	if (g_facts.ok[1] && g_facts.value[1] == 1) // `locomotion`: he crouches
		p.max_speed = std::min<double>(p.max_speed, g_set.crouch_speed);
	g_motion.sample(p.x, p.y, clock);
	if (g_set.block_probe && g_her.placed)
	{
		static ULONGLONG at = 0;
		if (now_ms >= at)
		{
			at = now_ms + 2000;
			block_probe(sq, g_her.x, g_her.y, g_her.z);
		}
	}
	if (g_set.ground && g_her.placed)
	{
		static ULONGLONG trace_at = 0;
		static double tx = 0, ty = 0;
		const bool moved = std::hypot(g_her.x - tx, g_her.y - ty) > 0.15;
		if (now_ms >= trace_at || moved)
		{
			trace_at = now_ms + 250;
			tx = g_her.x, ty = g_her.y;
			const double z = trace_ground(sq, g_her.x, g_her.y, g_her.z, p.z);
			if (!std::isnan(z))
				g_ground = z, g_ground_at = now_ms;
			else if (now_ms - g_ground_at > 1000)
				g_ground = NAN;
		}
	}
	static float placed_ahead = 0;
	if (g_set.place_ahead > 0 && g_set.place_ahead != placed_ahead && g_her.placed)
	{
		placed_ahead = g_set.place_ahead;
		const V3 cf = rotate(cam.orientation, { 0, 1, 0 });
		const double l = std::hypot(cf.x, cf.y);
		if (l > 1e-3)
		{
			g_her.x = cam.position.X + cf.x / l * g_set.place_ahead;
			g_her.y = cam.position.Y + cf.y / l * g_set.place_ahead;
			const double z = trace_ground(sq, g_her.x, g_her.y, p.z, p.z);
			g_her.z = std::isnan(z) ? p.z : z;
			g_her.yaw = std::atan2(-cf.y, -cf.x) * 180.0 / astra::follow::PI;
			astra::follow::halt(g_her);
			logf("placed ahead %.1f m: (%.2f %.2f %.2f)", g_set.place_ahead, g_her.x, g_her.y, g_her.z);
		}
	}
	static bool car_on_her = false;
	// her spot off parked cars and walls: asked 4 times a second, the answer kept between
	if (g_set.free_spot && g_her.placed)
	{
		static ULONGLONG at = 0;
		static bool has = false, blocked = false, out_blocked = false, has_out = false;
		static double fx = 0, fy = 0, ox = 0, oy = 0;
		// put elsewhere (a teleport) since the last answer: that answer is of the place she left - asked again now. Kept,
		// it said "blocked, no way out" at her new place for up to 250 ms, and every frame of it put her elsewhere once
		// more (2026-12-06)
		static int asked_at = -1;
		if (g_her.teleports != asked_at)
			at = 0, asked_at = g_her.teleports;
		if (now_ms >= at)
		{
			at = now_ms + 250;
			double nx, ny;
			astra::follow::nominal_spot(g_her, p, nx, ny);
			bool nav_ok = false;
			const bool use_nav = on_navmesh(p.x, p.y, p.z, nav_ok);
			// a spot V does not see (a fence, a car between) is not hers: she would stand on its other side
			auto is_free = [&](double x, double y) {
				return spot_free(sq, x, y, p.z, use_nav) && line_clear(sq, p.x, p.y, p.z, x, y, p.z);
			};
			const bool was = has;
			has = !is_free(nx, ny) && astra::follow::free_spot_around(g_her, p, is_free, fx, fy);
			if (has && !was)
				logf("her spot (%.2f %.2f) is blocked (a car, a wall): she takes (%.2f %.2f)", nx, ny, fx, fy);
			else if (!has && was)
				logf("her spot is free again");
			// where she stands now: a car parked on her, a wall she was put in - she steps out even while he stands. Only
			// what is UNDER her counts: a car between him and her is her way's business (around it). Counted as "blocked"
			// it switched the way search off and she stepped out straight through that car (seen live 2026-12-06, cp-120).
			// Walking, she may brush past a car's side or a wall's foot (the navmesh ends a shoulder's width short of
			// it): only the car or the wall itself counts then. Counted, each brush stopped her, and with the car between
			// her and her spot she was put there in a puff (2026-12-24).
			const bool was_blocked = blocked, walks = g_her.speed > 0.2;
			const bool in_car = car_at(sq, g_her.x, g_her.y, g_her.z, walks ? 0.1 : 0.3);
			car_on_her = in_car;
			bool here_ok = false;
			blocked = in_car || (use_nav && !on_navmesh(g_her.x, g_her.y, g_her.z, here_ok, walks ? 0.8 : 0.35) && here_ok);
			if (blocked != was_blocked)
				logf(blocked ? "she stands in a %s at (%.2f %.2f): she steps out" : "she stands free%s at (%.2f %.2f)",
					blocked ? in_car ? "car" : "wall" : "", g_her.x, g_her.y);
			// she steps out to the nearest free place she can walk to; there is none, and her spot is across a car or a
			// wall: she is put there instead
			auto free_here = [&](double x, double y) { return spot_free(sq, x, y, g_her.z, use_nav); };
			auto clear_here = [&](double x0, double y0, double x1, double y1) {
				return line_clear(sq, x0, y0, g_her.z, x1, y1, g_her.z);
			};
			has_out = blocked && astra::follow::way_out(g_her, free_here, clear_here, ox, oy);
			const bool was_out = out_blocked;
			out_blocked = blocked && !has_out && !line_clear(sq, g_her.x, g_her.y, g_her.z, has ? fx : nx, has ? fy : ny, p.z);
			if (out_blocked && !was_out)
				logf("  the way out to her spot is blocked: she is put there");
		}
		p.has_free_spot = has, p.free_x = fx, p.free_y = fy;
		p.her_blocked = blocked;
		p.has_out = has_out, p.out_x = ox, p.out_y = oy;
		if (out_blocked)
			p.way_stuck = true;
	}
	// her way to her goal (where step() headed her last frame): straight if clear, else around - V's trail, a corner.
	// None: she waits where she is, and after STUCK_TIME of it she is put at her spot, never walked through a car
	g_trail.add(p.x, p.y, p.z, dt, [&](double x0, double y0, double z0, double x1, double y1, double z1) {
		return line_clear(sq, x0, y0, z0, x1, y1, z1);
	});
	if (g_set.paths && g_her.placed && !p.her_blocked)
	{
		static ULONGLONG at = 0, stuck_since = 0;
		static astra::follow::Way way = astra::follow::Way::Straight, said = astra::follow::Way::Straight;
		static double wx = 0, wy = 0, gx = 0, gy = 0;
		static double worst_ms = 0;
		static ULONGLONG worst_said = 0;
		const bool on_way = std::hypot(g_her.goal_x - g_her.x, g_her.goal_y - g_her.y) > 0.3;
		if (!on_way)
			way = astra::follow::Way::Straight, stuck_since = 0;
		else if (now_ms >= at || std::hypot(g_her.goal_x - gx, g_her.goal_y - gy) > 1.0)
		{
			at = now_ms + 200;
			gx = g_her.goal_x, gy = g_her.goal_y;
			LARGE_INTEGER q0, q1, qf;
			QueryPerformanceCounter(&q0);
			auto clear = [&](double x0, double y0, double z0, double x1, double y1, double z1) {
				return line_clear(sq, x0, y0, z0, x1, y1, z1);
			};
			const bool keep = way == astra::follow::Way::Around;
			way = astra::follow::find_way(g_her.x, g_her.y, g_her.z, gx, gy, p.z, g_trail, clear, keep, wx, wy, p.z, wx, wy);
			QueryPerformanceCounter(&q1);
			QueryPerformanceFrequency(&qf);
			worst_ms = std::max(worst_ms, double(q1.QuadPart - q0.QuadPart) * 1000.0 / double(qf.QuadPart));
			if (way != said)
			{
				said = way;
				if (way == astra::follow::Way::Around)
					logf("her way to (%.2f %.2f): around, via (%.2f %.2f)", gx, gy, wx, wy);
				else
					logf(way == astra::follow::Way::Straight ? "her way: straight" : "her way to (%.2f %.2f) from (%.2f %.2f): none found", gx, gy,
						g_her.x, g_her.y);
			}
			if (way == astra::follow::Way::None)
			{
				if (!stuck_since)
					stuck_since = now_ms;
			}
			else
				stuck_since = 0;
		}
		if (on_way && way == astra::follow::Way::Around)
			p.has_way = true, p.way_x = wx, p.way_y = wy;
		else if (on_way && way == astra::follow::Way::None)
			p.has_way = true, p.way_x = g_her.x, p.way_y = g_her.y;
		if (stuck_since && now_ms - stuck_since > astra::follow::STUCK_TIME * 1000)
		{
			p.way_stuck = true;
			stuck_since = 0;
			way = astra::follow::Way::Straight;
			logf("no way to her goal for %.0f s: she is put at her spot", astra::follow::STUCK_TIME);
		}
		if (now_ms >= worst_said && worst_ms > 0)
		{
			worst_said = now_ms + 10000;
			logf("  her way: the slowest search of the last 10 s took %.2f ms", worst_ms);
			worst_ms = 0;
		}
	}
	{
		// away from the keyboard: V's eyes, and what she does not sit through
		const V3 look = rotate(cam.orientation, { 0, 1, 0 });
		p.has_eye = true, p.eye_x = cam.position.X, p.eye_y = cam.position.Y, p.eye_z = cam.position.Z;
		p.view = std::atan2(look.y, look.x) * 180.0 / astra::follow::PI;
		p.tilt = std::asin(std::clamp(double(look.z), -1.0, 1.0)) * 180.0 / astra::follow::PI;
		p.half_tall = (g_set.fov_horizontal ? fov * 9 / 16 : fov) * g_set.fov_scale / 2;
		p.half_wide = g_set.fov_horizontal ? fov * g_set.fov_scale / 2 :
			std::atan(std::tan(p.half_tall * astra::follow::PI / 180.0) * picture_aspect(now_ms)) * 180.0 / astra::follow::PI;
		p.rest_now = !(g_facts.ok[0] && g_facts.value[0] == kInCombat) && !(g_facts.ok[1] && g_facts.value[1] == 1) && !scene && !popup && !photo &&
			!car_on_her && g_pet.phase == Pet::Phase::None;
		static ULONGLONG asked_at = 0;
		static bool takes = false, waves = false;
		if (now_ms >= asked_at && g_her.rest.away_for + 1 >= g_her.rest.after())
		{
			asked_at = now_ms + 5000;
			const bool was = takes;
			takes = g_addon.rests(), waves = takes && g_addon.waves();
			if (takes != was)
				logf("her engine %s%s", takes ? "takes the rests" : "does not take the rests", waves ? ", and waves to him when he is back" : "");
		}
		p.waves = waves;
		p.rests = takes && g_set.rest && g_set.follow && sq && g_b.raycast;
		g_her.rest.haste = g_set.rest_haste, g_her.rest.only = astra::rest::kind_of(g_set.rest_only);
		if (p.rests && !photo)
			rest_look(sq, p);
	}
	// in the photo mode the world stands still and so does she, wherever the drone camera flies
	// the pet: she walks under the palm (pet_approach_step), then stands still until V has left her
	if (!pet_approach_step(dt))
	{
		if (g_her.placed && g_pet.phase != Pet::Phase::None)
			g_her.vx = g_her.vy = g_her.speed = 0;
		else if (!g_her.placed || (g_set.follow && !photo))
			astra::follow::step(g_her, p, g_motion, dt, g_ground);
	}
	// ...but she poses for the photographer: she turns to its camera while the photo mode puts it in place (live
	// 2026-12-08: facing V, she showed the photo mode her back; and its drone flies from V's eye to a spot before him in
	// its first frames, so the camera the mode BEGINS at is still V's), then holds - the drone may fly round her for
	// another side. By the wall clock: the photo mode stops the simulation's, so `dt` is 0 there.
	static bool photo_was = false;
	static ULONGLONG photo_from = 0, photo_ms = 0;
	if (photo_shown && !photo_was)
		photo_from = photo_ms = now_ms;
	photo_was = photo_shown;
	if (photo_shown && g_her.placed && now_ms - photo_from < 3000 && !g_her.rest.resting())
	{
		const double wall_dt = std::min(0.1, double(now_ms - photo_ms) / 1000.0);
		photo_ms = now_ms;
		const double face = std::atan2(cam.position.Y - g_her.y, cam.position.X - g_her.x) * 180.0 / astra::follow::PI;
		g_her.yaw = astra::follow::turn(g_her.yaw, face, 270.0 * wall_dt);
	}
	// once, as her turn ends: which way she faces against its camera (the check needs no picture of her; live f4,
	// 2026-12-08: 0 degrees off from 1 s on)
	static bool photo_said_turn = false;
	if (!photo_shown || now_ms - photo_from < 3000)
		photo_said_turn = false;
	else if (g_her.placed && !photo_said_turn)
	{
		photo_said_turn = true;
		const double face = std::atan2(cam.position.Y - g_her.y, cam.position.X - g_her.x) * 180.0 / astra::follow::PI;
		logf("photo %.1f s: she faces %.0f, its camera %.1f m away at %.0f (%.0f off)", double(now_ms - photo_from) / 1000.0,
			g_her.yaw, std::hypot(cam.position.X - g_her.x, cam.position.Y - g_her.y), face,
			std::fabs(astra::follow::wrap180(face - g_her.yaw)));
	}
	raise_her_puffs();

	send_feet_ground(sq, now_ms);
	send_sun(sq, times, g_her.x, g_her.y, g_her.z, true);

	const double hy = g_her.yaw * astra::follow::PI / 180.0;
	double feet[3];
	float hf[3], vel[3];
	to_gl({ g_her.x, g_her.y, g_her.z }, feet);
	to_gl({ std::cos(hy), std::sin(hy), 0 }, hf);
	to_gl({ g_her.vx, g_her.vy, 0 }, vel);
	// no `up`: she stands upright here, and an engine without astra-companion #165 takes any `up`, a vertical one
	// too, for a vehicle's tilt - it then turns her exactly as asked, with no steps
	if (g_addon.sizes_her)
		g_addon.sizes_her(1);
	g_addon.avatar(feet, hf, nullptr, vel, static_cast<float>(g_her.speed), 0, static_cast<float>(her_scale()));

	double eye[3];
	float cf[3], cu[3];
	to_gl({ cam.position.X, cam.position.Y, cam.position.Z }, eye);
	to_gl(rotate(cam.orientation, { 0, 1, 0 }), cf);
	to_gl(rotate(cam.orientation, { 0, 0, 1 }), cu);
	send_camera(eye, cf, cu, fov * g_set.fov_scale);
}

std::wstring module_dir()
{
	HMODULE self = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(&module_dir), &self);
	wchar_t path[MAX_PATH];
	const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
	std::wstring s(path, n);
	const size_t slash = s.find_last_of(L"\\/");
	return slash == std::wstring::npos ? std::wstring() : s.substr(0, slash + 1);
}
} // namespace

// ---- the core's entry points (plugin.cpp calls them; a dev build loads this file as a DLL it can swap live) ----

ASTRA_CORE_API void astra_core_init(const wchar_t *dir, int runtime_major, int runtime_minor, int runtime_patch)
{
	g_dir = dir && *dir ? dir : module_dir();
	g_log = _wfopen((g_dir + L"AstraRED4.log").c_str(), L"a");
	logf("---- AstraRED4 core loaded (game runtime %d.%d.%d)", runtime_major, runtime_minor, runtime_patch);
}

ASTRA_CORE_API void astra_core_tick()
{
	tick();
}

ASTRA_CORE_API void astra_core_key(void *event)
{
	pet_prompt_key(event);
}

ASTRA_CORE_API void astra_core_exit()
{
	g_core_exiting = true;
	// a pet under way ends with the core (a dev build's swap, the game's end): V out of the workspot, his arm his own,
	// `petting` 0 for her engine, the device gone
	if (const Handle<IScriptable> player(g_pet.player); player && (g_pet.phase != Pet::Phase::None || g_hand.on))
	{
		pet_end(player, "the core goes");
		pet_hand_end(player, "the core goes");
		if (g_pet.id.hash)
			pet_drop_device();
	}
	else
	{
		g_pet.phase = Pet::Phase::None;
		if (g_hand.on)
			pet_touch_over("the core goes");
		g_hand.on = false;
	}
	pet_petting(false);
	g_pet.player = WeakHandle<IScriptable>();
	g_pet.dev = WeakHandle<IScriptable>();
	g_hand.comp = WeakHandle<IScriptable>();
	pet_prompt_gone();
	if (g_present_on && g_addon.on_present)
	{
		g_addon.on_present(nullptr, nullptr);
		g_present_on = false;
		Sleep(50); // a Present already inside the callback finishes before this DLL goes
	}
	if (g_addon.sizes_her)
		g_addon.sizes_her(0); // nobody multiplies it in here any more
	logf("---- AstraRED4 core unloaded");
	if (g_log)
		fclose(g_log), g_log = nullptr;
}
