// tools/proxytest.sh's game: an exe that imports dwmapi.dll (as every Unreal game does), so the dwmapi.dll beside it
// is loaded before main(). It calls one dwmapi function through the proxy's forward, then says which of the fake
// ReShade / UE4SS.dll (tests/proxy/fake_module.cpp) the proxy loaded and what each saw when it loaded.
#include "../../loader/loader_rules.h"
#include <windows.h>
#include <dwmapi.h>
#include <cstdio>
#include <string>

#pragma comment(lib, "dwmapi.lib")

using SeenFn = const char *(*)();

static void report(const wchar_t *name, const char *label)
{
	const HMODULE m = GetModuleHandleW(name);
	std::printf("%s=%d\n", label, m != nullptr ? 1 : 0);
	if (m != nullptr)
	{
		char path[MAX_PATH] = "";
		GetModuleFileNameA(m, path, MAX_PATH);
		std::printf("%s_path=%s\n", label, path);
	}
	if (m != nullptr)
	{
		const auto seen = reinterpret_cast<SeenFn>(reinterpret_cast<void *>(GetProcAddress(m, "fake_seen")));
		std::printf("%s_seen=%s\n", label, seen != nullptr ? seen() : "?");
	}
}

int main()
{
	// through the proxy's forward, and straight from System32's dwmapi.dll: the same answer, and S_OK
	BOOL on = FALSE, on_sys = FALSE;
	const HRESULT hr = DwmIsCompositionEnabled(&on);
	wchar_t sys[MAX_PATH] = L"";
	GetSystemDirectoryW(sys, MAX_PATH);
	const HMODULE real = LoadLibraryW((std::wstring(sys) + L"\\dwmapi.dll").c_str());
	using Fn = HRESULT(WINAPI *)(BOOL *);
	const auto direct = real ? reinterpret_cast<Fn>(reinterpret_cast<void *>(GetProcAddress(real, "DwmIsCompositionEnabled"))) : nullptr;
	const HRESULT hr_sys = direct ? direct(&on_sys) : E_FAIL;
	std::printf("dwm_forwarded=%d\n", hr == S_OK && hr_sys == S_OK && on == on_sys ? 1 : 0);
	std::printf("dwm_hr=0x%08lx sys_hr=0x%08lx\n", static_cast<unsigned long>(hr), static_cast<unsigned long>(hr_sys));
	report(loader_rules::kOurReShadeFile, "reshade");
	report(L"UE4SS.dll", "ue4ss");
	// set or not, whatever its length (a value longer than the buffer still answers its size, never 0)
	std::printf("after_base_override=%d\n", GetEnvironmentVariableW(L"RESHADE_BASE_PATH_OVERRIDE", nullptr, 0) != 0 ? 1 : 0);
	std::printf("after_loading_check=%d\n", GetEnvironmentVariableW(L"RESHADE_DISABLE_LOADING_CHECK", nullptr, 0) != 0 ? 1 : 0);
	std::printf("acp=%u\n", GetACP());
	std::printf("done\n");
	std::fflush(stdout);
	return 0;
}
