// tools/proxytest.sh's stand-ins for our ReShade (loader_rules::kOurReShadeFile) (-DFAKE_RESHADE: exports ReShadeVersion, as ReShade does) and
// UE4SS.dll (ours, or the player's own: -DFAKE_CHAIN, with or without tests/proxy/fake_version.rc; -DFAKE_CRT_GETENV, built
// /MD: also what the shared UCRT's getenv says, UE4SS's own way of reading UE4SS_MODS_PATHS): each records, in its
// DllMain, the environment the loader gave it and whether ReShade was already loaded (the loader's order: ReShade
// first), for the test exe to print through fake_seen().
#include "../../loader/loader_rules.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef FAKE_RESHADE
extern "C" __declspec(dllexport) const char *ReShadeVersion = "0.0.0-fake";
#endif
// Every fake names UE4SS_MODS_PATHS (it reads it, below). -DFAKE_CHAIN adds the other name a UE4SS that can carry
// AstraUE beside the player's mods has in its file (loader_rules::MarkerScan): the fake of a 2025-11-24+ RE-UE4SS.
#ifdef FAKE_CHAIN
extern "C" __declspec(dllexport) const wchar_t *fake_chain_marker = L"ControllingModsTxt";
#endif

static std::string g_seen;

/// The variable's whole value, sized from the variable itself (a checkout path of any length).
static void add(const char *key, const wchar_t *var)
{
	std::string value = "<unset>";
	const DWORD need = GetEnvironmentVariableW(var, nullptr, 0);
	if (need > 0)
	{
		std::wstring v(need, L'\0');
		const DWORD n = GetEnvironmentVariableW(var, &v[0], need);
		if (n > 0 && n < need)
		{
			v.resize(n);
			const int bytes = WideCharToMultiByte(CP_UTF8, 0, v.data(), int(v.size()), nullptr, 0, nullptr, nullptr);
			value.assign(size_t(bytes > 0 ? bytes : 0), '\0');
			if (bytes > 0)
				WideCharToMultiByte(CP_UTF8, 0, v.data(), int(v.size()), &value[0], bytes, nullptr, nullptr);
		}
	}
	g_seen += (g_seen.empty() ? "" : "|") + std::string(key) + "=" + value;
}

#ifdef FAKE_CRT_GETENV
static bool g_apc_queued = false, g_apc_ran = false;
static std::string g_crt_mods;
#endif

extern "C" __declspec(dllexport) const char *fake_seen()
{
#ifdef FAKE_CRT_GETENV
	if (g_apc_queued)
	{
		// early: it ran before the exe's main() (Windows); late: only now, at this alertable wait (Wine)
		const bool early = g_apc_ran;
		if (!early)
			SleepEx(0, TRUE);
		g_apc_queued = false;
		// what UE4SS does with those bytes next: decode them as UTF-8 (to_wstring's codecvt_utf8_utf16), which throws -
		// and loads no mod - on bytes of the ANSI code page that are not UTF-8
		const bool utf8_ok = g_crt_mods == "<unset>" ||
			MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, g_crt_mods.data(), int(g_crt_mods.size()), nullptr, 0) > 0;
		g_seen += std::string("|apc=") + (early ? "early" : g_apc_ran ? "late" : "never") + "|crt_utf8=" + (utf8_ok ? "ok" : "bad") +
			"|crt_mods=" + g_crt_mods;
	}
#endif
	return g_seen.c_str();
}

BOOL WINAPI DllMain(HMODULE, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		add("base", L"RESHADE_BASE_PATH_OVERRIDE");
		add("check", L"RESHADE_DISABLE_LOADING_CHECK");
		add("mods", L"UE4SS_MODS_PATHS");
#ifdef FAKE_CRT_GETENV
		// what UE4SS itself reads: std::getenv from the SHARED UCRT (this fake is built /MD, as UE4SS is), whose copy
		// of the environment is not the process's - on a main-thread APC, as UE4SS's DllMain queues its start-up: on
		// Windows it runs after every DllMain, before the exe's own CRT start-up
		g_apc_queued = QueueUserAPC([](ULONG_PTR) {
			const char *v = std::getenv("UE4SS_MODS_PATHS");
			g_crt_mods = v != nullptr ? v : "<unset>";
			g_apc_ran = true;
		}, GetCurrentThread(), 0) != 0;
#endif
		g_seen += GetModuleHandleW(loader_rules::kOurReShadeFile) != nullptr ? "|reshade_loaded=1" : "|reshade_loaded=0";
	}
	return TRUE;
}
