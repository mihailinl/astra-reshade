// plugin.cpp - AstraRED4's RED4ext entry: it registers a callback on the game's Running state and calls the core
// (core.cpp) once per frame on the game's main thread, inside a fault guard (a fault in the core is logged and that
// frame dropped; the game goes on).
//
// Whether the core runs at all is decided once, at load (loader/start_rules.h, loader/start_win.h): the game folder
// holds RED4ext and this plugin, ReShade and the add-on stay in Astra's profile (the owner's choice, 2026-12-09).
// Astra's own start (-AstraConfig, or the launcher's play-arm.json) loads her ReShade from the profile here, early
// in the game's start, before its renderer; a plain Steam Play registers nothing and the game runs as without her.
// A ReShade with our add-on beside the exe (installed by hand) carries her in any start; the player's own ReShade
// alone keeps her out (two ReShades cannot share a process). What it decided: ${profile}/astra-loader.log, and for
// Astra's start ${profile}/astra-loader-status.json, as the Unreal loader writes them.
//
// ASTRA_HOT (the developer's build): the core is a separate AstraRED4Core.dll beside this plugin. It is loaded from a
// COPY (so the file itself stays writable), and when the file changes the old copy is let go and the new one loaded -
// a running game takes a new core without a restart. A release build links the core in and has none of this.

#define _CRT_SECURE_NO_WARNINGS
#include <RED4ext/RED4ext.hpp>

#include "core.h"
#include "../../../../loader/start_rules.h"
#include "../../../../loader/start_win.h"

#include <windows.h>

#include <string>

namespace
{
std::wstring g_dir;
int g_rt[3] = { 0, 0, 0 };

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

#ifdef ASTRA_HOT
struct Hot
{
	HMODULE mod = nullptr;
	void (*init)(const wchar_t *, int, int, int) = nullptr;
	void (*tick)() = nullptr;
	void (*exit)() = nullptr;
	FILETIME stamp{};
	ULONGLONG next_check = 0;
	int generation = 0;

	void unload()
	{
		if (mod)
		{
			if (exit)
				exit();
			FreeLibrary(mod);
		}
		mod = nullptr, init = nullptr, tick = nullptr, exit = nullptr;
	}

