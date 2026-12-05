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
#include <RED4ext/Scripting/Natives/Generated/ent/EntityID.hpp>
#include <RED4ext/Scripting/Natives/ScriptGameInstance.hpp>
#include <RED4ext/Scripting/Natives/Transform.hpp>
#include <RED4ext/Scripting/Stack.hpp>
#include <RED4ext/Scripting/Utils.hpp>

#include "core.h"
#include "../../common/astra_addon.hpp"
#include "../../common/follow.hpp"

#include <windows.h>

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
	int ride = 1;           // in V's car she sits in the passenger seat (0: hidden while he drives)
	int photo_mode = 1;     // in the photo mode she stays on screen, standing still (0: hidden). The game's own photo
	                        // never has her (it is taken from its render, before ReShade); a Steam or Game Bar shot has
	int cam_data = 0;       // debug: log GetActiveCameraData's raw floats every 2 s
	float seat_dx = 0, seat_dy = 0, seat_dz = 0; // debug: her seat moved in the car's frame (right, forward, up)
	float place_ahead = 0;  // debug: > 0 puts her this far ahead of the camera (on the ground there), once per value
	int block_probe = 0;    // debug: log what stands at her spot (rays by collision group, the human navmesh) every 2 s
	int free_spot = 1;      // her spot moved off parked cars and walls (0: she takes her spot whatever stands there)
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
	g_set.place_ahead = ini_float(L"debug", L"PlaceAhead", 0, p);
	g_set.cam_data = static_cast<int>(ini_float(L"debug", L"CamData", 0, p));
	g_set.seat_dx = ini_float(L"debug", L"SeatX", 0, p);
	g_set.seat_dy = ini_float(L"debug", L"SeatY", 0, p);
	g_set.seat_dz = ini_float(L"debug", L"SeatZ", 0, p);
	g_set.ride = static_cast<int>(ini_float(L"her", L"Ride", 1, p));
	g_set.block_probe = static_cast<int>(ini_float(L"debug", L"BlockProbe", 0, p));
	g_set.free_spot = static_cast<int>(ini_float(L"her", L"FreeSpot", 1, p));
	g_set.photo_mode = static_cast<int>(ini_float(L"her", L"PhotoMode", 1, p));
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
		fprintf(f, "#### types\n");
		rtti->types.for_each([&](const CName &n, rtti::IType *&) {
			if (match(n.ToString()))
				fprintf(f, "%s\n", n.ToString());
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
	CBaseFunction *game_stamp = nullptr, *sim_time = nullptr;
	CBaseFunction *raycast = nullptr;
	bool cam_tried = false, player_tried = false, time_tried = false, sq_tried = false;
} g_b;

astra::follow::Her g_her;
double g_ground = NAN;
ULONGLONG g_ground_at = 0;
astra::follow::Motion g_motion;
unsigned long long g_frame = 0;
ULONGLONG g_last_tick = 0, g_status_at = 0;
bool g_identity_sent = false, g_recon_done = false;
int g_visible = -1;

void set_visible(int v)
{
	if (v == g_visible)
		return;
	g_visible = v;
	if (g_addon.visible)
		g_addon.visible(v);
	logf("visible %d", v);
}

// The ground under (x, y): a ray down through the Static collision group, from above the higher of her and his feet
// to below the lower. A hit higher than a step above his feet is a car roof, a table, a crate - not hers (NaN).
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
		if (z > his_z + 0.5)
			continue;
		if (std::isnan(best) || z > best)
			best = z;
	}
	return best;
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
bool car_at(IScriptable *sq, double x, double y, double z)
{
	if (!sq || !g_b.raycast)
		return false;
	// her centre and four points her shoulders' width around it: one ray at the centre let her stand 6 cm off a door,
	// half of her inside it
	static const double kAround[][2] = { { 0, 0 }, { 0.3, 0 }, { -0.3, 0 }, { 0, 0.3 }, { 0, -0.3 } };
	CName group("Vehicle");
	for (const auto &o : kAround)
	{
		Vector4 a{ static_cast<float>(x + o[0]), static_cast<float>(y + o[1]), static_cast<float>(z + 3.0), 1.0f };
		Vector4 b{ static_cast<float>(x + o[0]), static_cast<float>(y + o[1]), static_cast<float>(z + 0.15), 1.0f };
		bool static_only = false, dynamic_only = false, hit = false;
		alignas(16) uint8_t res[0x80]{};
		if (invoke(sq, g_b.raycast, &hit, { &a, &b, &group, res, &static_only, &dynamic_only }) && hit)
			return true;
	}
	return false;
}

