// Native tests of the game folder's dwmapi.dll decisions (loader/loader_rules.h): when a launch is Astra's, what
// the arm file must say, what counts as the player's own ReShade, and the status file the launcher reads.
// Run: tests/run.sh (any Linux/macOS clang++ or g++). The DLL itself runs under Wine in tools/proxytest.sh.
#include "../loader/loader_rules.h"
#include "../loader/start_rules.h"
#include <cstdio>
#include <string>
#include <vector>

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

static MarkerScan scan_of(const std::string &bytes, size_t chunk)
{
	MarkerScan m;
	for (size_t i = 0; i < bytes.size(); i += chunk)
		m.feed(bytes.data() + i, bytes.size() - i < chunk ? bytes.size() - i : chunk);
	return m;
}

static void test_chain()
{
	const std::string both_ascii = std::string(5000, 'x') + "UE4SS_MODS_PATHS" + std::string(3, '\0') + "ControllingModsTxt" + "yy";
	const std::string both_utf16 = "ab" + MarkerScan::needle(1) + "cd" + MarkerScan::needle(3);
	// any chunk size finds both, a name split across chunks included
	for (size_t chunk : {size_t(1), size_t(2), size_t(7), size_t(17), size_t(4096), size_t(1 << 20)})
	{
		const MarkerScan a = scan_of(both_ascii, chunk), w = scan_of(both_utf16, chunk);
		CHECK(a.mods_paths() && a.controlling());
		CHECK(w.mods_paths() && w.controlling());
	}
	CHECK(MarkerScan::needle(1).size() == 32 && MarkerScan::needle(1)[1] == '\0');
	// one name only, a near miss, nothing
	const MarkerScan only_env = scan_of("....UE4SS_MODS_PATHS....", 5);
	CHECK(only_env.mods_paths() && !only_env.controlling());
	const MarkerScan near = scan_of("UE4SS_MODS_PATH ControllingModsTx", 3);
	CHECK(!near.mods_paths() && !near.controlling());
	CHECK(!scan_of("", 1).mods_paths());

	CHECK(leading_major(L"3.0.1") == 3);
	CHECK(leading_major(L"v2.5.2") == 2);
	CHECK(leading_major(L" 10.1") == 10);
	CHECK(leading_major(L"") == -1);
	CHECK(leading_major(L"beta") == -1);
	CHECK(leading_major(L"123456") == -1);

	const MarkerScan yes = scan_of(both_ascii, 64), env_only = only_env, none = scan_of("x", 1);
	// RE-UE4SS has no version resource (-1): the names decide
	CHECK(judge_chain(true, "", yes, -1, true) == Chain::Chained);
	CHECK(judge_chain(true, "", yes, 3, true) == Chain::Chained);
	CHECK(judge_chain(true, "", yes, 4, true) == Chain::Chained);
	// a version resource below 3 vetoes; the released 3.0.1 (no UE4SS_MODS_PATHS) and the 13 days of 2025-11 that read it
	// without starting enabled.txt mods from it are too old
	CHECK(judge_chain(true, "", yes, 2, true) == Chain::TooOld);
	CHECK(judge_chain(true, "", yes, 0, true) == Chain::TooOld);
	CHECK(judge_chain(true, "", none, 3, true) == Chain::TooOld);
	CHECK(judge_chain(true, "", env_only, -1, true) == Chain::TooOld);
	CHECK(judge_chain(false, "", yes, 3, true) == Chain::Unreadable);
	CHECK(judge_chain(true, "", yes, 3, false) == Chain::NoAstraMods);
	// our own 0.2.x UE4SS beside the exe: never chained, whatever it says
	CHECK(judge_chain(true, kAstraBuildUE4SSSha256, yes, -1, true) == Chain::AstraBuild);
	CHECK(judge_chain(true, std::string(kAstraBuildUE4SSSha256).substr(1) + "0", yes, -1, true) == Chain::Chained);
	CHECK(std::string(chain_name(Chain::AstraBuild)) == "astra-build");
	CHECK(std::string(chain_name(Chain::CrtUnreachable)) == "crt-unreachable");
	CHECK(std::string(chain_name(Chain::None)).empty());
	CHECK(std::string(chain_name(Chain::Chained)) == "chained");
	CHECK(std::string(chain_name(Chain::LoadFailed)) == "load-failed");

	// ours first (UE4SS's first listed folder wins a mod name), a value they had kept whole after it
	CHECK(chain_mods_paths(L"Z:\\p\\ue4ss\\AstraChainMods", false, L"") == L"Z:\\p\\ue4ss\\AstraChainMods");
	CHECK(chain_mods_paths(L"O", true, L"") == L"O");
	CHECK(chain_mods_paths(L"O", true, L"C:\\a;D:\\b") == L"O;C:\\a;D:\\b");
	CHECK(chain_mods_paths(L"O", false, L"stale") == L"O");
}

