// tools/proxytest.sh's game: an exe that imports dwmapi.dll (as every Unreal game does), so the dwmapi.dll beside it
// is loaded before main(). It calls one dwmapi function through the proxy's forward, then says which of the fake
// ReShade / UE4SS.dll (tests/proxy/fake_module.cpp) the proxy loaded and what each saw when it loaded.
#include "../../loader/loader_rules.h"
#include <windows.h>
#include <dwmapi.h>
#include <cstdio>

#pragma comment(lib, "dwmapi.lib")

using SeenFn = const char *(*)();

static void report(const wchar_t *name, const char *label)
{
	const HMODULE m = GetModuleHandleW(name);
	std::printf("%s=%d\n", label, m != nullptr ? 1 : 0);
	if (m != nullptr)
	{
		const auto seen = reinterpret_cast<SeenFn>(reinterpret_cast<void *>(GetProcAddress(m, "fake_seen")));
		std::printf("%s_seen=%s\n", label, seen != nullptr ? seen() : "?");
	}
}

int main()
{
	BOOL on = FALSE;
	const HRESULT hr = DwmIsCompositionEnabled(&on);
	std::printf("dwm_forwarded=%d\n", hr == S_OK || hr == E_NOTIMPL ? 1 : 0);
	std::printf("dwm_hr=0x%08lx\n", static_cast<unsigned long>(hr));
	report(loader_rules::kOurReShadeFile, "reshade");
	report(L"UE4SS.dll", "ue4ss");
	wchar_t v[512] = L"";
	std::printf("after_base_override=%d\n", GetEnvironmentVariableW(L"RESHADE_BASE_PATH_OVERRIDE", v, 512) != 0 ? 1 : 0);
	std::printf("after_loading_check=%d\n", GetEnvironmentVariableW(L"RESHADE_DISABLE_LOADING_CHECK", v, 512) != 0 ? 1 : 0);
	std::printf("done\n");
	std::fflush(stdout);
	return 0;
}
