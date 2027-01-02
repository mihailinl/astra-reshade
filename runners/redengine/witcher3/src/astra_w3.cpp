// astra_w3.cpp - AstraW3.addon64, the provider of the astra-reshade add-on for The Witcher 3 (REDengine 3, 5.x).
//
// The game has no native mod framework we can ship with, so the data comes from a script mod (mod/modAstra: astra.ws)
// that every frame writes the camera and the player into an array of 292 floats starting with a marker. This module
// is a ReShade add-on only so that ReShade loads it (it registers and uses nothing of ReShade's): a background
// thread finds the array once (VirtualQuery over the game's committed private memory), and astra.addon64 calls us at
// the start of every Present (astra_provider_on_present), where we read the newest frame of it, walk Astra beside
// the player (common/follow.hpp) and hand her and the camera to the add-on. We write where she stands and where her
// feet are back into the array, and the script answers with the ground's height there (common/feet_ground.hpp).
//
// REDengine 3's world is right-handed, Z up, metres (as REDengine 4's): glTF is (x, z, -y).
// The FOV is not assumed: the script projects a known point with the game's own camera and we take the vertical
// field of view from it ([25..27]); GetFov() is the fallback, taken as horizontal.

#include "../../common/astra_addon.hpp"
#include "../../common/early.hpp"
#include "../../common/feet_ground.hpp"
#include "../../common/follow.hpp"
#include "../../common/late.hpp"
#include "../../common/rest_places.hpp"
#include "../../common/health_rules.hpp"
#include "../../common/link_facts.hpp"
#include "../../common/sun.hpp"
#include "../../../../src/process_end.h" // the entry point: the scanner thread is never joined, and nothing destroys it

#include <windows.h>
#include <psapi.h>
#include <share.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

void on_present(void *);