// Is the human navmesh under (x, y, z) - within 0.35 m of it? ok=false: no navigation system to ask.
bool on_navmesh(double x, double y, double z, bool &ok)
{
	Vector4 pt{};
	const bool on = nav_find_point(x, y, z, 1.0f, pt, ok);
	return ok && on && std::hypot(pt.X - x, pt.Y - y) < 0.35;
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

// A Bool field of one of the game's script blackboards: GetAllBlackboardDefs().<def>.<field> read from
// BlackboardSystem.Get(<def>) - e.g. UI_System.IsInMenu. ok=false: something on the way was not there.
bool bb_bool(IScriptable *bbs, const char *def_name, const char *field, bool &ok)
{
	ok = false;
	if (!bbs)
		return false;
	StackArgs_t none;
	Handle<IScriptable> all;
	if (!ExecuteGlobalFunction("GetAllBlackboardDefs", &all, none) || !all)
		return false;
	CProperty *dp = all->GetType()->GetProperty(def_name);
	if (!dp)
		return false;
	Handle<IScriptable> *def = dp->GetValuePtr<Handle<IScriptable>>(all.GetPtr());
	if (!def || !*def)
		return false;
	CProperty *fp = (*def)->GetType()->GetProperty(field);
	if (!fp)
		return false;
	void *id = fp->GetValuePtr<uint8_t>(def->GetPtr());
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

void tick()
{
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
		logf("time system %s: paused %p stamp %p sim %p", g_b.time_cls ? g_b.time_cls->name.ToString() : "?", g_b.paused,
			g_b.game_stamp, g_b.sim_time);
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
			g_addon.identity("astra.cyberpunk2077", "Cyberpunk 2077");
		if (g_addon.engine)
			g_addon.engine("redengine4");
		// a core loaded again (hot reload, a new session) starts on her feet: the seat it may have left her in is undone
		if (g_addon.anchor)
			g_addon.anchor("feet");
		logf("add-on bound, provider API version %d", g_addon.version ? g_addon.version() : 0);
	}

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
	// her seat: V's seat mirrored across the car's centre line - only when V drives (his seat on the car's left) and
	// the vehicle is a car (a bike has no seat beside him)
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
				const double mx = -lx + g_set.seat_dx, my = ly + g_set.seat_dy, mz = lz + g_set.seat_dz;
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

	const ULONGLONG now_ms = GetTickCount64();
	const double dt = g_last_tick ? std::min(0.1, (now_ms - g_last_tick) / 1000.0) : 0.016;
	g_last_tick = now_ms;

	if (now_ms >= g_status_at)
	{
		g_status_at = now_ms + 2000;
		const V3 f = rotate(cam.orientation, { 0, 1, 0 });
		logf("cam %d (%.2f %.2f %.2f) fwd (%.2f %.2f %.2f) fov %.2f | player %d (%.2f %.2f %.2f) | paused %d | addon %d | "
		     "her (%.2f %.2f %.2f) v %.2f",
			have_cam, cam.position.X, cam.position.Y, cam.position.Z, f.x, f.y, f.z, fov, have_player, ppos.X, ppos.Y, ppos.Z,
			paused, bound, g_her.x, g_her.y, g_her.z, g_her.speed);
		if (have_player)
			logf("  player class %s, mounted %d, ground %.2f, in menu %d (%d)", player->GetType()->name.ToString(), mounted, g_ground,
				in_menu, in_menu_ok);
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
	if (!have_cam || !have_player || ((paused || in_menu || world_still || settling) && !photo_shown) || (mounted && !seated))
	{
		set_visible(0);
		return;
	}
	set_visible(1);

	static bool was_seated = false;
	if (seated != was_seated)
	{
		was_seated = seated;
		if (g_addon.anchor)
			g_addon.anchor(seated ? "hips" : "feet");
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
			g_her.v = g_her.vx = g_her.vy = g_her.speed = 0;
			g_her.going = false, g_her.has_aim = false;
		}
		logf(seated ? "she sits in the passenger seat" : "she gets out of the car");
	}
	if (seated)
	{
		g_her.x = seat.x, g_her.y = seat.y, g_her.z = seat.z;
		g_her.yaw = std::atan2(vfwd.y, vfwd.x) * 180.0 / astra::follow::PI;
		double hips[3];
		float hf[3], hu[3], zero[3] = { 0, 0, 0 };
		to_gl(seat, hips);
		to_gl(vfwd, hf);
		to_gl(vup, hu);
		g_addon.avatar(hips, hf, hu, zero, 0.0f, 0, g_set.scale);
		double eye[3];
		float cf[3], cu[3];
		to_gl({ cam.position.X, cam.position.Y, cam.position.Z }, eye);
		to_gl(rotate(cam.orientation, { 0, 1, 0 }), cf);
		to_gl(rotate(cam.orientation, { 0, 0, 1 }), cu);
		g_frame++;
		if (g_addon.camera2)
			g_addon.camera2(g_frame, eye, cf, cu, fov * g_set.fov_scale, g_set.fov_horizontal, 0.0f, g_set.near_m, g_set.far_m);
		else
			g_addon.camera(g_frame, eye, cf, cu, fov * g_set.fov_scale, g_set.fov_horizontal, 0.0f, g_set.near_m);
		return;
	}

	// her placement first, then the camera (the API's order)
	const V3 pfwd = rotate(prot, { 0, 1, 0 });
	astra::follow::Player p;
	p.x = ppos.X, p.y = ppos.Y, p.z = ppos.Z;
	p.yaw = std::atan2(pfwd.y, pfwd.x) * 180.0 / astra::follow::PI;
	p.camera_dist = std::hypot(cam.position.X - ppos.X, cam.position.Y - ppos.Y);
	g_motion.sample(p.x, p.y, now_ms / 1000.0);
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
			g_her.v = g_her.vx = g_her.vy = g_her.speed = 0;
			logf("placed ahead %.1f m: (%.2f %.2f %.2f)", g_set.place_ahead, g_her.x, g_her.y, g_her.z);
		}
	}
	// her spot off parked cars and walls: asked 4 times a second, the answer kept between
	if (g_set.free_spot && g_her.placed)
	{
		static ULONGLONG at = 0;
		static bool has = false, blocked = false;
		static double fx = 0, fy = 0;
		if (now_ms >= at)
		{
			at = now_ms + 250;
			double nx, ny;
			astra::follow::nominal_spot(g_her, p, nx, ny);
			bool nav_ok = false;
			const bool use_nav = on_navmesh(p.x, p.y, p.z, nav_ok);
			auto is_free = [&](double x, double y) { return spot_free(sq, x, y, p.z, use_nav); };
			const bool was = has;
			has = !is_free(nx, ny) && astra::follow::free_spot_around(g_her, p, is_free, fx, fy);
			if (has && !was)
				logf("her spot (%.2f %.2f) is blocked (a car, a wall): she takes (%.2f %.2f)", nx, ny, fx, fy);
			else if (!has && was)
				logf("her spot is free again");
			// where she stands now: a car parked on her, a wall she was put in - she steps out even while he stands
			const bool was_blocked = blocked;
			blocked = !is_free(g_her.x, g_her.y);
			if (blocked != was_blocked)
				logf(blocked ? "she stands in a car or a wall at (%.2f %.2f): she steps out" : "she stands free at (%.2f %.2f)",
					g_her.x, g_her.y);
		}
		p.has_free_spot = has, p.free_x = fx, p.free_y = fy;
		p.her_blocked = blocked;
	}
	// in the photo mode the world stands still and so does she, wherever the drone camera flies
	if (!g_her.placed || (g_set.follow && !photo))
		astra::follow::step(g_her, p, g_motion, dt, g_ground);

	const double hy = g_her.yaw * astra::follow::PI / 180.0;
	double feet[3];
	float hf[3], up[3], vel[3];
	to_gl({ g_her.x, g_her.y, g_her.z }, feet);
	to_gl({ std::cos(hy), std::sin(hy), 0 }, hf);
	to_gl({ 0, 0, 1 }, up);
	to_gl({ g_her.vx, g_her.vy, 0 }, vel);
	g_addon.avatar(feet, hf, up, vel, static_cast<float>(g_her.speed), 0, g_set.scale);

	double eye[3];
	float cf[3], cu[3];
	to_gl({ cam.position.X, cam.position.Y, cam.position.Z }, eye);
	to_gl(rotate(cam.orientation, { 0, 1, 0 }), cf);
	to_gl(rotate(cam.orientation, { 0, 0, 1 }), cu);
	const float f = fov * g_set.fov_scale;
	g_frame++;
	if (g_addon.camera2)
		g_addon.camera2(g_frame, eye, cf, cu, f, g_set.fov_horizontal, 0.0f, g_set.near_m, g_set.far_m);
	else
		g_addon.camera(g_frame, eye, cf, cu, f, g_set.fov_horizontal, 0.0f, g_set.near_m);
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

ASTRA_CORE_API void astra_core_exit()
{
	logf("---- AstraRED4 core unloaded");
	if (g_log)
		fclose(g_log), g_log = nullptr;
}
