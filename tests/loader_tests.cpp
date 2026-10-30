// Native tests of the game folder's dwmapi.dll decisions (loader/loader_rules.h): when a launch is Astra's, what
// the arm file must say, what counts as the player's own ReShade, and the status file the launcher reads.
// Run: tests/run.sh (any Linux/macOS clang++ or g++). The DLL itself runs under Wine in tools/proxytest.sh.
#include "../loader/loader_rules.h"
#include <cstdio>
#include <string>

static int g_failed = 0, g_checks = 0;
#define CHECK(x)                                                                                                       \
	do                                                                                                                 \
	{                                                                                                                  \
		++g_checks;                                                                                                    \
		if (!(x))                                                                                                      \
		{                                                                                                              \
			++g_failed;                                                                                                \
			std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                                                   \
		}                                                                                                              \
	} while (0)

using namespace loader_rules;

static void test_has_flag()
{
	CHECK(has_flag(L"x.exe --disable-ue4ss", L"--disable-ue4ss"));
	CHECK(has_flag(L"x.exe --disable-ue4ss -windowed", L"--disable-ue4ss"));
	CHECK(has_flag(L"x.exe \"--disable-ue4ss\"", L"--disable-ue4ss"));
	CHECK(has_flag(L"x.exe --DISABLE-UE4SS", L"--disable-ue4ss"));
	CHECK(!has_flag(L"x.exe --disable-ue4ssX", L"--disable-ue4ss"));
	CHECK(!has_flag(L"x.exe C:\\--disable-ue4ss", L"--disable-ue4ss"));
	CHECK(!has_flag(L"x.exe -windowed", L"--disable-ue4ss"));
}

static void test_parse_arm()
{
	const Arm a = parse_arm("{\"schema\":1,\"appid\":1721470,\"started_unix_ms\":1761812345678}");
	CHECK(a.ok && a.appid == 1721470 && a.started_unix_ms == 1761812345678ull);
	// whitespace, a BOM, another key order, other keys of any scalar kind
	const Arm b = parse_arm("\xEF\xBB\xBF {\n \"started_unix_ms\" : 5 ,\"nonce\":\"a\\\"b\",\"x\":null,\"y\":true,\"z\":-1.5e3,\"appid\":7,\"schema\":1 }\n");
	CHECK(b.ok && b.appid == 7 && b.started_unix_ms == 5);
	// not armed: any other schema, a missing key, a malformed value, nesting, junk around it, a repeated key
	CHECK(!parse_arm("{\"schema\":2,\"appid\":7,\"started_unix_ms\":5}").ok);
	CHECK(!parse_arm("{\"appid\":7,\"started_unix_ms\":5}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"started_unix_ms\":5}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":\"7\",\"started_unix_ms\":5}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":-7,\"started_unix_ms\":5}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7.0,\"started_unix_ms\":5}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7,\"started_unix_ms\":5e3}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":0,\"started_unix_ms\":5}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":4294967296,\"started_unix_ms\":5}").ok); // above u32
	CHECK(parse_arm("{\"schema\":1,\"appid\":4294967295,\"started_unix_ms\":5}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7,\"started_unix_ms\":12345678901234567890}").ok); // 20 digits
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7,\"appid\":8,\"started_unix_ms\":5}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7,\"started_unix_ms\":5,\"o\":{}}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7,\"started_unix_ms\":5,\"a\":[1]}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7,\"started_unix_ms\":5} x").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7,\"started_unix_ms\":5,}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7,\"started_unix_ms\":5").ok);
	CHECK(!parse_arm("[{\"schema\":1,\"appid\":7,\"started_unix_ms\":5}]").ok);
	CHECK(!parse_arm("").ok);
	CHECK(!parse_arm("{}").ok);
	CHECK(!parse_arm(std::string("{\"schema\":1,\"appid\":7,\"started_unix_ms\":5,\"pad\":\"") + std::string(kArmMaxBytes, 'x') + "\"}").ok);
	// a key named in a string VALUE is not that key
	CHECK(!parse_arm("{\"note\":\"appid\",\"schema\":1,\"started_unix_ms\":5}").ok);
}

static void test_judge_arm()
{
	const uint64_t now = 1761812345678ull;
	Arm a;
	a.ok = true;
	a.appid = 1721470;
	a.started_unix_ms = now - 1000;
	CHECK(judge_arm(true, a, L"1721470", now) == ArmVerdict::Armed);
	a.started_unix_ms = now;
	CHECK(judge_arm(true, a, L"1721470", now) == ArmVerdict::Armed); // 0 ms ago
	a.started_unix_ms = now - kArmWindowMs;
	CHECK(judge_arm(true, a, L"1721470", now) == ArmVerdict::Armed); // exactly the window
	a.started_unix_ms = now - kArmWindowMs - 1;
	CHECK(judge_arm(true, a, L"1721470", now) == ArmVerdict::Stale);
	CHECK(kArmWindowMs == 15 * 60 * 1000); // the launcher writes it before Steam's own update/dialogs: 15 min
	a.started_unix_ms = now - 16 * 60 * 1000;
	CHECK(judge_arm(true, a, L"1721470", now) == ArmVerdict::Stale); // 16 min: never
	a.started_unix_ms = now - 14 * 60 * 1000;
	CHECK(judge_arm(true, a, L"1721470", now) == ArmVerdict::Armed); // 14 min: still this Play
	a.started_unix_ms = now + 1;
	CHECK(judge_arm(true, a, L"1721470", now) == ArmVerdict::Future);
	a.started_unix_ms = now - 1000;
	CHECK(judge_arm(true, a, L"1546970", now) == ArmVerdict::OtherApp);
	CHECK(judge_arm(true, a, L"", now) == ArmVerdict::NoAppId);
	CHECK(judge_arm(true, a, L"17214700000", now) == ArmVerdict::NoAppId); // more digits than a u32
	CHECK(judge_arm(false, a, L"1721470", now) == ArmVerdict::NoFile);
	Arm bad = a;
	bad.ok = false;
	CHECK(judge_arm(true, bad, L"1721470", now) == ArmVerdict::Malformed);
	CHECK(std::string(verdict_name(ArmVerdict::Stale)) == "stale");
}

