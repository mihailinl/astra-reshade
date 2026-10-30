// tools/proxytest.sh's stand-ins for our ReShade (loader_rules::kOurReShadeFile) (-DFAKE_RESHADE: exports ReShadeVersion, as ReShade does) and
// UE4SS.dll: each records, in its DllMain, the environment the loader gave it and whether ReShade was already loaded
// (the loader's order: ReShade first), for the test exe to print through fake_seen().
#include "../../loader/loader_rules.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>

#ifdef FAKE_RESHADE
extern "C" __declspec(dllexport) const char *ReShadeVersion = "0.0.0-fake";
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

extern "C" __declspec(dllexport) const char *fake_seen()
{
	return g_seen.c_str();
}

BOOL WINAPI DllMain(HMODULE, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		add("base", L"RESHADE_BASE_PATH_OVERRIDE");
		add("check", L"RESHADE_DISABLE_LOADING_CHECK");
		add("mods", L"UE4SS_MODS_PATHS");
		g_seen += GetModuleHandleW(loader_rules::kOurReShadeFile) != nullptr ? "|reshade_loaded=1" : "|reshade_loaded=0";
	}
	return TRUE;
}
