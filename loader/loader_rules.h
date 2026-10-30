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

	/// The file name our ReShade (ReShade 6.8.0 Addon's ReShade64.dll, unmodified) is placed under in the profile's
	/// reshade/ folder, and loaded by full path. ReShade decides from its OWN file name what to hook
	/// (ReShade/source/dll_main.cpp): a name starting with "d3d" hooks DirectX (System32's d3d9/10/11/12, dxgi) and
	/// NOT OpenGL, and takes its base path from its own folder - what 0.2.x got as dxgi.dll. Under the name
	/// ReShade64.dll it hooks OpenGL too, and under Proton that hook recursed (wglCreateContext ->
	/// wglCreateLayerContext -> wglCreateContext ...) until the game's main thread overflowed its stack (Scarlet Skips,
	/// 2026-10-30, 4 s after start). Not a system DLL's name: nothing else in the process asks for it, so it is no
	/// proxy - the game's own d3d12.dll / dxgi.dll stay System32's.
	constexpr const wchar_t *kOurReShadeFile = L"d3d_ReShade64.dll";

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
		bool their_ue4ss = false; // a UE4SS of the player's own is beside the exe (ours was loaded, not theirs)
		uint64_t unix_ms = 0;
		uint32_t pid = 0;
		std::string exe;     // the game's exe (its name only)
	};

	/// The status file, one line of JSON: {"schema":1,"reason":...,"armed_by":...,"file":...,"version":...,
	/// "error":...,"reshade":bool,"ue4ss":bool,"their_ue4ss":bool,"unix_ms":N,"pid":N,"exe":...}. Every key is always
	/// written. reason "foreign-reshade": the player's own ReShade is beside the exe; "stale-astra": the ReShade there
	/// is our own 0.2.x one (astra.addon64 beside it) - in both, nothing of ours is loaded.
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
		o += ",\"unix_ms\":" + std::to_string(s.unix_ms);
		o += ",\"pid\":" + std::to_string(s.pid);
		o += ",\"exe\":" + json_string(s.exe);
		return o + "}\n";
	}
}