static void test_restart_arm()
{
	const uint64_t now = 1761812345678ull;
	CHECK(kRestartWindowMs >= 25000 && kRestartWindowMs < 60000); // over GTA III DE's measured 22.2 s, under a minute
	// what an argv start writes reads back as a restart-only arm of this appid
	const Arm r = parse_arm(restart_arm_json(1546970, now));
	CHECK(r.ok && r.appid == 1546970 && r.started_unix_ms == now && r.restart_window_ms == kRestartWindowMs);
	CHECK(judge_arm(true, r, L"1546970", now + kRestartWindowMs) == ArmVerdict::Armed);
	CHECK(judge_arm(true, r, L"1546970", now + kRestartWindowMs + 1) == ArmVerdict::Stale); // not the launcher's 15 min
	CHECK(judge_arm(true, r, L"1721470", now) == ArmVerdict::OtherApp);
	// a window longer than ours is cut to ours; a shorter one is kept; 0 is malformed
	Arm big = r;
	big.restart_window_ms = kArmWindowMs;
	CHECK(window_of(big) == kRestartWindowMs);
	CHECK(judge_arm(true, big, L"1546970", now + kRestartWindowMs + 1) == ArmVerdict::Stale);
	Arm small = r;
	small.restart_window_ms = 1000;
	CHECK(judge_arm(true, small, L"1546970", now + 1001) == ArmVerdict::Stale);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7,\"started_unix_ms\":5,\"restart_window_ms\":0}").ok);
	CHECK(!parse_arm("{\"schema\":1,\"appid\":7,\"started_unix_ms\":5,\"restart_window_ms\":\"9\"}").ok);
	CHECK(window_of(parse_arm("{\"schema\":1,\"appid\":7,\"started_unix_ms\":5}")) == kArmWindowMs);
}

static void test_is_reshade()
{
	// crosire's ReShade 6.8.0 (ReShade64.dll's own version resource)
	CHECK(is_reshade(L"ReShade", L"crosire's ReShade post-processing injector for 64-bit", L"ReShade64.dll"));
	CHECK(is_reshade(L"", L"", L"reshade64.dll"));
	CHECK(is_reshade(L"RESHADE", L"", L""));
	// Microsoft's own DLLs, DXVK
	CHECK(!is_reshade(L"Microsoft\u00ae Windows\u00ae Operating System", L"DirectX Graphics Infrastructure", L"dxgi.dll"));
	CHECK(!is_reshade(L"DXVK", L"", L"dxgi.dll"));
	CHECK(!is_reshade(L"", L"", L""));
	// every name ReShade's own installer uses, and its injection name
	for (const wchar_t *want : {L"dxgi.dll", L"d3d9.dll", L"d3d10.dll", L"d3d11.dll", L"d3d12.dll", L"opengl32.dll", L"ddraw.dll",
			 L"dinput.dll", L"dinput8.dll", L"ReShade64.dll"})
	{
		bool listed = false;
		for (const wchar_t *n : kReShadeNames)
			listed = listed || std::wstring(n) == want;
		CHECK(listed);
	}
}

static void test_status_json()
{
	CHECK(json_string("a\"b\\c\n\x01") == "\"a\\\"b\\\\c\\u000a\\u0001\"");
	CHECK(utf8(L"\u00e9") == "\xC3\xA9");
	CHECK(utf8(L"ab") == "ab");
	Status s;
	s.reason = "foreign-reshade";
	s.armed_by = "argv";
	s.file = "dxgi.dll";
	s.version = "6.8.0";
	s.unix_ms = 1761812345678ull;
	s.pid = 42;
	s.exe = "Game-Win64-Shipping.exe";
	CHECK(status_json(s) ==
		"{\"schema\":1,\"reason\":\"foreign-reshade\",\"armed_by\":\"argv\",\"file\":\"dxgi.dll\",\"version\":\"6.8.0\",\"error\":\"\","
		"\"reshade\":false,\"ue4ss\":false,\"their_ue4ss\":false,\"unix_ms\":1761812345678,\"pid\":42,\"exe\":\"Game-Win64-Shipping.exe\"}\n");
}

int main()
{
	test_has_flag();
	test_parse_arm();
	test_judge_arm();
	test_restart_arm();
	test_is_reshade();
	test_status_json();
	std::printf("loader: %d checks, %d failed\n", g_checks, g_failed);
	return g_failed == 0 ? 0 : 1;
}
