// loader/start_win.h's settle_generic_depth() on real files: the profile's ReShade.ini holds the player's own settings,
// and is written only when it was read whole or is not there at all. Built and run by tools/settingstest.sh (Wine) or
// with cl on Windows: cl /std:c++20 /EHsc /I src tests/settings_tests.cpp
#include "../loader/start_win.h"
#include <cstdio>

static int checks = 0, failed = 0;
static void check(bool ok, const char *what)
{
	++checks;
	if (ok)
		return;
	++failed;
	std::printf("FAIL %s\n", what);
}

int main()
{
	using namespace start_win;
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	const std::wstring profile = std::wstring(temp) + L"astra-settings-test-" + std::to_wstring(GetCurrentProcessId()) + L"\\", dir = profile + L"reshade\\";
	CreateDirectoryW(profile.c_str(), nullptr);
	CreateDirectoryW(dir.c_str(), nullptr);
	const std::wstring ini = dir + L"ReShade.ini", own = dir + loader_rules::kGenericDepthFile;
	const std::string his = "[GENERAL]\r\nPerformanceMode=1\r\n[ADDON]\r\nDisabledAddons=Other\r\n";
	const auto text = [&] { std::string s; return read_small_file(ini, 1 << 20, s) ? s : std::string("<unread>"); };

	check(absent(ini) && absent(profile + L"none\\ReShade.ini"), "a file, or its folder, that is not there is absent");
	check(!absent(dir) && !absent(dir + L"a|b"), "a folder there, or a failure to look, is not absent");

	check(settle_generic_depth(profile).empty() && absent(ini), "no depth of ours and no ReShade.ini: none is made");
	write_atomic(own, "x");
	check(settle_generic_depth(profile).empty() && text() == "[ADDON]\r\nDisabledAddons=Generic Depth\r\n", "ours there and no ReShade.ini: one is made");
	write_atomic(ini, his);
	check(settle_generic_depth(profile).empty() && text() == "[GENERAL]\r\nPerformanceMode=1\r\n[ADDON]\r\nDisabledAddons=Other,Generic Depth\r\n",
		"his settings stay, the built-in depth is added to his list");

	// his file, held by another program: not read, so not written
	write_atomic(ini, his);
	const HANDLE held = CreateFileW(ini.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
	check(held != INVALID_HANDLE_VALUE && !settle_generic_depth(profile).empty(), "a ReShade.ini that cannot be read is said");
	CloseHandle(held);
	check(text() == his, "...and left as it was");

	// one that appeared between the look and the write
	check(!write_atomic(ini, "new", true) && GetLastError() == ERROR_ALREADY_EXISTS && text() == his, "a new file does not replace his");
	WIN32_FIND_DATAW left;
	const HANDLE f = FindFirstFileW((ini + L".tmp-*").c_str(), &left);
	check(f == INVALID_HANDLE_VALUE, "no temporary file is left behind");

	// a folder of that name
	DeleteFileW(ini.c_str());
	CreateDirectoryW(ini.c_str(), nullptr);
	check(!settle_generic_depth(profile).empty() && is_dir(ini), "a folder named ReShade.ini is left alone");

	RemoveDirectoryW(ini.c_str());
	DeleteFileW(own.c_str());
	RemoveDirectoryW(dir.c_str());
	RemoveDirectoryW(profile.c_str());
	std::printf("settings: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