namespace
{
constexpr int kLen = 487;
// The marker's last value names the array's layout: a script from before her feet ([64..85]) wrote 64 floats ending
// with -2718.75 - read as 96 floats its frame number never matched, so she never came and nothing said why; it is told apart, and
// so are the one of 128 before the kept records ([96..199]) and the one of 200 before her size ([200]) and the one of 201 before the lines of her rests ([201..291])
// and the one of 292 before the questions of her walk ([292..486]).
constexpr float kMarker[4] = { 1234.5f, -8765.25f, 31337.0f, -2717.5f };
constexpr float kMarker292[4] = { 1234.5f, -8765.25f, 31337.0f, -2717.75f };
constexpr float kMarker201[4] = { 1234.5f, -8765.25f, 31337.0f, -2718.0f };
constexpr float kMarker200[4] = { 1234.5f, -8765.25f, 31337.0f, -2718.25f };
constexpr float kMarker128[4] = { 1234.5f, -8765.25f, 31337.0f, -2718.5f };
constexpr float kMarker64[4] = { 1234.5f, -8765.25f, 31337.0f, -2718.75f };
enum Slot
{
	kSeq = 4,
	kCamPos = 5,
	kCamFwd = 8,
	kCamUp = 11,
	kFov = 14,
	kPos = 15,
	kFwd = 18,
	kVel = 21,
	kFlags = 24,
	kProbe = 25,
	kHer = 28,
	kGround = 31,
	kCamComp = 33, // the camera component: nearPlane (enum), custom near, fov
	kClock = 52,      // the game's clock (hours), how clear the sky is
	kSunDir = 54,     // toward the sun or the moon, then how high her chest is, 0: there is none (written by us)
	kInSun = 58,      // 1 if nothing stands between her chest and it, 1 if answered
	kNavZ = 60,       // the navmesh's height where she stands, -100000: none (the log: her ground is the static world's)
	kSteps = 61,      // the world's steps before this camera, seconds: 2 to 66, over again (below 2: a script without it)
	kAsk = 62,        // where she may gather: x, y (written by us), then the question's number [91], last; the answer:
	kAskN = 91,       // [93] the floor's height, [94] 0 not free / 1 free, by a drop / 2 free, then [92] its number, last
	kAskAnswer = 92,
	kFeet = 64,       // her feet (written by us): left x, y, z, 1 if known; right the same
	kFeetAnswer = 72, // per foot: the x, y it is about, the ground's height, its up (x, y, z), 1 if found
	kVitality = 86,   // Astra Link: Geralt's vitality 0..1, [87] 1 in combat + 2 dead, [88] his region's code,
	kLinkFlags = 87,  // [89] the objectives he tracked that the script saw done, [90] 1 if [86..89] are written
	kRegion = 88,
	kGoals = 89,
	kLinkOk = 90,
	kSeqEnd = 95,    // [96..199]: the last four records, the next tick's among them (early.hpp)
	kLines = 201,    // straight lines asked about (written by us; common/rest_places.hpp): how many, then per line what for,
	                 // its begin, its end; [258] the question's number, last
	kLinesN = 258,
	kLinesAnswer = 259, // per line: 1 if it meets something, where; [291] the number of the question answered, last
	kLinesAnswerN = 291,
	kWalk = 292,     // the questions of her walk (written by us; common/late.hpp): how many, then per question what for, from
	                 // where, to where; [461] their number, last
	kWalkN = 461,
	kWalkAnswer = 462, // per question: 1 yes, 0 no, -1 not looked yet; [486] the number of the questions answered, last
	kWalkAnswerN = 486,
};
enum Flag
{
	kPaused = 1,
	kLoading = 2,
	kScene = 4,
	kFreeCam = 8,
	kHorse = 16,
	kBoat = 32,
	kSwim = 64,    // swimming or diving: she has no swim, and on the lake bed she would only be a shape under the water
	kIndoors = 128,
};

HMODULE g_self = nullptr;
std::wstring g_dir;
astra::Addon g_addon;
std::atomic<float *> g_block{ nullptr };
std::atomic<bool> g_stop{ false }, g_want_scan{ true };
std::thread g_thread;
bool g_registered_present = false;
std::atomic<bool> g_rebound{ false }; // a (new) add-on instance: tell it whether she is shown

// ---- log (AstraW3.log beside the module) ----
void logf(const char *fmt, ...)
{
	static FILE *f = nullptr;
	static bool tried = false;
	if (!tried)
	{
		tried = true;
		f = _wfsopen((g_dir + L"AstraW3.log").c_str(), L"w", _SH_DENYWR);
		// a game restarted at once: the old process may still hold the log while it exits, and this one then logged
		// nothing for its whole run (2026-12-07 12:49) - so a log of its own instead
		if (!f)
			f = _wfsopen((g_dir + L"AstraW3." + std::to_wstring(GetCurrentProcessId()) + L".log").c_str(), L"w", _SH_DENYWR);
	}
	if (!f)
		return;
	SYSTEMTIME t;
	GetLocalTime(&t);
	fprintf(f, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
	va_list a;
	va_start(a, fmt);
	vfprintf(f, fmt, a);
	va_end(a);
	fputc('\n', f);
	fflush(f);
}

// ---- settings (AstraW3.ini beside the module, read every 2 s) ----
struct Settings
{
	float near_m = 0.2f;  // TO MEASURE in this game (see the Cyberpunk provider's PlaceAhead test)
	float far_m = 0.0f;
	int fov_mode = 0;     // 0: from the projection probe (vertical), 1: GetFov as horizontal, 2: GetFov as vertical
	float fov_scale = 1.0f;
	int follow = 1;
	float scale = 1.0f;
	int ground = 1;
	int foot_ground = 1;   // the ground under each of her feet for her legs (0: she stands on one floor)
	float foot_lift = 0;   // debug: the ground sent under her LEFT foot raised this far (a step where there is none)
	int hide_on_horse = 1;
	int rest = 1;         // while Geralt's player is away she sits down, lies down, knocks on the screen (common/rest.hpp; 0: never)
	float rest_haste = 1; // debug: her waits for that this many times shorter
	int rest_only = 0;    // debug: always this one (rest::kind_of)
	// her spot beside Geralt: W3's camera hangs ~2.5 m behind him, so the follow brain's default (1.4 m behind) put her
	// almost at the lens, filling the bottom of the screen (shots w3-016/017, 2026-12-06)
	float back = 0.2f, side = 1.1f; // where she appears beside Geralt (the camera hangs ~2.5 m behind him)
	float keep = 1.6f, follow_start = 3.5f, roam_radius = 5.0f, max_speed = 5.2f; // the follow brain's numbers
	// beside him at most a jog, a run only after one who runs, a walk while he has only just set off - as in Cyberpunk
	float run_off = 4.5f, calm = 1.6f, jog = 4.0f;
	int free_spot = 1; // her spot moved off fences and walls by the game's navmesh
	int paths = 1;     // her way around a fence (Geralt's trail, a corner) instead of through it
	// the sun from the game's clock (common/sun.hpp): between marks measured from Geralt's own shadow, or - with
	// `[sun] Marks=off` - the astronomical path of Latitude/Declination/Yaw/Noon
	int sun = 1;       // 0: no sun is sent (her light from the picture, no shadow)
	astra::sun::Path sun_path{ 50, 15, 0, 12 };
	std::vector<astra::sun::Mark> sun_marks;
	int moon_shadow = 1; // a moonlit night casts her shadow too
	float sun_hour = -1; // debug: >= 0 is the clock the sun is computed for, whatever the game's says
	float place_ahead = 0; // debug: > 0 puts her this far ahead of the camera, once per value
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
	const std::wstring p = g_dir + L"AstraW3.ini";
	g_set.near_m = ini_float(L"camera", L"Near", 0.2f, p);
	g_set.far_m = ini_float(L"camera", L"Far", 0.0f, p);
	g_set.fov_mode = static_cast<int>(ini_float(L"camera", L"FovMode", 0, p));
	g_set.fov_scale = ini_float(L"camera", L"FovScale", 1.0f, p);
	g_set.follow = static_cast<int>(ini_float(L"her", L"Follow", 1, p));
	g_set.scale = ini_float(L"her", L"Scale", 1.0f, p);
	g_set.ground = static_cast<int>(ini_float(L"her", L"Ground", 1, p));
	g_set.foot_ground = static_cast<int>(ini_float(L"her", L"FootGround", 1, p));
	g_set.foot_lift = ini_float(L"debug", L"FootLift", 0, p);
	g_set.rest = static_cast<int>(ini_float(L"her", L"Rest", 1, p));
	g_set.rest_haste = std::clamp(ini_float(L"debug", L"RestHaste", 1, p), 1.0f, 30.0f);
	g_set.rest_only = static_cast<int>(ini_float(L"debug", L"RestOnly", 0, p));
	g_set.hide_on_horse = static_cast<int>(ini_float(L"her", L"HideOnHorse", 1, p));
	g_set.back = ini_float(L"her", L"Back", 0.2f, p);
	g_set.side = ini_float(L"her", L"Side", 1.1f, p);
	g_set.keep = ini_float(L"her", L"KeepDistance", 1.6f, p);
	g_set.follow_start = ini_float(L"her", L"FollowStart", 3.5f, p);
	g_set.roam_radius = ini_float(L"her", L"RoamRadius", 5.0f, p);
	g_set.max_speed = ini_float(L"her", L"MaxSpeed", 5.2f, p);
	g_set.run_off = ini_float(L"her", L"RunOff", 4.5f, p);
	g_set.calm = ini_float(L"her", L"Calm", 1.6f, p);
	g_set.jog = ini_float(L"her", L"Jog", 4.0f, p);
	g_set.free_spot = static_cast<int>(ini_float(L"her", L"FreeSpot", 1, p));
	g_set.paths = static_cast<int>(ini_float(L"her", L"Paths", 1, p));
	g_set.sun = static_cast<int>(ini_float(L"sun", L"Sun", 1, p));
	g_set.sun_path.lat = ini_float(L"sun", L"Latitude", 50, p);
	g_set.sun_path.decl = ini_float(L"sun", L"Declination", 15, p);
	g_set.sun_path.yaw = ini_float(L"sun", L"Yaw", 0, p);
	g_set.sun_path.noon = ini_float(L"sun", L"Noon", 12, p);
	{
		// Velen and Novigrad, measured 2026-12-07 from Geralt's shadow (shots\sun-fit, tools\sun_from_shadow.py):
		// 12:05 -179/42, 15:03 -135/35, 18:07 -92/18, 19:41 -70/11 (azimuth from +y toward +x / degrees up); at 21:00
		// the game has let the sun go (its shadows all but gone). The morning is the afternoon mirrored about noon (the
		// azimuth at 9:05, ~136, agrees; its height could not be read through the haze); the night marks put the sun
		// under the horizon, so the moon (its opposite) is up.
		static const char *kVelen = "0:0:-35:0 3:50:-2:0 4.32:69.6:10.7:1 5.88:91.8:18:1 8.95:134.9:35:1 12:180:41.7:1 "
									"15.05:-134.9:35:1 18.12:-91.8:18:1 19.68:-69.6:10.7:1 21:-50:-2:0";
		wchar_t w[1024];
		GetPrivateProfileStringW(L"sun", L"Marks", L"", w, 1024, p.c_str());
		char a[1024];
		size_t n = 0;
		for (; w[n] && n + 1 < sizeof a; ++n)
			a[n] = w[n] < 128 ? static_cast<char>(w[n]) : ' ';
		a[n] = 0;
		g_set.sun_marks = !a[0] ? astra::sun::parse_marks(kVelen)
			: (_stricmp(a, "off") == 0 ? std::vector<astra::sun::Mark>{} : astra::sun::parse_marks(a));
	}
	g_set.moon_shadow = static_cast<int>(ini_float(L"sun", L"MoonShadow", 1, p));
	g_set.sun_hour = ini_float(L"sun", L"Hour", -1, p);
	g_set.place_ahead = ini_float(L"debug", L"PlaceAhead", 0, p);
}

// ---- finding the script's array ----
// Every read and write of the game's memory goes through ReadProcessMemory / WriteProcessMemory on our own process:
// a page freed under us makes them return FALSE, where a plain read would raise an access violation that the game's
// own vectored crash handler sees BEFORE our __try (the first build crashed the game at its script loading so).
bool safe_read(const void *src, void *dst, size_t n)
{
	SIZE_T got = 0;
	return ReadProcessMemory(GetCurrentProcess(), src, dst, n, &got) && got == n;
}
// A write is the exception: WriteProcessMemory on our own process took ~2.7 ms a call there, and a VirtualQuery before a
// plain write still ~1-3 ms (both wait on the process's address-space lock, which the game's streaming takes all the
// time); the five writes of a frame held every Present for 12-14 ms - the game ran at 38 fps with her out where it made
// 144 without her (2026-12-07). So the frame writes plainly into the array whose marker it read through
// ReadProcessMemory a moment before (read_block), and only while the array is live (the script ticking, no load or
// scene: `hidden`): a page freed between that read and the write is a race of microseconds.
bool safe_write(void *dst, const void *src, size_t n)
{
	std::memcpy(dst, src, n);
	return true;
}

/// Does b still start with the marker (kMarker, or `marker`)? Compared through a copy that is XORed away at once (no
/// marker left behind in our memory for the next scan to find).
bool has_marker(const float *b, const float (&marker)[4] = kMarker)
{
	uint32_t w[4];
	if (!safe_read(b, w, sizeof w))
		return false;
	uint32_t m[4];
	std::memcpy(m, marker, sizeof m);
	uint32_t diff = 0;
	for (int i = 0; i < 4; i++)
		w[i] ^= m[i], diff |= w[i], m[i] = 0;
	return diff == 0;
}

/// The block's payload ([4..]) into out (out[0..3] = 0), if b still starts with the marker.
bool read_block(const float *b, float out[kLen])
{
	if (!has_marker(b) || !safe_read(b + 4, out + 4, sizeof(float) * (kLen - 4)))
		return false;
	out[0] = out[1] = out[2] = out[3] = 0;
	return true;
}

bool write_her(float *b, float x, float y, float z)
{
	const float v[3] = { x, y, z };
	return safe_write(b + kHer, v, sizeof v);
}

std::vector<float *> scan()
{
	constexpr size_t kChunk = size_t(1) << 20;
	static std::vector<uint32_t> chunk(kChunk / 4);
	uint32_t m0;
	std::memcpy(&m0, &kMarker[0], 4);
	std::vector<float *> hits;
	size_t older = 0; // arrays of a script from before her feet (kMarker64 .. kMarker292)
	SYSTEM_INFO si;
	GetSystemInfo(&si);
	auto *a = static_cast<uint8_t *>(si.lpMinimumApplicationAddress);
	MEMORY_BASIC_INFORMATION mbi;
	size_t bytes = 0;
	ULONG_PTR stack_lo = 0, stack_hi = 0;
	GetCurrentThreadStackLimits(&stack_lo, &stack_hi);
	const auto mine = [&](const void *at) {
		const auto u = reinterpret_cast<ULONG_PTR>(at);
		const auto c = reinterpret_cast<ULONG_PTR>(chunk.data());
		return (u >= stack_lo && u < stack_hi) || (u >= c && u < c + kChunk);
	};
	while (a < si.lpMaximumApplicationAddress && VirtualQuery(a, &mbi, sizeof mbi) == sizeof mbi && !g_stop)
	{
		// plain read-write heap only: no guard, no write-combined or uncached (GPU upload) memory, no images
		if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && mbi.Protect == PAGE_READWRITE)
		{
			auto *base = static_cast<uint8_t *>(mbi.BaseAddress);
			for (size_t off = 0; off < mbi.RegionSize; off += kChunk - kLen * 4)
			{
				const size_t n = std::min(kChunk, mbi.RegionSize - off);
				if (!safe_read(base + off, chunk.data(), n))
					continue;
				const size_t words = n / 4;
				for (size_t i = 0; i + 4 <= words; i++)
				{
					if (chunk[i] != m0)
						continue;
					auto *at = reinterpret_cast<float *>(base + off + i * 4);
					if (mine(at))
						continue;
					if (has_marker(at) && (hits.empty() || hits.back() != at))
						hits.push_back(at);
					else if (has_marker(at, kMarker64) || has_marker(at, kMarker128) || has_marker(at, kMarker200) || has_marker(at, kMarker201) || has_marker(at, kMarker292))
						older++;
				}
				if (n < kChunk)
					break;
			}
			bytes += mbi.RegionSize;
		}
		a = static_cast<uint8_t *>(mbi.BaseAddress) + mbi.RegionSize;
	}
	std::memset(chunk.data(), 0, kChunk);
	logf("scan: %zu MiB of private memory, %zu marker(s)", bytes >> 20, hits.size());
	if (older)
		logf("scan: %zu array(s) of an older modAstra script: install mods\\modAstra from the same release "
			 "as this AstraW3.addon64",
			older);
	return hits;
}

/// The candidate the script is writing now: its frame number moves (and first == last).
float *pick_live(const std::vector<float *> &hits)
{
	if (hits.empty())
		return nullptr;
	std::vector<float> seq0(hits.size(), -1.0f);
	float tmp[kLen];
	for (size_t i = 0; i < hits.size(); i++)
		if (read_block(hits[i], tmp))
			seq0[i] = tmp[kSeq];
	for (int tries = 0; tries < 10 && !g_stop; tries++)
	{
		Sleep(50);
		for (size_t i = 0; i < hits.size(); i++)
			if (seq0[i] >= 0 && read_block(hits[i], tmp) && tmp[kSeq] != seq0[i] && tmp[kSeq] == tmp[kSeqEnd])
				return hits[i];
	}
	return nullptr;
}

void scanner()
{
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
	ULONGLONG next = 0;
	while (!g_stop)
	{
		const ULONGLONG now = GetTickCount64();
		if (g_want_scan && now >= next)
		{
			next = now + 5000;
			const auto hits = scan();
			if (float *live = pick_live(hits))
			{
				g_block = live;
				g_want_scan = false;
				logf("found the script's array at %p", live);
			}
		}
		if (g_registered_present && GetModuleHandleW(L"astra.addon64") != g_addon.mod)
		{
			g_registered_present = false;
			g_addon = astra::Addon{};
			logf("astra.addon64 went away or was loaded again: binding again");
		}
		if (!g_registered_present && g_addon.bind())
		{
			if (!g_addon.on_present)
			{
				logf("astra.addon64 has no astra_provider_on_present (provider API < 2): nothing to do");
				return;
			}
			if (g_addon.identity)
			{
				// [debug] Integration: the [integration] id this game's integration is installed under when it is not
				// Astra's own - a test release in another repository may not carry the astra. prefix (the catalogue
				// refuses it reserved-id) - for Astra Link's hello and its link file name the installed id
				char id[64] = "astra.witcher3";
				wchar_t w[64];
				GetPrivateProfileStringW(L"debug", L"Integration", L"", w, 64, (g_dir + L"AstraW3.ini").c_str());
				if (w[0])
					WideCharToMultiByte(CP_UTF8, 0, w, -1, id, sizeof id, nullptr, nullptr);
				logf("identity %s", id);
				g_addon.identity(id, "The Witcher 3: Wild Hunt");
			}
			if (g_addon.engine)
				g_addon.engine("redengine3");
			// her rests are asked for in here (rest_look): her engine is not to start one of its own
			if (g_addon.param)
				g_addon.param("own_rests", 1.0f);
			if (g_addon.anchor)
				g_addon.anchor("feet");
			// asked before the first camera: her engine then knows that she is put where her star is
			if (g_addon.gather && g_addon.cut)
				g_addon.gather(nullptr, nullptr);
			g_addon.on_present(&on_present, nullptr);
			g_registered_present = true;
			g_rebound = true;
			logf("add-on bound (provider API %d), called at every Present", g_addon.version ? g_addon.version() : 0);
		}
		Sleep(100);
	}
}

// ---- the frame (the present thread) ----
astra::follow::Her g_her;
astra::follow::Late g_looks;
bool g_spot_free = true;
astra::follow::Sized g_size;      // her size as the player set it in Astra
astra::follow::Gather g_gather;   // where her star flies as she comes back to a body
float g_asked = 0;                // the number of the last question about a place there
int g_asked_spot = -1;            // ...and which place of g_gather it was about; -1: none is open
astra::follow::PuffsSeen g_puffs; // her teleport's puffs the engine was told of
astra::follow::Motion g_motion;
float g_last[kLen];
astra::early::Turn g_turn;        // which of the script's records is this picture's
bool g_have_last = false;
float g_last_seq = -1;
ULONGLONG g_seq_moved_at = 0;
bool g_shown = false;
unsigned long long g_frame = 0;
double g_ground = NAN;
double g_prev_t = 0;

// Astra Link (provider API 7, AstraPlugins spec/games/link-v1.md): what happens in the Continent, for her AI - the
// add-on keeps the session, and only when Astra started the game from its catalogue; otherwise these calls do nothing.
//   the context (witcher3/astra/context.json, 8 keys, link-v1.md section 6's maximum): hour, health_pct, combat (calm /
//   fighting: IsInCombat), on_horse, in_boat, foul_weather (the script's sky clarity: rain, storm, fog or snow), region
//   (link_facts::witcher3_region), indoors - ids, numbers and booleans, never the game's text;
//   quiet while paused, loading, in a dialogue or a cutscene, or under the free camera;
//   the events session_started, player_hurt, player_died (link_facts::Lifecycle; no player_revived: a death in this
//   game is a load) and goal_reached (link_facts::Tally over the script's count of tracked objectives done).
// A script from before Astra Link ([90] 0) gives only session_started and the context the older slots carry.
int g_quiet_said = -1;

/// Astra Link's quiet, said when it changes (also with no script array: the main menu, a load).
void link_quiet(bool quiet)
{
	if (g_addon.link_quiet && int(quiet) != g_quiet_said)
	{
		g_quiet_said = int(quiet);
		g_addon.link_quiet(quiet ? 1 : 0);
	}
}

void send_link(const float s[kLen], int flags, bool in_world, ULONGLONG now)
{
	if (!g_addon.link_context || !g_addon.link_event || !g_addon.link_quiet)
		return; // an add-on before provider API 7
	link_quiet(!in_world || (flags & (kPaused | kLoading | kScene | kFreeCam)));
	const bool live = g_addon.link_state && g_addon.link_state() == 2;
	const bool facts = s[kLinkOk] > 0.5f;
	const bool dead = facts && (static_cast<int>(s[kLinkFlags]) & 2);
	float health = facts && std::isfinite(s[kVitality]) ? std::clamp(s[kVitality], 0.0f, 1.0f) : -1.0f;
	if (dead)
		health = 0.0f;
	// read only in the world: a loading screen holds the script's old vitality, so a save loaded lower would be a hurt
	// (the stage B review); the reads' gap over the load makes the first one after it a first read (health_rules)
	static astra::health_rules::Health rules;
	const bool hurt = in_world && health >= 0 && rules.read(now, health).hurt;
	static astra::link_facts::Lifecycle life;
	for (const auto &e : life.step(now, in_world, health, hurt, live))
	{
		if (std::strcmp(e.word, "player_revived") == 0)
			continue; // not declared: a death here ends in a load
		g_addon.link_event(e.word, e.data.c_str());
		logf("Astra Link: %s %s", e.word, e.data.c_str());
	}
	if (!in_world)
		return;
	static ULONGLONG next = 0;
	if (now < next)
		return;
	next = now + 500;
	static astra::link_facts::Tally goals;
	for (int n = facts ? goals.step(now, true, s[kGoals], live) : 0; n > 0; --n)
	{
		g_addon.link_event("goal_reached", "{}");
		logf("Astra Link: goal_reached {}");
	}
	astra::link_facts::Object c;
	if (std::isfinite(s[kClock]) && s[kClock] >= 0)
		c.set("hour", static_cast<int>(s[kClock]) % 24);
	if (health >= 0)
		c.set("health_pct", astra::link_facts::pct(health));
	if (facts)
		c.set_id("combat", (static_cast<int>(s[kLinkFlags]) & 1) ? "fighting" : "calm");
	c.set("on_horse", (flags & kHorse) != 0);
	c.set("in_boat", (flags & kBoat) != 0);
	if (std::isfinite(s[kClock + 1]))
		c.set("foul_weather", s[kClock + 1] <= 0.2f);
	if (facts)
		c.set_id("region", astra::link_facts::witcher3_region(static_cast<int>(s[kRegion])));
	c.set("indoors", (flags & kIndoors) != 0);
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

void show(bool on)
{
	if (g_rebound.exchange(false))
		g_shown = !on, g_quiet_said = -1; // a new add-on instance knows neither
	if (on == g_shown)
		return;
	g_shown = on;
	if (g_addon.visible)
		g_addon.visible(on ? 1 : 0);
	logf("visible %d", on ? 1 : 0);
}

void to_gl(double x, double y, double z, double out[3])
{
	out[0] = x, out[1] = z, out[2] = -y;
}
void to_gl(double x, double y, double z, float out[3])
{
	out[0] = static_cast<float>(x), out[1] = static_cast<float>(z), out[2] = static_cast<float>(-y);
}

// The ground under her feet for her legs (provider API 6, common/feet_ground.hpp). The script finds it: every 3rd tick
// it reads her feet we wrote ([64..71]) and answers with the static world's ground under each ([72..85]) - about the
// point it read, a tick or a few late, so an answer is taken for a foot still within kFootAnswerM of that point (a
// standing foot keeps still). Off ([her] FootGround=0, or an add-on before API 6, which has neither call), her feet in
// the array are zero and the script traces nothing: she stands on one floor at her placement, as before.
constexpr double kFootAnswerM = 0.25;
// Geralt stands 1.85 m; the head he is known by is this share of it above his feet
constexpr double GERALT_TALL = 1.85;
constexpr double HEAD_UP = 0.93;
void send_feet_ground(float *b, const float s[kLen], ULONGLONG now_ms)
{
	const bool on = g_set.ground && g_set.foot_ground && g_her.placed && g_addon.feet && g_addon.ground;
	double gl[2][3] = {};
	const int known = on ? g_addon.feet(gl[0], gl[1]) : 0;
	float w[8] = {};
	for (int k = 0; k < 2; ++k)
		if (known & (1 << k))
		{
			const astra::feet::Game f = astra::feet::from_gl(gl[k]);
			w[4 * k] = static_cast<float>(f.x), w[4 * k + 1] = static_cast<float>(f.y);
			w[4 * k + 2] = static_cast<float>(f.z), w[4 * k + 3] = 1.0f;
		}
	safe_write(b + kFeet, w, sizeof w);
	if (!on)
		return;
	static astra::feet::Pace pace;
	astra::feet::hand_off(
		pace, now_ms, { g_her.x, g_her.y, g_her.z }, g_set.scale * g_size.now, g_set.foot_lift,
		[&](double l[3], double r[3]) {
			std::copy(gl[0], gl[0] + 3, l), std::copy(gl[1], gl[1] + 3, r);
			return known;
		},
		[&](int k, const astra::feet::Game &f, astra::feet::Ground &g) {
			const float *a = s + kFeetAnswer + 7 * k;
			if (a[6] < 0.5f || std::hypot(a[0] - f.x, a[1] - f.y) > kFootAnswerM)
				return false;
			g.at = { a[0], a[1], a[2] };
			g.up = { a[3], a[4], a[5] };
			return true;
		},
		g_addon.ground, [](const char *fmt, auto... a) { logf(fmt, a...); });
}

/// What her walk has to know of her spot and her way (common/late.hpp): the script looks on its next tick, a picture or two
/// later the answers are here.
void walk_look(float *b, const float s[kLen], astra::follow::Player &p, double dt, double t)
{
	constexpr int kMost = 24;
	static astra::follow::Question out[kMost];
	static int open = 0;
	static float number = 0;
	static double since = 0;
	astra::follow::Late &l = g_looks;
	l.begin(g_her, p, dt, t);
	if (open && s[kWalkAnswerN] == number)
	{
		for (int i = 0; i < open; ++i)
			l.answer(out[i].number, static_cast<int>(std::lround(s[kWalkAnswer + i])));
		open = 0;
	}
	else if (open && t - since > 1)
		open = 0; // the script started over (a load)
	if (open)
		return;
	open = l.ask(g_her, p, out, kMost);
	for (int i = 0; i < l.asks.noted; ++i)
	{
		using astra::follow::Note;
		const Note &n = l.asks.notes[i];
		switch (n.what)
		{
		case Note::SpotTaken: logf("her spot (%.2f %.2f) is not free: (%.2f %.2f) instead", n.x, n.y, n.to_x, n.to_y); break;
		case Note::SpotFree: logf("her spot is free"); break;
		case Note::WayStraight: logf("her way: straight"); break;
		case Note::WayAround: logf("her way: around, via (%.2f %.2f)", n.to_x, n.to_y); break;
		case Note::WayNone: logf("her way: none found to (%.2f %.2f) from (%.2f %.2f)", n.x, n.y, n.to_x, n.to_y); break;
		case Note::GivenUp: logf("no way to her goal (%.2f %.2f) from (%.2f %.2f) for %.0f s: she is put at her spot", g_her.goal_x, g_her.goal_y, g_her.x, g_her.y, astra::follow::STUCK_TIME); break;
		default: break;
		}
	}
	l.asks.noted = 0;
	if (!open)
		return;
	float q[1 + 7 * kMost] = {};
	q[0] = static_cast<float>(open);
	for (int i = 0; i < open; ++i)
	{
		q[1 + 7 * i] = static_cast<float>(out[i].what);
		for (int k = 0; k < 6; ++k)
			q[2 + 7 * i + k] = static_cast<float>(out[i].at[k]);
	}
	number = number < 1e6f ? number + 1 : 1;
	since = t;
	safe_write(b + kWalk, q, sizeof q);
	safe_write(b + kWalkN, &number, sizeof number); // last: the script answers a number it has not answered
}

/// A rest of hers is due: a place for it. The script casts kLinesMost lines a tick and answers by the next Present.
void rest_look(float *b, const float s[kLen], const astra::follow::Player &p, double t)
{
	constexpr int kLinesMost = 8;
	static astra::rest::Finder finder;
	static float number = 0;
	static int open = 0, of = -1; // how many lines are out, and of which search
	static double since = 0;
	if (open && s[kLinesAnswerN] == number)
	{
		if (of == finder.number())
		{
			astra::rest::Hit h[kLinesMost];
			for (int i = 0; i < open; ++i)
			{
				const float *a = s + kLinesAnswer + 4 * i;
				h[i] = { a[0] > 0.5f, a[1], a[2], a[3] };
			}
			finder.search().answer(h, static_cast<size_t>(open));
		}
		open = 0;
	}
	else if (open && t - since > 1)
		open = 0; // the script started over (a load)
	const bool looked = g_her.rest.phase == astra::rest::Phase::Look;
	if (finder.wants(g_her, p))
	{
		if (open)
			return;
		float q[1 + 7 * kLinesMost] = {};
		for (const auto &r : finder.search().asked())
		{
			if (open == kLinesMost)
				break;
			const float one[7] = { static_cast<float>(r.what), static_cast<float>(r.ax), static_cast<float>(r.ay), static_cast<float>(r.az),
				static_cast<float>(r.bx), static_cast<float>(r.by), static_cast<float>(r.bz) };
			std::memcpy(q + 1 + 7 * open++, one, sizeof one);
		}
		q[0] = static_cast<float>(open);
		number = number < 1e6f ? number + 1 : 1;
		of = finder.number(), since = t;
		safe_write(b + kLines, q, sizeof q);
		safe_write(b + kLinesN, &number, sizeof number); // last: the script answers a number it has not answered
		return;
	}
	static int said = 0;
	if (!looked || said++ >= 200)
		return;
	const auto &r = g_her.rest;
	if (r.phase == astra::rest::Phase::Walk)
		logf("her rest: %s at (%.2f %.2f %.2f) yaw %.0f, %.1f m to go%s; %zu lines", r.to.kind == astra::rest::Kind::Stand ? "a stroll" : astra::rest::token(r.to.kind), r.to.x, r.to.y, r.to.z, r.to.yaw,
			std::hypot(r.to.x - g_her.x, r.to.y - g_her.y), r.to.round ? " round him" : "", finder.search().cast());
	else
		logf("her rest: no place for %s; %zu lines", r.looks_for == astra::rest::Kind::Camera ? "a visit" : r.looks_for == astra::rest::Kind::Stand ? "a stroll" : "a rest", finder.search().cast());
}

/// Her star's place (astra_provider_gather): the script is asked about one place after another - free, its floor, a drop
/// beside it - and she is put at the best (follow.hpp Gather). True: put in this frame. She is not on a horse, in a boat
/// or in the water: there her star goes to her as before.
bool gather(float *b, const float s[kLen], const astra::follow::Player &p, int flags, double dt)
{
	if (!g_addon.gather || !g_addon.cut)
		return false;
	double gl[3] = {};
	int age_ms = 0;
	const unsigned n = g_addon.gather(gl, &age_ms);
	const astra::feet::Game star = astra::feet::from_gl(gl);
	if (n != g_gather.seen)
		g_asked_spot = -1; // an open question was the last gathering's
	const bool looked = g_gather.looking;
	if (g_asked_spot >= 0 && s[kAskAnswer] == g_asked)
	{
		astra::follow::gather_answer(g_gather, s[kAskAnswer + 2] > 0.5f, s[kAskAnswer + 1], s[kAskAnswer + 2] > 1.5f);
		g_asked_spot = -1;
	}
	const bool can = g_set.follow && !(flags & (kHorse | kBoat | kSwim));
	const bool cut = astra::follow::gather_step(g_gather, g_her, p, n, age_ms, star.x, star.y, can, dt);
	double x, y;
	if (cut)
	{
		g_asked_spot = -1;
		g_ground = g_her.z;
		logf("she gathers where her star is: star (%.2f %.2f), Geralt (%.2f %.2f %.2f) -> her (%.2f %.2f %.2f), %s, %d places asked, %d ms",
			star.x, star.y, p.x, p.y, p.z, g_her.x, g_her.y, g_her.z, g_gather.chosen == astra::follow::GATHER_USUAL ? "none free there: her usual place" : "beside it",
			g_gather.next, age_ms);
	}
	else if (looked && !g_gather.looking)
		logf("she gathers where she ran: %s, %d places asked, %d ms", can ? "no free floor by her star" : "he rides or swims", g_gather.next, age_ms);
	else if (g_asked_spot < 0 && astra::follow::gather_spot(g_gather, x, y))
	{
		g_asked_spot = g_gather.next;
		g_asked = g_asked < 1e6f ? g_asked + 1 : 1;
		const float at[2] = { static_cast<float>(x), static_cast<float>(y) };
		safe_write(b + kAsk, at, sizeof at);
		safe_write(b + kAskN, &g_asked, sizeof g_asked); // last: the script answers a number it has not answered
	}
	return cut;
}

void frame()
{
	read_settings();
	float *b = g_block;
	const ULONGLONG now_ms = GetTickCount64();
	if (!b)
		return link_quiet(true), show(false);
	float s[kLen];
	if (!read_block(b, s))
	{
		g_block = nullptr;
		g_want_scan = true;
		logf("the array is gone (a load?): looking again");
		return link_quiet(true), show(false);
	}
	if (s[kSeq] != s[kSeqEnd]) // torn: the script is writing it right now - the last whole one
	{
		if (!g_have_last)
			return;
		std::memcpy(s, g_last, sizeof(float) * astra::early::kKept); // the kept ones are whole by themselves
	}
	else
		std::memcpy(g_last, s, sizeof s), g_have_last = true;
	if (s[kSeq] != g_last_seq)
		g_last_seq = s[kSeq], g_seq_moved_at = now_ms;
	// an add-on that does not say which call is for a picture of the game's own: the newest, as before
	if (g_addon.draws)
	{
		float rows[16], aspect = 0.0f;
		astra::early::Went went;
		// (the probe point is 10 m ahead and 1 m up: its view y is 0.1 / the view's half height)
		const bool known = g_addon.camera_moved && g_addon.camera_moved(rows, &aspect) == 1 && std::fabs(s[kProbe + 1]) > 1e-4f &&
			astra::early::went(rows, aspect, 0.1f / std::fabs(s[kProbe + 1]), g_set.near_m, went);
		g_turn.pick(s, g_addon.draws() != 0, known ? &went : nullptr);
	}
	const bool stalled = now_ms - g_seq_moved_at > 400;
	if (stalled && now_ms - g_seq_moved_at > 5000)
		g_want_scan = true; // a stale copy left by a load, or a long pause: look whether a live one is elsewhere
	const int flags = static_cast<int>(s[kFlags]);
	const bool hidden = stalled || (flags & (kPaused | kLoading | kScene | kFreeCam | kBoat | kSwim)) ||
		((flags & kHorse) && g_set.hide_on_horse);

	{
		static ULONGLONG said = 0;
		if (now_ms >= said)
		{
			said = now_ms + 2000;
			logf("cam (%.2f %.2f %.2f) fwd (%.2f %.2f %.2f) fov %.2f probe %.3f %.3f %g | player (%.2f %.2f %.2f) | flags %d "
				 "seq %g%s | her (%.2f %.2f %.2f) ground %.2f (navmesh %.2f) | camera component: nearPlane %g, custom near %.3f, fov %.1f | her spot %s",
				s[kCamPos], s[kCamPos + 1], s[kCamPos + 2], s[kCamFwd], s[kCamFwd + 1], s[kCamFwd + 2], s[kFov], s[kProbe],
				s[kProbe + 1], s[kProbe + 2], s[kPos], s[kPos + 1], s[kPos + 2], flags, s[kSeq], stalled ? " (stalled)" : "",
				g_her.x, g_her.y, g_her.z, g_ground, s[kNavZ] > -9999.0f ? s[kNavZ] : NAN, s[kCamComp], s[kCamComp + 1], s[kCamComp + 2],
				g_spot_free ? "free" : "blocked, moved to a free one");
		}
	}
	{
		static ULONGLONG said = 0;
		if (now_ms >= said)
		{
			said = now_ms + 30000;
			const auto &e = g_turn;
			logf("the script's records, each picture its own: %u pictures so far, %u with the next tick there already, %u before theirs, "
				 "%u without theirs, %u told by the game's camera, moved over %u times; %u compared with the tick's own, apart (mean / worst): camera %.4f / %.4f m, its aim "
				 "%.5f / %.5f, Geralt %.4f / %.4f m, the clock %.5f / %.5f s",
				e.pictures, e.held, e.late, e.missed, e.told, e.moved, e.compared, e.mean(0), e.worst[0], e.mean(1), e.worst[1], e.mean(2), e.worst[2], e.mean(3), e.worst[3]);
		}
	}
	send_link(s, flags, !stalled && !(flags & kLoading), now_ms);
	if (hidden)
	{
		g_her.rest.away_for = 0; // a menu, a load, a talk: somebody is there
		return show(false);
	}
	show(g_her.placed);

	LARGE_INTEGER qf, qc;
	QueryPerformanceFrequency(&qf);
	QueryPerformanceCounter(&qc);
	const double t = double(qc.QuadPart) / double(qf.QuadPart);
	const double dt = g_prev_t > 0 ? std::min(t - g_prev_t, 0.1) : 1.0 / 60;
	g_prev_t = t;

	astra::follow::Player p;
	p.x = s[kPos], p.y = s[kPos + 1], p.z = s[kPos + 2];
	p.yaw = std::atan2(s[kFwd + 1], s[kFwd]) * 180.0 / astra::follow::PI;
	p.camera_dist = std::hypot(s[kCamPos] - p.x, s[kCamPos + 1] - p.y);
	p.has_lens = true, p.lens_x = s[kCamPos], p.lens_y = s[kCamPos + 1];
	p.back = g_set.back, p.side = g_set.side;
	p.keep = g_set.keep, p.follow_start = g_set.follow_start, p.roam_radius = g_set.roam_radius, p.max_speed = g_set.max_speed, p.over = 1.0;
	p.run_off = g_set.run_off, p.calm = g_set.calm, p.jog = g_set.jog;
	g_size.fit(p, g_her, g_set.scale, g_addon.size_set(), g_addon.seen(), dt);
	static double size_said = 1;
	if (std::fabs(g_size.now - size_said) > 0.005 && g_size.now == g_addon.size_set())
	{
		size_said = g_size.now;
		logf("her size is %.0f%%: her pace x%.2f, her distances x%.2f", size_said * 100, p.pace_by, p.wider);
	}
	g_motion.sample(p.x, p.y, t);

	// the ground under her: the script's navmesh answer for the spot we wrote last frame
	if (g_set.ground && g_her.placed && s[kGround + 1] > 0.5f && std::hypot(s[kHer] - g_her.x, s[kHer + 1] - g_her.y) < 0.5)
		g_ground = s[kGround];
	else if (!g_her.placed || !g_set.ground)
		g_ground = NAN;

	static float placed_ahead = 0;
	if (g_set.place_ahead > 0 && g_set.place_ahead != placed_ahead && g_her.placed)
	{
		placed_ahead = g_set.place_ahead;
		const double l = std::hypot(s[kCamFwd], s[kCamFwd + 1]);
		if (l > 1e-3)
		{
			g_her.x = s[kCamPos] + s[kCamFwd] / l * g_set.place_ahead;
			g_her.y = s[kCamPos + 1] + s[kCamFwd + 1] / l * g_set.place_ahead;
			g_her.z = p.z;
			g_her.yaw = std::atan2(-s[kCamFwd + 1], -s[kCamFwd]) * 180.0 / astra::follow::PI;
			astra::follow::halt(g_her);
			g_ground = NAN;
			logf("placed ahead %.1f m: (%.2f %.2f)", g_set.place_ahead, g_her.x, g_her.y);
		}
	}
	// her spot and her way: the game's word
	g_looks.maps = g_looks.stands_in = false; // it does not say which places its navmesh knows, nor what she stands in
	g_looks.asks.spots = g_set.free_spot != 0, g_looks.asks.ways = g_set.paths != 0;
	g_looks.asks.spot_every = g_looks.asks.way_every = 45; // ms: cheap for a script that looks once a tick
	walk_look(b, s, p, dt, t);
	g_spot_free = !p.has_free_spot;
	// a new add-on counts its gatherings from 1 again
	static HMODULE gathers_of = nullptr;
	if (gathers_of != g_addon.mod)
		gathers_of = g_addon.mod, g_gather = {}, g_her.held = false;
	const bool cut = gather(b, s, p, flags, dt);
	{
		// away from the keyboard: the camera is his view, and what she does not sit through
		p.has_eye = true, p.eye_x = s[kCamPos], p.eye_y = s[kCamPos + 1], p.eye_z = s[kCamPos + 2];
		p.view = std::atan2(s[kCamFwd + 1], s[kCamFwd]) * 180.0 / astra::follow::PI;
		p.tilt = std::asin(std::clamp(double(s[kCamFwd + 2]), -1.0, 1.0)) * 180.0 / astra::follow::PI;
		p.half_tall = s[kProbe + 2] > 0.5f && std::fabs(s[kProbe + 1]) > 1e-4f ? std::atan(0.1 / std::fabs(s[kProbe + 1])) * 180.0 / astra::follow::PI : 0; // (as the camera below)
		p.half_wide = p.half_tall > 0 && std::fabs(s[kProbe]) > 1e-4f ? std::atan(0.1 / std::fabs(s[kProbe])) * 180.0 / astra::follow::PI : 0;
		p.rest_now = !(s[kLinkOk] > 0.5f && static_cast<int>(s[kLinkFlags]) != 0) && !(flags & kHorse);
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
		p.rests = takes && g_set.rest && g_set.follow;
		g_her.rest.haste = g_set.rest_haste, g_her.rest.only = astra::rest::kind_of(g_set.rest_only);
		if (p.rests && !cut)
			rest_look(b, s, p, t);
	}
	if (!cut && (g_set.follow || !g_her.placed))
		astra::follow::step(g_her, p, g_motion, dt, g_ground);
	if (!g_her.placed)
		return; // she comes once the game has said where she can
	show(true);
	astra::rest::raise_rests(g_her.rest, [](const char *token) {
		if (g_addon.cue)
			g_addon.cue("trigger", token);
		logf("her rest: %s at (%.2f %.2f %.2f) yaw %.0f, he has been away %.0f s", token, g_her.x, g_her.y, g_her.z, g_her.yaw, g_her.rest.away_for);
	});
	// her teleport in a puff of smoke: her animation set throws it (astra-companion's teleport_* rows)
	astra::follow::raise_puffs(g_her, g_puffs, [](const char *token) {
		if (g_addon.cue)
			g_addon.cue("trigger", token);
		logf("her teleport: %s at (%.2f %.2f %.2f)", token, g_her.x, g_her.y, g_her.z);
	});
	write_her(b, static_cast<float>(g_her.x), static_cast<float>(g_her.y), static_cast<float>(g_her.z));
	send_feet_ground(b, s, now_ms);

	// the sun: from the game's clock and its sky; her in its light by the script's ray from her chest toward it
	if (g_set.sun && g_addon.light)
	{
		const double hour = g_set.sun_hour >= 0 ? g_set.sun_hour : s[kClock];
		const bool indoors = (flags & kIndoors) != 0;
		// the script's ray answers 0 or 1 every 3rd frame; at a low sun it skims the ground and the grass's edges, and
		// a raw answer switched her shadow on and off between frames - so it is eased over a quarter of a second
		static double in_sun_eased = -1.0;
		const double ray = indoors ? 0.0 : s[kInSun + 1] > 0.5f ? s[kInSun] : -1.0;
		if (ray < 0.0 || in_sun_eased < 0.0)
			in_sun_eased = ray;
		else
			in_sun_eased += (ray - in_sun_eased) * std::min(1.0, dt / 0.25);
		const double in_sun = in_sun_eased;
		// the sky's clearness comes from the weather's NAME, a step; the game blends one weather into the next over a
		// minute or so, and her shadow vanished in one frame where the game's faded (2026-12-07) - so it is eased
		// over ~20 s
		static double sky_eased = -1.0;
		const double sky = std::clamp(static_cast<double>(s[kClock + 1]), 0.0, 1.0);
		if (sky_eased < 0.0)
			sky_eased = sky;
		else
			sky_eased += (sky - sky_eased) * std::min(1.0, dt / 20.0);
		astra::sun::Light l =
			astra::sun::light_at(g_set.sun_path, g_set.sun_marks, hour, sky_eased, in_sun, g_set.moon_shadow != 0);
		if (l.moon && indoors)
			l.intensity = 0.0f; // a room is its candles', not the night's
		float toward[3];
		to_gl(l.toward[0], l.toward[1], l.toward[2], toward);
		g_addon.light(toward, l.color, l.intensity, l.visible);
		const float d[4] = { static_cast<float>(l.toward[0]), static_cast<float>(l.toward[1]), static_cast<float>(l.toward[2]),
			static_cast<float>(1.2 * std::max(g_set.scale * g_size.now, 0.45)) };
		safe_write(b + kSunDir, d, sizeof d);
		static ULONGLONG said = 0;
		if (now_ms >= said)
		{
			said = now_ms + 2000;
			logf("  %s at %.2f h: azimuth %.0f (from +y, toward +x), %.0f up | sky %.2f, in its light %.2f%s -> intensity %.2f, shadow %.2f",
				l.moon ? "the moon" : "the sun", hour, std::atan2(l.toward[0], l.toward[1]) * 180.0 / astra::follow::PI,
				std::asin(std::clamp(l.toward[2], -1.0, 1.0)) * 180.0 / astra::follow::PI, sky_eased, in_sun, indoors ? " (indoors)" : "",
				l.intensity, l.visible);
		}
	}

	// her placement first, then the camera (the API's order)
	const double hy = g_her.yaw * astra::follow::PI / 180.0;
	double feet[3];
	float hf[3], up[3], vel[3];
	to_gl(g_her.x, g_her.y, g_her.z, feet);
	to_gl(std::cos(hy), std::sin(hy), 0, hf);
	to_gl(0, 0, 1, up);
	to_gl(g_her.vx, g_her.vy, 0, vel);
	// his head, before her placement: his camera is behind him, so without it her engine only guesses where he is and how
	// fast he goes
	if (g_addon.look)
	{
		double head[3];
		to_gl(p.x, p.y, p.z + HEAD_UP * GERALT_TALL, head);
		g_addon.look(head);
	}
	if (cut)
		g_addon.cut();
	if (g_addon.sizes_her)
		g_addon.sizes_her(1);
	g_addon.avatar(feet, hf, up, vel, static_cast<float>(g_her.speed), 0, static_cast<float>(g_set.scale * g_size.now));

	double eye[3];
	float cf[3], cu[3];
	to_gl(s[kCamPos], s[kCamPos + 1], s[kCamPos + 2], eye);
	to_gl(s[kCamFwd], s[kCamFwd + 1], s[kCamFwd + 2], cf);
	to_gl(s[kCamUp], s[kCamUp + 1], s[kCamUp + 2], cu);
	float fov = s[kFov];
	int horizontal = 1;
	if (g_set.fov_mode == 0 && s[kProbe + 2] > 0.5f && std::fabs(s[kProbe + 1]) > 1e-4f)
	{
		// the probe point is 10 m ahead and 1 m up: its view y is 0.1 / tan(vfov / 2)
		fov = static_cast<float>(2.0 * std::atan(0.1 / std::fabs(s[kProbe + 1])) * 180.0 / astra::follow::PI);
		horizontal = 0;
	}
	else if (g_set.fov_mode == 2)
		horizontal = 0;
	fov *= g_set.fov_scale;
	g_frame++;
	if (g_addon.clock && s[kSteps] >= 2.0f)
	{
		static double steps = 0.0;
		static float last = 0.0f;
		const float by = s[kSteps] - last;
		steps += by < -32.0f ? by + 64.0f : by; // it starts over at 64
		last = s[kSteps];
		g_addon.clock(steps);
	}
	if (g_addon.camera2)
		g_addon.camera2(g_frame, eye, cf, cu, fov, horizontal, 0.0f, g_set.near_m, g_set.far_m);
	else
		g_addon.camera(g_frame, eye, cf, cu, fov, horizontal, 0.0f, g_set.near_m);
}

std::wstring module_dir(HMODULE m)
{
	wchar_t path[MAX_PATH];
	const DWORD n = GetModuleFileNameW(m, path, MAX_PATH);
	std::wstring s(path, n);
	const size_t slash = s.find_last_of(L"\\/");
	return slash == std::wstring::npos ? L"" : s.substr(0, slash + 1);
}

// ---- ReShade: register as an add-on so that ReShade keeps us loaded (nothing of its API is used) ----
HMODULE reshade_module()
{
	HMODULE mods[1024];
	DWORD need = 0;
	if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &need))
		return nullptr;
	for (DWORD i = 0; i < need / sizeof(HMODULE) && i < 1024; i++)
		if (GetProcAddress(mods[i], "ReShadeRegisterAddon") && GetProcAddress(mods[i], "ReShadeUnregisterAddon"))
			return mods[i];
	return nullptr;
}
constexpr uint32_t kReShadeApi = 20; // ReShade 6.8's RESHADE_API_VERSION
} // namespace

void on_present(void *)
{
	__try
	{
		frame();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		static int said = 0;
		if (said++ < 5)
			logf("a fault in the frame: contained");
	}
}

extern "C" __declspec(dllexport) const char *NAME = "Astra for The Witcher 3";
extern "C" __declspec(dllexport) const char *DESCRIPTION =
	"Hands the game's camera and Geralt to the Astra add-on (astra.addon64); needs the modAstra script mod.";

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		g_self = module;
		g_dir = module_dir(module);
		HMODULE rs = reshade_module();
		auto reg = rs ? reinterpret_cast<bool (*)(void *, uint32_t)>(GetProcAddress(rs, "ReShadeRegisterAddon")) : nullptr;
		if (!reg || !reg(module, kReShadeApi))
			return FALSE;
		// never unloaded before the process ends: the scanner thread and the add-on's present callback run our code
		HMODULE pinned = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
			reinterpret_cast<LPCWSTR>(&DllMain), &pinned);
		g_thread = std::thread(scanner);
	}
	else if (reason == DLL_PROCESS_DETACH)
		g_stop = true; // pinned: only the process's end comes here - call nobody (the add-on may be gone)
	return TRUE;
}
