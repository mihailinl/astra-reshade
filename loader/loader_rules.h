#pragma once
// The portable decisions of the game folder's dwmapi.dll (loader/dwmapi_proxy.cpp), tested natively
// (tests/loader_tests.cpp): no Windows header here.
//   has_flag()          a bare flag on the command line (--disable-ue4ss)
//   parse_arm()         ${profile}/play-arm.json, the launcher's "this Play is Astra's" note
//   judge_arm()         ...and whether it arms THIS launch: same appid, written 0..kArmWindowMs ago (a restart-only
//                       arm: 0..its restart_window_ms, at most kRestartWindowMs). A start with no argv that it arms
//                       deletes it; a start armed by argv rewrites it as a restart-only arm (restart_arm_json)
//   is_reshade()        a version resource that says ReShade (the player's own ReShade beside the exe)
//   json_string()       a JSON string literal, for the status file
//   MarkerScan          the two names in a UE4SS.dll that say it can carry AstraUE beside the player's own mods
//   judge_chain()       ...and whether an Astra start uses the player's OWN UE4SS (chain mode) or ours
//   chain_mods_paths()  UE4SS_MODS_PATHS in chain mode: our AstraUE-only folder first, a value they had kept after it
//   with_generic_depth() the profile's ReShade.ini with ReShade's built-in generic depth off (ours runs) or on
//   status_json()       ${profile}/astra-loader-status.json, the contract the launcher reads
// The arm file's contract (written by the launcher at Play):
//   {"schema":1,"appid":<u32>,"started_unix_ms":<u64>}
// and the restart-only arm this DLL writes in its place on a start armed by argv:
//   {"schema":1,"appid":<u32>,"started_unix_ms":<that start's u64>,"restart_window_ms":<u64>}
// Other keys are allowed and ignored; a nested value, a duplicate key, a missing or malformed one of the three (or a
// restart_window_ms of 0), any other schema, or a file over kArmMaxBytes is MALFORMED and does not arm.
#include "../src/config_rules.h"
#include <cstdint>
#include <string>
#include <vector>

namespace loader_rules
{
	/// How long after the launcher wrote play-arm.json a start is still the one it armed. The launcher writes it just
	/// before it asks Steam to start the game, and Steam may update the game or show a dialog first; a chained
	/// launcher (Poppy Playtime's PlaytimeLauncher starts the real exe itself, without our argv) adds seconds. The
	/// file is CONSUMED by the start it arms (the loader deletes it), so a later plain Steam start inside the window
	/// is not taken for Astra's; the window only bounds a file nobody consumed.
	constexpr uint64_t kArmWindowMs = 900000;

	/// How long after a start armed by argv the game's own restart WITHOUT argv is still Astra's. Measured
	/// 2026-10-30 (GTA III DE under proton-cachyos, headless; the loader's own log lines): LibertyCity.exe given our
	/// argv by Steam exits and the Rockstar launcher starts it again 20.0 s, 20.6 s and 22.2 s later. 45 s is twice
	/// the longest; under a minute, so a plain Steam start after an Astra Play is not taken for Astra's.
	constexpr uint64_t kRestartWindowMs = 45000;

	/// The largest play-arm.json read; a bigger file is malformed.
	constexpr size_t kArmMaxBytes = 4096;

	/// `flag` appears on the command line as a whole word (blank- or quote-delimited), matched ignoring letter case.
	inline bool has_flag(const std::wstring &line, const wchar_t *flag)
	{
		const std::wstring f = flag;
		for (size_t p = 0; p + f.size() <= line.size(); ++p)
		{
			if (p > 0 && !config_rules::blank(line[p - 1]) && line[p - 1] != L'"')
				continue;
			if (!config_rules::starts_with_at(line, p, flag))
				continue;
			const size_t e = p + f.size();
			if (e == line.size() || config_rules::blank(line[e]) || line[e] == L'"')
				return true;
		}
		return false;
	}

	struct Arm
	{
		bool ok = false; // the three keys are there, well-formed, and schema is 1
		uint64_t appid = 0;
		uint64_t started_unix_ms = 0;
		uint64_t restart_window_ms = 0; // 0: the launcher's arm; else a restart-only arm (restart_arm_json)
	};

	namespace detail
	{
		inline void skip_ws(const std::string &s, size_t &i)
		{
			while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n'))
				++i;
		}

		/// A JSON string at s[i] (no escapes needed by our keys; an escape is skipped over, not decoded).
		inline bool read_string(const std::string &s, size_t &i, std::string &out)
		{
			if (i >= s.size() || s[i] != '"')
				return false;
			for (++i; i < s.size(); ++i)
			{
				if (s[i] == '\\')
				{
					if (++i >= s.size())
						return false;
					out.push_back('?');
					continue;
				}
				if (s[i] == '"')
				{
					++i;
					return true;
				}
				if (static_cast<unsigned char>(s[i]) < 0x20)
					return false;
				out.push_back(s[i]);
			}
			return false;
		}