	void poll()
	{
		const ULONGLONG now = GetTickCount64();
		if (now < next_check)
			return;
		next_check = now + 1000;
		const std::wstring src = g_dir + L"AstraRED4Core.dll";
		WIN32_FILE_ATTRIBUTE_DATA a{};
		if (!GetFileAttributesExW(src.c_str(), GetFileExInfoStandard, &a))
			return;
		if (mod && CompareFileTime(&a.ftLastWriteTime, &stamp) == 0)
			return;
		unload();
		generation++;
		const std::wstring copy = g_dir + L"AstraRED4Core.loaded-" + std::to_wstring(generation % 2) + L".dll";
		if (!CopyFileW(src.c_str(), copy.c_str(), FALSE))
			return; // still being written: next second
		mod = LoadLibraryW(copy.c_str());
		if (!mod)
			return;
		init = reinterpret_cast<decltype(init)>(GetProcAddress(mod, "astra_core_init"));
		tick = reinterpret_cast<decltype(tick)>(GetProcAddress(mod, "astra_core_tick"));
		exit = reinterpret_cast<decltype(exit)>(GetProcAddress(mod, "astra_core_exit"));
		if (!init || !tick || !exit)
		{
			FreeLibrary(mod);
			mod = nullptr;
			return;
		}
		stamp = a.ftLastWriteTime;
		init(g_dir.c_str(), g_rt[0], g_rt[1], g_rt[2]);
	}
} g_hot;

void core_tick()
{
	g_hot.poll();
	if (g_hot.tick)
		g_hot.tick();
}
void core_exit()
{
	g_hot.unload();
}
#else
void core_tick()
{
	static bool started = false;
	if (!started)
	{
		started = true;
		astra_core_init(g_dir.c_str(), g_rt[0], g_rt[1], g_rt[2]);
	}
	astra_core_tick();
}
void core_exit()
{
	astra_core_exit();
}
#endif

/// Whether the core runs in this start, and her ReShade loaded from the profile when it is Astra's (see the top).
bool astra_runs()
{
	const start_win::Launch l = start_win::launch();
	const start_win::BesideExe beside = start_win::reshade_beside(l.exe_dir);
	const start_win::Start st = start_win::judge_start(l);
	loader_rules::Status status;
	status.armed_by = st.by;
	const std::string armed = "armed by " + st.by;
	const std::string there = beside.file + " " + beside.version;
	switch (start_rules::decide(beside.reshade, beside.addon, st.armed))
	{
	case start_rules::Run::ByHand:
		// no status: its reasons are the Unreal loader's (stale-astra would tell the player nothing of Astra's loaded,
		// while here she runs) - and an older one, from a start of another kind, is taken away
		if (st.armed)
			l.log.line(armed + ": a ReShade with astra.addon64 is beside the exe (" + there + ", installed by hand): it carries her, none loaded from the profile");
		start_win::drop_status(l);
		return true;
	case start_rules::Run::Off:
		if (!st.armed)
		{
			l.log.line("AstraRED4: not armed (" + st.why + "): idle, the game runs without Astra");
			return false;
		}
		l.log.line(armed + ", but the player's own ReShade is beside the exe (" + there + "): nothing of Astra's loaded");
		status.file = beside.file, status.version = beside.version;
		start_win::write_status(l, status, "foreign-reshade");
		return false;
	case start_rules::Run::FromProfile:
		break;
	}
	DWORD err = 0;
	if (start_win::load_our_reshade(l.profile, err) == nullptr)
	{
		status.error = start_win::error_text("ReShade did not load", err);
		l.log.line(armed + ": " + status.error + " from the profile's reshade folder; Astra does not run");
		start_win::write_status(l, status, "load-failed");
		return false;
	}
	status.reshade = true;
	l.log.line(armed + ": ReShade loaded from the profile");
	start_win::write_status(l, status, "loaded");
	return true;
}

bool on_enter(RED4ext::CGameApplication *)
{
	return true;
}

bool on_update(RED4ext::CGameApplication *)
{
	static int faults = 0;
	__try
	{
		core_tick();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		if (faults < 5)
		{
			faults++;
			OutputDebugStringW(L"AstraRED4: a fault in the core's frame\n");
		}
	}
	return false;
}

bool on_exit(RED4ext::CGameApplication *)
{
	core_exit();
	return true;
}
} // namespace

RED4EXT_C_EXPORT bool RED4EXT_CALL Main(RED4ext::v1::PluginHandle aHandle, RED4ext::v1::EMainReason aReason,
	const RED4ext::v1::Sdk *aSdk)
{
	switch (aReason)
	{
	case RED4ext::v1::EMainReason::Load:
	{
		g_dir = module_dir();
		g_rt[0] = aSdk->runtime->major, g_rt[1] = aSdk->runtime->minor, g_rt[2] = static_cast<int>(aSdk->runtime->patch);
		if (!astra_runs())
			break; // nothing registered: the core never runs in this start
		static RED4ext::v1::GameState state{ &on_enter, &on_update, &on_exit };
		aSdk->gameStates->Add(aHandle, RED4ext::EGameStateType::Running, &state);
		break;
	}
	case RED4ext::v1::EMainReason::Unload:
		break;
	}
	return true;
}

RED4EXT_C_EXPORT void RED4EXT_CALL Query(RED4ext::v1::PluginInfo *aInfo)
{
	aInfo->name = L"AstraRED4";
	aInfo->author = L"Astra";
	aInfo->version = RED4EXT_V1_SEMVER(0, 1, 0);
	aInfo->runtime = RED4EXT_V1_RUNTIME_VERSION_LATEST;
	aInfo->sdk = RED4EXT_V1_SDK_VERSION_CURRENT;
}

RED4EXT_C_EXPORT uint32_t RED4EXT_CALL Supports()
{
	return RED4EXT_API_VERSION_1;
}
