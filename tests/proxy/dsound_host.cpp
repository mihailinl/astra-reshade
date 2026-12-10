// tools/w3loadertest.ps1's game: an exe that imports dsound.dll (as The Witcher 3 does: DirectSoundCreate8), so the
// dsound.dll beside it (runners/redengine/witcher3/src/loader.cpp) is loaded before main(). It says where the imported
// function was bound (System32's dsound.dll, through the loader's forwarder), whether the loader's ordinal 11 is that
// same function (the game imports it by ordinal), and which fake ReShade (tests/proxy/fake_module.cpp) was loaded and
// what it saw when it loaded.
#include "../../loader/loader_rules.h"
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>

#pragma comment(lib, "dsound.lib")

using SeenFn = const char *(*)();

static std::wstring module_path(HMODULE m)
{
	wchar_t path[2048] = L"";
	const DWORD n = GetModuleFileNameW(m, path, 2048);
	return std::wstring(path, n);
}

static HMODULE module_of(const void *address)
{
	HMODULE m = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		static_cast<LPCWSTR>(address), &m);
	return m;
}

static bool ends_with_ci(const std::wstring &s, const wchar_t *tail)
{
	const size_t n = std::wcslen(tail);
	return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, tail) == 0;
}

/// What a call to an imported function reaches: &f is the exe's own thunk (`jmp [rip+rel32]`, the import table's slot;
/// an incremental-link `jmp rel32` before it), so the slot's value is where the import was bound.
static const void *bound_target(const void *thunk)
{
	const unsigned char *p = static_cast<const unsigned char *>(thunk);
	for (int hops = 0; hops < 4; ++hops)
	{
		if (p[0] == 0xE9)
			p = p + 5 + *reinterpret_cast<const int32_t *>(p + 1);
		else if (p[0] == 0xFF && p[1] == 0x25)
			return *reinterpret_cast<void *const *>(p + 6 + *reinterpret_cast<const int32_t *>(p + 2));
		else
			break;
	}
	return p;
}

int main()
{
	// the bound import (the import table's slot), and the module it lies in
	const void *bound = bound_target(reinterpret_cast<const void *>(&DirectSoundCreate8));
	const HMODULE bound_in = module_of(bound);
	const std::wstring bound_path = module_path(bound_in);
	const std::wstring exe = module_path(nullptr);
	const std::wstring ours_path = exe.substr(0, exe.find_last_of(L"\\/") + 1) + L"dsound.dll";
	const HMODULE ours = GetModuleHandleW(ours_path.c_str());
	std::printf("ours_loaded=%d\n", ours != nullptr ? 1 : 0);
	std::printf("forwarded=%d\n", bound_in != nullptr && bound_in != ours && ends_with_ci(bound_path, L"\\System32\\dsound.dll") ? 1 : 0);
	std::printf("bound_path=%ls\n", bound_path.c_str());
	const void *by_ordinal = ours ? reinterpret_cast<const void *>(GetProcAddress(ours, MAKEINTRESOURCEA(11))) : nullptr;
	std::printf("ordinal11=%d\n", by_ordinal != nullptr && by_ordinal == bound ? 1 : 0);

	const HMODULE rs = GetModuleHandleW(loader_rules::kOurReShadeFile);
	std::printf("reshade=%d\n", rs != nullptr ? 1 : 0);
	if (rs != nullptr)
	{
		const auto seen = reinterpret_cast<SeenFn>(reinterpret_cast<void *>(GetProcAddress(rs, "fake_seen")));
		std::printf("reshade_seen=%s\n", seen != nullptr ? seen() : "?");
	}
	std::printf("after_base_override=%d\n", GetEnvironmentVariableW(L"RESHADE_BASE_PATH_OVERRIDE", nullptr, 0) != 0 ? 1 : 0);
	std::printf("after_loading_check=%d\n", GetEnvironmentVariableW(L"RESHADE_DISABLE_LOADING_CHECK", nullptr, 0) != 0 ? 1 : 0);
	std::printf("done\n");
	std::fflush(stdout);
	return 0;
}
