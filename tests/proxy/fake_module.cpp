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
static HANDLE g_crt_thread = nullptr;
static std::string g_crt_mods;
#endif

extern "C" __declspec(dllexport) const char *fake_seen()
{
#ifdef FAKE_CRT_GETENV
	if (g_crt_thread != nullptr)
	{
		WaitForSingleObject(g_crt_thread, 10000);
		CloseHandle(g_crt_thread);
		g_crt_thread = nullptr;
		g_seen += "|crt_mods=" + g_crt_mods;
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
		// of the environment is not the process's - read on a thread, as UE4SS's setup runs after the loader returns
		g_crt_thread = CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
			const char *v = std::getenv("UE4SS_MODS_PATHS");
			g_crt_mods = v != nullptr ? v : "<unset>";
			return 0;
		}, nullptr, 0, nullptr);
#endif
		g_seen += GetModuleHandleW(loader_rules::kOurReShadeFile) != nullptr ? "|reshade_loaded=1" : "|reshade_loaded=0";
	}
	return TRUE;
}