		/// A non-negative integer of at most 19 digits at s[i], NOT followed by a fraction or exponent.
		inline bool read_uint(const std::string &s, size_t &i, uint64_t &out)
		{
			const size_t start = i;
			uint64_t v = 0;
			while (i < s.size() && s[i] >= '0' && s[i] <= '9')
			{
				if (i - start >= 19)
					return false;
				v = v * 10 + uint64_t(s[i] - '0');
				++i;
			}
			if (i == start || (i < s.size() && (s[i] == '.' || s[i] == 'e' || s[i] == 'E')))
				return false;
			out = v;
			return true;
		}

		/// Skips any other scalar value: a string, a number, true/false/null. Objects and arrays are refused.
		inline bool skip_scalar(const std::string &s, size_t &i)
		{
			if (i >= s.size())
				return false;
			if (s[i] == '"')
			{
				std::string ignored;
				return read_string(s, i, ignored);
			}
			for (const char *word : {"true", "false", "null"})
			{
				const std::string w = word;
				if (s.compare(i, w.size(), w) == 0)
				{
					i += w.size();
					return true;
				}
			}
			const size_t start = i;
			while (i < s.size() && (s[i] == '-' || s[i] == '+' || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || (s[i] >= '0' && s[i] <= '9')))
				++i;
			return i > start;
		}
	}

	/// Reads play-arm.json. A UTF-8 BOM is allowed; anything but one flat JSON object is not ok.
	inline Arm parse_arm(const std::string &text)
	{
		Arm a;
		if (text.size() > kArmMaxBytes)
			return a;
		size_t i = 0;
		if (text.compare(0, 3, "\xEF\xBB\xBF") == 0)
			i = 3;
		detail::skip_ws(text, i);
		if (i >= text.size() || text[i] != '{')
			return a;
		++i;
		bool have_schema = false, have_appid = false, have_started = false, have_restart = false;
		uint64_t schema = 0;
		detail::skip_ws(text, i);
		if (i < text.size() && text[i] == '}')
			return a;
		for (;;)
		{
			detail::skip_ws(text, i);
			std::string key;
			if (!detail::read_string(text, i, key))
				return a;
			detail::skip_ws(text, i);
			if (i >= text.size() || text[i] != ':')
				return a;
			++i;
			detail::skip_ws(text, i);
			uint64_t *slot = nullptr;
			bool *seen = nullptr;
			if (key == "schema")
				slot = &schema, seen = &have_schema;
			else if (key == "appid")
				slot = &a.appid, seen = &have_appid;
			else if (key == "started_unix_ms")
				slot = &a.started_unix_ms, seen = &have_started;
			else if (key == "restart_window_ms")
				slot = &a.restart_window_ms, seen = &have_restart;
			if (slot != nullptr)
			{
				if (*seen || !detail::read_uint(text, i, *slot))
					return a;
				*seen = true;
			}
			else if (!detail::skip_scalar(text, i))
				return a;
			detail::skip_ws(text, i);
			if (i < text.size() && text[i] == ',')
			{
				++i;
				continue;
			}
			if (i < text.size() && text[i] == '}')
			{
				++i;
				break;
			}
			return a;
		}
		detail::skip_ws(text, i);
		if (i != text.size())
			return a;
		a.ok = have_schema && have_appid && have_started && schema == 1 && a.appid > 0 && a.appid <= 0xFFFFFFFFull &&
			(!have_restart || a.restart_window_ms > 0);
		return a;
	}

	enum class ArmVerdict
	{
		Armed,
		NoFile,    // no play-arm.json (or no profile to look in)
		Malformed, // parse_arm() said no
		NoAppId,   // this launch has no SteamAppId to compare with
		OtherApp,  // written for another game
		Stale,     // written more than kArmWindowMs ago (a restart-only arm: more than its window)
		Future,    // written "after now": a clock that jumped, or a file not written by the launcher
	};

	inline const char *verdict_name(ArmVerdict v)
	{
		switch (v)
		{
		case ArmVerdict::Armed: return "armed";
		case ArmVerdict::NoFile: return "no-file";
		case ArmVerdict::Malformed: return "malformed";
		case ArmVerdict::NoAppId: return "no-appid";
		case ArmVerdict::OtherApp: return "other-app";
		case ArmVerdict::Stale: return "stale";
		case ArmVerdict::Future: return "future";
		}
		return "?";
	}

	/// How long an arm file arms: the launcher's for kArmWindowMs, a restart-only one for its own window, capped.
	inline uint64_t window_of(const Arm &a)
	{
		if (a.restart_window_ms == 0)
			return kArmWindowMs;
		return a.restart_window_ms < kRestartWindowMs ? a.restart_window_ms : kRestartWindowMs;
	}