static std::string sha_of(const std::string &m, size_t chunk)
{
	Sha256 h;
	for (size_t i = 0; i < m.size(); i += chunk)
		h.feed(m.data() + i, m.size() - i < chunk ? m.size() - i : chunk);
	if (m.empty())
		h.feed("", 0);
	return h.hex();
}

static void test_sha256()
{
	// FIPS 180-4 / NIST vectors, at any chunk size
	CHECK(sha_of("", 1) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
	const std::string two_blocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"; // 56 bytes: the padding spills
	for (size_t chunk : {size_t(1), size_t(3), size_t(64), size_t(1000)})
	{
		CHECK(sha_of("abc", chunk) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
		CHECK(sha_of(two_blocks, chunk) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
	}
	CHECK(sha_of(std::string(1000000, 'a'), 4096) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

static std::wstring strip(const std::wstring &v, const std::wstring &prof)
{
	return strip_astra_mods_paths(v, prof, [](const std::wstring &) { return false; });
}

static void test_strip_mods_paths()
{
	// another profile's plain Mods/, recognised by its layout (the loader asks whether AstraChainMods is beside it)
	const auto layout = [](const std::wstring &parent) { return parent == L"Y:\\x\\ue4ss"; };
	CHECK(strip_astra_mods_paths(L"Y:\\x\\ue4ss\\Mods\\;C:\\a\\Mods", L"", layout) == L"C:\\a\\Mods");
	CHECK(strip_astra_mods_paths(L"Mods", L"", layout) == L"Mods");
	const std::wstring prof = L"Z:\\data\\astra\\games\\42\\ue4ss";
	CHECK(strip(L"Z:\\data\\astra\\games\\42\\ue4ss\\AstraChainMods", prof).empty());
	CHECK(strip(L"Z:/data/astra/games/42/ue4ss/Mods", prof).empty());
	CHECK(strip(L"z:\\DATA\\Astra\\games\\42\\UE4SS\\Mods\\", prof).empty());
	// theirs kept, in order, around ours
	CHECK(strip(L"C:\\a;Z:\\data\\astra\\games\\42\\ue4ss\\Mods;D:\\b", prof) == L"C:\\a;D:\\b");
	// another profile's chain folder (a --profile elsewhere) still goes; its plain Mods/ is not recognised as ours
	CHECK(strip(L"Y:\\x\\ue4ss\\AstraChainMods;C:\\a", prof) == L"C:\\a");
	CHECK(strip(L"Y:\\x\\ue4ss\\Mods", prof) == L"Y:\\x\\ue4ss\\Mods");
	// a sibling whose name only starts like the profile's ue4ss folder is theirs
	CHECK(strip(L"Z:\\data\\astra\\games\\42\\ue4ss-theirs\\Mods", prof) == L"Z:\\data\\astra\\games\\42\\ue4ss-theirs\\Mods");
	CHECK(strip(L"C:\\a;;D:\\b", L"") == L"C:\\a;D:\\b");
	CHECK(strip(L"C:\\a", L"") == L"C:\\a");
}

static void test_reads_back()
{
	// ASCII: the same bytes in any code page
	CHECK(ue4ss_reads_back("C:\\Users\\misha\\Mods", L"C:\\Users\\misha\\Mods"));
	// a Cyrillic user name under ACP 1251 (what getenv hands UE4SS): not UTF-8 - UE4SS's to_wstring throws
	CHECK(!ue4ss_reads_back("C:\\Users\\\xCC\xE8\xF8\xE0", L"C:\\Users\\\u041c\u0438\u0448\u0430"));
	// ...the same under ACP 65001: the bytes ARE its UTF-8
	CHECK(ue4ss_reads_back("C:\\Users\\\xD0\x9C\xD0\xB8\xD1\x88\xD0\xB0", L"C:\\Users\\\u041c\u0438\u0448\u0430"));
	// a best-fit or '?' conversion, an empty value, a lone surrogate: never
	CHECK(!ue4ss_reads_back("C:\\??", L"C:\\\u65e5\u672c"));
	CHECK(!ue4ss_reads_back("", L""));
	CHECK(!ue4ss_reads_back("\xEF\xBF\xBD", std::wstring(1, wchar_t(0xDC00))));
	CHECK(split_mods_paths(L"a;;b;") == std::vector<std::wstring>({L"a", L"b"}));
	CHECK(split_mods_paths(L"").empty());
	CHECK(std::string(chain_name(Chain::PathNotAscii)) == "path-not-ascii");
	CHECK(std::string(chain_name(Chain::AstraBuild)) == "astra-build");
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
		"\"reshade\":false,\"ue4ss\":false,\"their_ue4ss\":false,\"ue4ss_source\":\"\",\"their_ue4ss_version\":\"\",\"their_ue4ss_chain\":\"\","
		"\"unix_ms\":1761812345678,\"pid\":42,\"exe\":\"Game-Win64-Shipping.exe\"}\n");
	Status c;
	c.reason = "loaded";
	c.armed_by = "play-arm";
	c.reshade = c.ue4ss = c.their_ue4ss = true;
	c.ue4ss_source = "theirs";
	c.their_ue4ss_version = "3.0.1";
	c.their_ue4ss_chain = "chained";
	const std::string j = status_json(c);
	CHECK(j.find(",\"ue4ss\":true,\"their_ue4ss\":true,\"ue4ss_source\":\"theirs\",\"their_ue4ss_version\":\"3.0.1\",\"their_ue4ss_chain\":\"chained\",") !=
		std::string::npos);
}

// An in-process loader's decision (loader/start_rules.h, the Cyberpunk plugin's): a hand install runs in any start, the
// player's own ReShade keeps Astra out even on her own start, and with no ReShade beside the exe only her start runs her.
static void test_start_rules()
{
	using start_rules::decide;
	using start_rules::Run;
	CHECK(decide(true, true, false) == Run::ByHand);
	CHECK(decide(true, true, true) == Run::ByHand);
	CHECK(decide(true, false, true) == Run::Off);
	CHECK(decide(true, false, false) == Run::Off);
	CHECK(decide(false, false, true) == Run::FromProfile);
	CHECK(decide(false, false, false) == Run::Off);
	CHECK(decide(false, true, false) == Run::Off); // an add-on with no ReShade beside it carries nothing
}

// ReShade's built-in generic depth off while ours runs, back on when ours is gone; nothing else in ReShade.ini moves.
static void test_generic_depth()
{
	const auto off = [](const char *s) { return with_generic_depth(s, false); };
	const auto on = [](const char *s) { return with_generic_depth(s, true); };
	CHECK(off("") == "[ADDON]\r\nDisabledAddons=Generic Depth\r\n"); // the first start: no ReShade.ini yet
	CHECK(on("") == "");
	CHECK(off("[GENERAL]\r\nA=1\r\n") == "[GENERAL]\r\nA=1\r\n[ADDON]\r\nDisabledAddons=Generic Depth\r\n");
	CHECK(off("[GENERAL]\nA=1") == "[GENERAL]\nA=1\n[ADDON]\nDisabledAddons=Generic Depth\n");
	CHECK(off("[ADDON]\nAddonPath=x\n[DEPTH]\nB=2\n") == "[ADDON]\nDisabledAddons=Generic Depth\nAddonPath=x\n[DEPTH]\nB=2\n");
	CHECK(off("[ADDON]") == "[ADDON]\r\nDisabledAddons=Generic Depth\r\n" || off("[ADDON]") == "[ADDON]\nDisabledAddons=Generic Depth\n");
	// the player's own list is kept, ours last; already there: the text as it was
	CHECK(off("[ADDON]\r\nDisabledAddons=Foo,Bar@b.addon64\r\nX=1\r\n") == "[ADDON]\r\nDisabledAddons=Foo,Bar@b.addon64,Generic Depth\r\nX=1\r\n");
	CHECK(off("[ADDON]\nDisabledAddons=\n") == "[ADDON]\nDisabledAddons=Generic Depth\n");
	const char *there = "[ADDON]\nDisabledAddons = Foo, Generic Depth\n";
	CHECK(off(there) == there);
	CHECK(on(there) == "[ADDON]\nDisabledAddons=Foo\n");
	CHECK(on("[ADDON]\nDisabledAddons=Generic Depth") == "[ADDON]\nDisabledAddons=");
	// a name that only holds it is another add-on's: ours, or one with an escaped comma
	CHECK(off("[ADDON]\nDisabledAddons=Astra Generic Depth\n") == "[ADDON]\nDisabledAddons=Astra Generic Depth,Generic Depth\n");
	CHECK(off("[ADDON]\nDisabledAddons=A,,Generic Depth\n") == "[ADDON]\nDisabledAddons=A,,Generic Depth,Generic Depth\n");
	// another section's key of that name is not it; nor is ReShade's reading blind to a BOM
	CHECK(off("[X]\nDisabledAddons=Generic Depth\n") == "[X]\nDisabledAddons=Generic Depth\n[ADDON]\nDisabledAddons=Generic Depth\n");
	CHECK(off("\xEF\xBB\xBF[ADDON]\nDisabledAddons=Generic Depth\n") == "\xEF\xBB\xBF[ADDON]\nDisabledAddons=Generic Depth\n");
	for (const char *s : {"", "[GENERAL]\nA=1\n", "[ADDON]\nDisabledAddons=Foo\n", "[ADDON]\nAddonPath=x\n"})
		CHECK(off(off(s).c_str()) == off(s));
}

int main()
{
	test_has_flag();
	test_parse_arm();
	test_judge_arm();
	test_restart_arm();
	test_is_reshade();
	test_chain();
	test_sha256();
	test_reads_back();
	test_strip_mods_paths();
	test_status_json();
	test_start_rules();
	test_generic_depth();
	std::printf("loader: %d checks, %d failed\n", g_checks, g_failed);
	return g_failed == 0 ? 0 : 1;
}
