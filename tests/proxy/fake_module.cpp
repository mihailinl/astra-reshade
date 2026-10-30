// tools/proxytest.sh's stand-ins for our ReShade (loader_rules::kOurReShadeFile) (-DFAKE_RESHADE: exports ReShadeVersion, as ReShade does) and
// UE4SS.dll: each records, in its DllMain, the environment the loader gave it and whether ReShade was already loaded
// (the loader's order: ReShade first), for the test exe to print through fake_seen().
#include "../../loader/loader_rules.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

#ifdef FAKE_RESHADE
extern "C" __declspec(dllexport) const char *ReShadeVersion = "0.0.0-fake";
#endif

static char g_seen[2048] = "";

static void add(const char *key, const wchar_t *var)
{
	wchar_t v[512] = L"";
	const DWORD n = GetEnvironmentVariableW(var, v, 512);
	char u[1024] = "";
	WideCharToMultiByte(CP_UTF8, 0, v, -1, u, sizeof(u), nullptr, nullptr);
	char part[1200];
	std::snprintf(part, sizeof(part), "%s%s=%s", g_seen[0] ? "|" : "", key, n > 0 && n < 512 ? u : "<unset>");
	strncat(g_seen, part, sizeof(g_seen) - strlen(g_seen) - 1);
}

extern "C" __declspec(dllexport) const char *fake_seen()
{
	return g_seen;
}

BOOL WINAPI DllMain(HMODULE, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		add("base", L"RESHADE_BASE_PATH_OVERRIDE");
		add("check", L"RESHADE_DISABLE_LOADING_CHECK");
		add("mods", L"UE4SS_MODS_PATHS");
		strncat(g_seen, GetModuleHandleW(loader_rules::kOurReShadeFile) != nullptr ? "|reshade_loaded=1" : "|reshade_loaded=0",
			sizeof(g_seen) - strlen(g_seen) - 1);
	}
	return TRUE;
}