	/// Whether an arm file arms this launch: same appid as `steam_app_id` (config_rules::steam_app_id's digits) and
	/// 0 <= now_ms - started_unix_ms <= the window: kArmWindowMs, or for a restart-only arm its restart_window_ms,
	/// never more than kRestartWindowMs.
	inline ArmVerdict judge_arm(bool file_present, const Arm &a, const std::wstring &steam_app_id, uint64_t now_ms)
	{
		if (!file_present)
			return ArmVerdict::NoFile;
		if (!a.ok)
			return ArmVerdict::Malformed;
		if (steam_app_id.empty() || steam_app_id.size() > 10)
			return ArmVerdict::NoAppId;
		uint64_t id = 0;
		for (const wchar_t c : steam_app_id)
		{
			if (c < L'0' || c > L'9')
				return ArmVerdict::NoAppId;
			id = id * 10 + uint64_t(c - L'0');
		}
		if (id != a.appid)
			return ArmVerdict::OtherApp;
		if (a.started_unix_ms > now_ms)
			return ArmVerdict::Future;
		if (now_ms - a.started_unix_ms > window_of(a))
			return ArmVerdict::Stale;
		return ArmVerdict::Armed;
	}

	/// The restart-only arm a start armed by argv writes in the arm file's place, for the game's own restart without
	/// argv: {"schema":1,"appid":N,"started_unix_ms":<now>,"restart_window_ms":kRestartWindowMs}.
	inline std::string restart_arm_json(uint64_t appid, uint64_t now_ms)
	{
		return "{\"schema\":1,\"appid\":" + std::to_string(appid) + ",\"started_unix_ms\":" + std::to_string(now_ms) +
			",\"restart_window_ms\":" + std::to_string(kRestartWindowMs) + "}\n";
	}

	/// The file name our ReShade (ReShade 6.9.1 Addon's ReShade64.dll, unmodified) is placed under in the profile's
	/// reshade/ folder, and loaded by full path. ReShade decides from its OWN file name what to hook
	/// (ReShade/source/dll_main.cpp): a name starting with "d3d" hooks DirectX (System32's d3d9/10/11/12, dxgi) and
	/// NOT OpenGL, and takes its base path from its own folder - what 0.2.x got as dxgi.dll. Under the name
	/// ReShade64.dll it hooks OpenGL too, and under Proton that hook recursed (wglCreateContext ->
	/// wglCreateLayerContext -> wglCreateContext ...) until the game's main thread overflowed its stack (Scarlet Skips,
	/// 2026-10-30, 4 s after start). Not a system DLL's name: nothing else in the process asks for it, so it is no
	/// proxy - the game's own d3d12.dll / dxgi.dll stay System32's.
	constexpr const wchar_t *kOurReShadeFile = L"d3d_ReShade64.dll";

	/// Our build of ReShade's generic depth add-on, beside our ReShade (generic-depth/README.md), and the name of the one
	/// built into ReShade64.dll, which must not run with it. ReShade compares whole names, so ours ("Astra Generic
	/// Depth") is not turned off by this entry.
	constexpr const wchar_t *kGenericDepthFile = L"generic_depth.addon64";
	constexpr const char *kBuiltInDepth = "Generic Depth";
	/// The largest ReShade.ini edited; a bigger one is left as it is.
	constexpr size_t kReShadeIniMaxBytes = 1024 * 1024;

	/// ReShade.ini's text with the built-in generic depth in `[ADDON] DisabledAddons` (built_in false) or out of it; the
	/// other names there, every other line and the line ends stay. The text itself when nothing has to change. ReShade's
	/// own reading: exact names of sections and keys, blanks round them ignored, a list split at commas (",," is a comma
	/// in a name).
	inline std::string with_generic_depth(const std::string &ini, bool built_in)
	{
		const auto trim = [](std::string s) {
			const char *blank = " \t\r\n";
			const size_t a = s.find_first_not_of(blank);
			return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(blank) - a + 1);
		};
		const std::string eol = ini.find("\r\n") != std::string::npos || ini.empty() ? "\r\n" : "\n";
		size_t after_header = std::string::npos; // where [ADDON]'s first line begins
		std::string section;
		for (size_t at = ini.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0; at < ini.size();)
		{
			const size_t nl = ini.find('\n', at);
			const size_t next = nl == std::string::npos ? ini.size() : nl + 1;
			const std::string line = trim(ini.substr(at, next - at));
			const size_t eq = line.find('=');
			if (!line.empty() && line[0] == '[')
			{
				section = trim(line.substr(1, line.find(']') == std::string::npos ? std::string::npos : line.find(']') - 1));
				if (section == "ADDON" && after_header == std::string::npos)
					after_header = next;
			}
			else if (section == "ADDON" && eq != std::string::npos && trim(line.substr(0, eq)) == "DisabledAddons")
			{
				const std::string list = line.substr(eq + 1);
				std::vector<std::string> names(1);
				for (size_t i = 0; i < list.size(); ++i)
					if (list[i] != ',')
						names.back() += list[i];
					else if (i + 1 < list.size() && list[i + 1] == ',')
						names.back() += ",,", ++i;
					else
						names.emplace_back();
				std::string kept;
				bool there = false;
				for (const std::string &raw : names)
				{
					const std::string name = trim(raw);
					there = there || name == kBuiltInDepth;
					if (!name.empty() && name != kBuiltInDepth)
						kept += (kept.empty() ? "" : ",") + name;
				}
				if (there != built_in)
					return ini;
				if (!built_in)
					kept += (kept.empty() ? "" : ",") + std::string(kBuiltInDepth);
				return ini.substr(0, at) + "DisabledAddons=" + kept + (nl == std::string::npos ? "" : eol) + ini.substr(next);
			}
			at = next;
		}
		if (built_in)
			return ini;
		const std::string entry = std::string("DisabledAddons=") + kBuiltInDepth + eol;
		if (after_header == std::string::npos)
			return ini + (ini.empty() || ini.back() == '\n' ? "" : eol) + "[ADDON]" + eol + entry;
		return ini.substr(0, after_header) + (ini[after_header - 1] == '\n' ? "" : eol) + entry + ini.substr(after_header);
	}

	/// A file name beside the game's exe that a ReShade of the player's own may be installed as (ReShade's own
	/// installer offers these; ReShade64.dll is its injection name). Checked by version resource, never by name alone.
	constexpr const wchar_t *kReShadeNames[] = {L"dxgi.dll", L"d3d9.dll", L"d3d10.dll", L"d3d11.dll", L"d3d12.dll", L"opengl32.dll",
		L"ddraw.dll", L"dinput.dll", L"dinput8.dll", L"ReShade64.dll"};

	inline bool contains_ci(const std::wstring &hay, const wchar_t *needle)
	{
		for (size_t p = 0; p < hay.size(); ++p)
			if (config_rules::starts_with_at(hay, p, needle))
				return true;
		return false;
	}

	/// A version resource that says ReShade: its ProductName, FileDescription or OriginalFilename names it (crosire's
	/// own builds: ProductName "ReShade", OriginalFilename "ReShade64.dll").
	inline bool is_reshade(const std::wstring &product_name, const std::wstring &file_description, const std::wstring &original_filename)
	{
		return contains_ci(product_name, L"reshade") || contains_ci(file_description, L"reshade") || contains_ci(original_filename, L"reshade");
	}

	/// CHAIN MODE: on Astra's start, a UE4SS of the player's own beside the exe (the first rung their own proxy would
	/// load: dwmapi_proxy.cpp's their_ue4ss) is loaded INSTEAD of ours when it can carry AstraUE, with
	/// UE4SS_MODS_PATHS = <profile>/ue4ss/<kChainModsDir>[;<a value they had>]. Their mods run as they always do, plus
	/// AstraUE, plus our ReShade and add-on; nothing is written into their folder. UE4SS's root is then THEIR ue4ss/
	/// (the folder of their UE4SS.dll), so THEIR UE4SS-settings.ini, their per-game folder (a folder named as the
	/// game's install folder) and their UE4SS_Signatures apply; ours (the profile's ue4ss/, the GTA III package's
	/// signatures included) do not.
	///
	/// What "can carry AstraUE" means (RE-UE4SS's UE4SSProgram.cpp, checked at 3.0.1-1164-g5e627997 and -1195-g1ceefac8):
	///   - it reads UE4SS_MODS_PATHS at setup (std::getenv, in the UE4SSProgram constructor, run from a main-thread APC
	///     its DllMain queues - after every DllMain, and on Windows before the exe's own CRT start-up): added 2025-11-11
	///     (bbc39625), so the RELEASED 3.0.0 / 3.0.1 (2024-02) and every 2.x do not. getenv is the SHARED UCRT's, whose
	///     copy of the environment is not the process's (under Proton it predates our DllMain): the loader sets the
	///     variable there too and READS IT BACK through that getenv before loading their UE4SS (dwmapi_proxy.cpp's
	///     crt_setenv); a value it cannot read back is not chained (CrtUnreachable). UE4SS turns getenv's bytes into
	///     wide text as UTF-8 (String.hpp's to_wstring: codecvt_utf8_utf16) though they are in the ANSI code page: a
	///     path that is not ASCII (a Cyrillic Windows user name under ACP 1251: C:\Users\Миша\...) THROWS there, and
	///     UE4SSProgram's constructor catches it and returns - NO mod loads at all. So the variable is set only in chain
	///     mode, and only when every entry reads back (ue4ss_reads_back; the loader tries an entry's 8.3 short name);
	///     OURS never sets it (our root Mods/ and every per-game folder's Mods/ carry AstraUE without it);
	///   - it STARTS enabled.txt mods from every mods folder, not only its own Mods/: 2025-11-24 (14c8a4fd, with the
	///     ControllingModsTxt setting of 4373df38 the same day). Between the two it installed AstraUE and never started it.
	/// No RE-UE4SS build has a version resource (2.5.2, 3.0.0, 3.0.1, 3.0.1-1164, 3.0.1-1195 checked 2026-11-01: an
	/// RT_MANIFEST only), so "3.x" cannot be read from one; the file itself says it: both names, in ASCII or UTF-16LE,
	/// somewhere in UE4SS.dll ("UE4SS_MODS_PATHS" is getenv's argument and in its log line, "ControllingModsTxt" the
	/// setting's ini key). A version resource, when a build has one, can only veto: a major below 3 is never chained.
	/// Anything else - an older UE4SS, a file that cannot be read, no AstraUE folder of ours to add, the very UE4SS
	/// build we ship (kAstraBuildUE4SSSha256), a path UE4SS could not read back - loads OURS, with UE4SS_MODS_PATHS
	/// left as the game had it.
	///
	/// The order (UE4SSProgram::setup_mods): the folders of UE4SS_MODS_PATHS come FIRST, in their listed order, and
	/// the UE4SS's own Mods/ LAST; a mod name found twice loads once, from the first folder that has it. So our
	/// AstraUE wins over an AstraUE in their Mods/ (a 0.2.x leftover), and - ours being listed before their value -
	/// over one in a folder they listed too. Our folder holds AstraUE ALONE (with its enabled.txt, which UE4SS starts
	/// from every mods folder), never UE4SS's example mods: a same-named copy of ours would shadow THEIRS
	/// (BPModLoaderMod, Keybinds, ...), and no mods.txt, so none of their mods is switched on or off by ours. AstraUE's
	/// require("UEHelpers") resolves from THEIR Mods/shared/ (UE4SS's require path is its own Mods/ only).
	constexpr const wchar_t *kChainModsDir = L"AstraChainMods";

	/// The UE4SS.dll of ASTRA's build (RE-UE4SS 3.0.1-1164-g5e627997, as our profile carries it, and as Astra's own
	/// 0.2.4-0.2.11 installs put it beside the exe): such a file there is most likely our leftover, and if it is a
	/// player's own upstream 1164 it is the same bytes as ours - either way ours is loaded, never chained.
	constexpr const char *kAstraBuildUE4SSSha256 = "87b494191b7bc9bcfd938f54190c09e9aaa01dc354f6927ba661b0a18bad13ee";

	/// SHA-256 (FIPS 180-4), fed in chunks of any size; hex() once at the end.
	class Sha256
	{
	public:
		void feed(const char *data, size_t n)
		{
			for (size_t i = 0; i < n; ++i)
			{
				block_[used_++] = static_cast<unsigned char>(data[i]);
				if (used_ == 64)
				{
					compress();
					used_ = 0;
				}
			}
			bytes_ += n;
		}
		std::string hex()
		{
			const uint64_t bits = bytes_ * 8;
			const char pad = char(0x80);
			feed(&pad, 1);
			const char zero = 0;
			while (used_ != 56)
				feed(&zero, 1);
			for (int i = 7; i >= 0; --i)
			{
				const char b = char((bits >> (8 * i)) & 0xff);
				feed(&b, 1);
			}
			static const char digits[] = "0123456789abcdef";
			std::string out;
			for (const uint32_t w : h_)
				for (int i = 28; i >= 0; i -= 4)
					out.push_back(digits[(w >> i) & 15]);
			return out;
		}

	private:
		static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
		void compress()
		{
			static const uint32_t k[64] = {0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
				0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1,
				0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
				0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354,
				0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585,
				0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee,
				0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
			uint32_t w[64];
			for (int i = 0; i < 16; ++i)
				w[i] = uint32_t(block_[4 * i]) << 24 | uint32_t(block_[4 * i + 1]) << 16 | uint32_t(block_[4 * i + 2]) << 8 | block_[4 * i + 3];
			for (int i = 16; i < 64; ++i)
			{
				const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
				const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
				w[i] = w[i - 16] + s0 + w[i - 7] + s1;
			}
			uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
			for (int i = 0; i < 64; ++i)
			{
				const uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
				const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
				h = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
			}
			h_[0] += a, h_[1] += b, h_[2] += c, h_[3] += d, h_[4] += e, h_[5] += f, h_[6] += g, h_[7] += h;
		}
		uint32_t h_[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
		unsigned char block_[64] = {};
		size_t used_ = 0;
		uint64_t bytes_ = 0;
	};

	/// The largest UE4SS.dll read through for the two names (RE-UE4SS 3.0.1-1195's is 21 MB); a bigger one is unreadable.
	constexpr uint64_t kChainScanMaxBytes = 256ull * 1024 * 1024;

	/// Looks for "UE4SS_MODS_PATHS" and "ControllingModsTxt", each in ASCII or UTF-16LE, in a file fed to it in
	/// chunks of any size (a name split across two chunks is found).
	class MarkerScan
	{
	public:
		void feed(const char *data, size_t n)
		{
			std::string buf = tail_;
			buf.append(data, n);
			for (int i = 0; i < 4; ++i)
				if (!found_[i] && buf.find(needle(i)) != std::string::npos)
					found_[i] = true;
			const size_t keep = longest() - 1;
			tail_ = buf.size() > keep ? buf.substr(buf.size() - keep) : buf;
		}
		bool mods_paths() const { return found_[0] || found_[1]; }
		bool controlling() const { return found_[2] || found_[3]; }

		/// 0/1: UE4SS_MODS_PATHS in ASCII / UTF-16LE; 2/3: ControllingModsTxt.
		static std::string needle(int i)
		{
			const char *name = i < 2 ? "UE4SS_MODS_PATHS" : "ControllingModsTxt";
			std::string s;
			for (const char *c = name; *c != '\0'; ++c)
			{
				s.push_back(*c);
				if (i % 2 == 1)
					s.push_back('\0');
			}
			return s;
		}

	private:
		static size_t longest()
		{
			size_t n = 0;
			for (int i = 0; i < 4; ++i)
				n = needle(i).size() > n ? needle(i).size() : n;
			return n;
		}
		std::string tail_;
		bool found_[4] = {false, false, false, false};
	};

	/// The major number a version string starts with ("3.0.1" -> 3, "v2.5.2" -> 2); -1 when it starts with none.
	inline int leading_major(const std::wstring &v)
	{
		size_t i = 0;
		while (i < v.size() && config_rules::blank(v[i]))
			++i;
		if (i < v.size() && (v[i] == L'v' || v[i] == L'V'))
			++i;
		int major = -1;
		for (; i < v.size() && v[i] >= L'0' && v[i] <= L'9'; ++i)
		{
			major = (major < 0 ? 0 : major) * 10 + int(v[i] - L'0');
			if (major > 9999)
				return -1;
		}
		return major;
	}

	enum class Chain
	{
		None,        // no UE4SS of the player's own (or the start never got to UE4SS)
		Chained,     // theirs loaded, AstraUE added
		TooOld,      // theirs does not read UE4SS_MODS_PATHS or start enabled.txt mods from it, or says it is below 3
		Unreadable,  // theirs could not be read through
		NoAstraMods, // our profile has no <kChainModsDir>/AstraUE (a package from before chain mode)
		LoadFailed,  // theirs was chainable and did not load: ours was loaded instead
		AstraBuild,     // the file is the UE4SS build we ship (kAstraBuildUE4SSSha256): ours is loaded, the same bytes
		PathNotAscii,   // a UE4SS_MODS_PATHS entry UE4SS could not read back (ue4ss_reads_back): theirs would load no mod
		CrtUnreachable, // the shared UCRT's getenv did not read our UE4SS_MODS_PATHS back: theirs would miss AstraUE
	};

	inline const char *chain_name(Chain c)
	{
		switch (c)
		{
		case Chain::None: return "";
		case Chain::Chained: return "chained";
		case Chain::TooOld: return "too-old";
		case Chain::Unreadable: return "unreadable";
		case Chain::NoAstraMods: return "no-astra-mods";
		case Chain::LoadFailed: return "load-failed";
		case Chain::AstraBuild: return "astra-build";
		case Chain::CrtUnreachable: return "crt-unreachable";
		case Chain::PathNotAscii: return "path-not-ascii";
		}
		return "?";
	}

	/// Whether an Astra start loads the player's own UE4SS (Chained: try it) or ours (any other answer). `version_major`:
	/// leading_major() of its version resource's ProductVersion (else FileVersion), -1 when it has none. `sha256`: the
	/// file's digest (lower-case hex). Chained is a verdict to TRY: the loader may still answer CrtUnreachable or
	/// LoadFailed.
	inline Chain judge_chain(bool readable, const std::string &sha256, const MarkerScan &scan, int version_major, bool astra_mods_present)
	{
		if (!readable)
			return Chain::Unreadable;
		if (sha256 == kAstraBuildUE4SSSha256)
			return Chain::AstraBuild;
		if ((version_major >= 0 && version_major < 3) || !scan.mods_paths() || !scan.controlling())
			return Chain::TooOld;
		if (!astra_mods_present)
			return Chain::NoAstraMods;
		return Chain::Chained;
	}

	namespace detail
	{
		/// `p` lower-cased, '/' as '\\', no trailing separators: the form two paths are compared in.
		inline std::wstring path_key(std::wstring p)
		{
			for (wchar_t &c : p)
			{
				if (c == L'/')
					c = L'\\';
				else if (c >= L'A' && c <= L'Z')
					c = wchar_t(c - L'A' + L'a');
			}
			while (!p.empty() && p.back() == L'\\')
				p.pop_back();
			return p;
		}
	}

	/// A UE4SS_MODS_PATHS without the folders Astra put there: every entry inside `profile_ue4ss` (the profile's ue4ss
	/// folder; "" when there is no profile), every one whose last component is kChainModsDir, and every one whose
	/// parent folder `is_astra_ue4ss(parent)` says is an Astra profile's ue4ss/ (the loader: it holds kChainModsDir -
	/// the profile of a start armed with a -AstraConfig elsewhere), compared ignoring case and separator kind. For a
	/// start that is NOT Astra's which inherited our variable from one that was (a game's own restart, a child it
	/// starts): their UE4SS must never run AstraUE. Their own entries are kept, in order.
	template <typename IsAstraUe4ss>
	inline std::wstring strip_astra_mods_paths(const std::wstring &value, const std::wstring &profile_ue4ss, IsAstraUe4ss is_astra_ue4ss)
	{
		const std::wstring root = profile_ue4ss.empty() ? std::wstring() : detail::path_key(profile_ue4ss);
		std::wstring chain = L"\\";
		chain += detail::path_key(kChainModsDir);
		std::wstring out;
		size_t start = 0;
		for (;;)
		{
			const size_t end = value.find(L';', start);
			const std::wstring entry = value.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
			const std::wstring key = detail::path_key(entry);
			std::wstring parent = entry;
			while (!parent.empty() && (parent.back() == L'\\' || parent.back() == L'/'))
				parent.pop_back();
			const size_t cut = parent.find_last_of(L"\\/");
			parent = cut == std::wstring::npos ? std::wstring() : parent.substr(0, cut);
			const bool ours = (!root.empty() && (key == root || key.compare(0, root.size() + 1, root + L"\\") == 0)) ||
				(key.size() >= chain.size() && key.compare(key.size() - chain.size(), chain.size(), chain) == 0) ||
				key == chain.substr(1) || (!parent.empty() && is_astra_ue4ss(parent));
			if (!ours && !entry.empty())
				out += (out.empty() ? L"" : L";") + entry;
			if (end == std::wstring::npos)
				break;
			start = end + 1;
		}
		return out;
	}

	inline std::string utf8(const std::wstring &w); // below, with the status file's text helpers

	/// Whether UE4SS gets `wide` back from getenv's bytes `narrow` (`wide` in the ANSI code page): it decodes them as
	/// UTF-8, so they must be exactly `wide`'s UTF-8 - ASCII under any code page, anything under ACP 65001. A lone
	/// surrogate never does (utf8() turns it into U+FFFD).
	inline bool ue4ss_reads_back(const std::string &narrow, const std::wstring &wide)
	{
		for (size_t i = 0; i < wide.size(); ++i)
		{
			const uint32_t c = uint32_t(wide[i]);
			if (c >= 0xDC00 && c <= 0xDFFF)
				return false;
			if (c >= 0xD800 && c <= 0xDBFF)
			{
				if (sizeof(wchar_t) != 2 || i + 1 >= wide.size() || uint32_t(wide[i + 1]) < 0xDC00 || uint32_t(wide[i + 1]) > 0xDFFF)
					return false;
				++i;
			}
		}
		return !wide.empty() && narrow == utf8(wide);
	}

	/// The entries of a ';'-separated list, empty ones dropped (UE4SS's parse_semicolon_separated_string skips them).
	inline std::vector<std::wstring> split_mods_paths(const std::wstring &value)
	{
		std::vector<std::wstring> out;
		size_t start = 0;
		for (;;)
		{
			const size_t end = value.find(L';', start);
			const std::wstring e = value.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
			if (!e.empty())
				out.push_back(e);
			if (end == std::wstring::npos)
				return out;
			start = end + 1;
		}
	}

	/// UE4SS_MODS_PATHS in chain mode: our AstraUE-only folder FIRST (UE4SS's first listed folder wins a mod name), a
	/// value the game already had kept whole after it (`had` false or empty: ours alone).
	inline std::wstring chain_mods_paths(const std::wstring &ours, bool had, const std::wstring &old)
	{
		return had && !old.empty() ? ours + L";" + old : ours;
	}

	/// UTF-16 to UTF-8 (lone surrogates become U+FFFD), for the status and log files.
	inline std::string utf8(const std::wstring &w)
	{
		std::string out;
		for (size_t i = 0; i < w.size(); ++i)
		{
			uint32_t c = uint32_t(w[i]);
			if (sizeof(wchar_t) == 2 && c >= 0xD800 && c <= 0xDBFF && i + 1 < w.size() && uint32_t(w[i + 1]) >= 0xDC00 && uint32_t(w[i + 1]) <= 0xDFFF)
				c = 0x10000 + ((c - 0xD800) << 10) + (uint32_t(w[++i]) - 0xDC00);
			else if (c >= 0xD800 && c <= 0xDFFF)
				c = 0xFFFD;
			if (c < 0x80)
				out.push_back(char(c));
			else if (c < 0x800)
				out += {char(0xC0 | (c >> 6)), char(0x80 | (c & 0x3F))};
			else if (c < 0x10000)
				out += {char(0xE0 | (c >> 12)), char(0x80 | ((c >> 6) & 0x3F)), char(0x80 | (c & 0x3F))};
			else
				out += {char(0xF0 | (c >> 18)), char(0x80 | ((c >> 12) & 0x3F)), char(0x80 | ((c >> 6) & 0x3F)), char(0x80 | (c & 0x3F))};
		}
		return out;
	}

	/// A JSON string literal of UTF-8 text: quotes, backslashes and control characters escaped.
	inline std::string json_string(const std::string &s)
	{
		static const char hex[] = "0123456789abcdef";
		std::string out = "\"";
		for (const char ch : s)
		{
			const unsigned char c = static_cast<unsigned char>(ch);
			if (c == '"' || c == '\\')
				out += {'\\', char(c)};
			else if (c < 0x20)
				out += {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
			else
				out.push_back(char(c));
		}
		return out + "\"";
	}

	/// What one armed launch did, for ${profile}/astra-loader-status.json.
	struct Status
	{
		std::string reason;  // "loaded" | "foreign-reshade" | "stale-astra" | "load-failed"
		std::string armed_by; // "argv" | "play-arm"
		std::string file;    // foreign-reshade: the file beside the exe (its name only)
		std::string version; // foreign-reshade: its ProductVersion (else FileVersion)
		std::string error;   // load-failed: what failed, in words
		bool reshade = false; // our ReShade is loaded
		bool ue4ss = false;   // UE4SS is loaded
		bool their_ue4ss = false; // a UE4SS of the player's own is beside the exe (loaded or not: ue4ss_source)
		std::string ue4ss_source; // "theirs" (chain mode: theirs + AstraUE) | "ours" | "" (no UE4SS loaded)
		std::string their_ue4ss_version; // its version resource's ProductVersion (else FileVersion); "" when none
		std::string their_ue4ss_chain;   // chain_name(): why theirs was or was not used; "" when there is none
		uint64_t unix_ms = 0;
		uint32_t pid = 0;
		std::string exe;     // the game's exe (its name only)
	};

	/// The status file, one line of JSON: {"schema":1,"reason":...,"armed_by":...,"file":...,"version":...,
	/// "error":...,"reshade":bool,"ue4ss":bool,"their_ue4ss":bool,"ue4ss_source":...,"their_ue4ss_version":...,
	/// "their_ue4ss_chain":...,"unix_ms":N,"pid":N,"exe":...}. Every key is always written. reason "foreign-reshade":
	/// the player's own ReShade is beside the exe; "stale-astra": the ReShade there is our own 0.2.x one
	/// (astra.addon64 beside it) - in both, nothing of ours is loaded. ue4ss_source "theirs": the player's own UE4SS
	/// with their mods AND AstraUE ("with your mods"); "ours": Astra's UE4SS, their mods not loaded ("ours only" -
	/// their_ue4ss true + their_ue4ss_chain says why: too-old, unreadable, no-astra-mods, load-failed, astra-build,
	/// crt-unreachable, path-not-ascii). `reason`'s set never grows here: the 0.4.1 launcher reads it as an enum.
	inline std::string status_json(const Status &s)
	{
		std::string o = "{\"schema\":1";
		o += ",\"reason\":" + json_string(s.reason);
		o += ",\"armed_by\":" + json_string(s.armed_by);
		o += ",\"file\":" + json_string(s.file);
		o += ",\"version\":" + json_string(s.version);
		o += ",\"error\":" + json_string(s.error);
		o += std::string(",\"reshade\":") + (s.reshade ? "true" : "false");
		o += std::string(",\"ue4ss\":") + (s.ue4ss ? "true" : "false");
		o += std::string(",\"their_ue4ss\":") + (s.their_ue4ss ? "true" : "false");
		o += ",\"ue4ss_source\":" + json_string(s.ue4ss_source);
		o += ",\"their_ue4ss_version\":" + json_string(s.their_ue4ss_version);
		o += ",\"their_ue4ss_chain\":" + json_string(s.their_ue4ss_chain);
		o += ",\"unix_ms\":" + std::to_string(s.unix_ms);
		o += ",\"pid\":" + std::to_string(s.pid);
		o += ",\"exe\":" + json_string(s.exe);
		return o + "}\n";
	}
}
