#pragma once
// Astra's own start, as a loader inside the game's process judges it, and our ReShade loaded from the profile - the
// Windows half of every in-process loader: the Cyberpunk RED4ext plugin (runners/redengine/cyberpunk/src/plugin.cpp)
// and The Witcher 3's dsound.dll (runners/redengine/witcher3/src/loader.cpp), whose game folders hold that loader only,
// while ReShade and the add-on stay in Astra's profile (the owner's choice for Cyberpunk, 2026-12-09, and for The
// Witcher 3 the same morning); and the Unreal games' dwmapi.dll (loader/dwmapi_proxy.cpp), which takes the helpers,
// launch(), judge_start() and load_our_reshade() from here and keeps its own UE4SS and chain-mode steps.
//   launch()            this start: the exe, the -AstraConfig taken (steam_env::astra_config_path: a file in one of
//                       Astra's profiles, on a local drive, as a full path) and that profile (astra_config_profile:
//                       the games root and one folder), else the SteamAppId one; under Wine with no games root, one
//                       WARN with the reason to the game's stderr (no profile, so no log)
//   astra_runs(who)     the whole decision, start_rules::decide over the three below, logged and written to the
//                       status file as the Unreal loader writes it
//   judge_start()       -AstraConfig on the command line, or a fresh ${profile}/play-arm.json for this appid, which
//                       the start consumes as loader/dwmapi_proxy.cpp does (deleted; rewritten as a restart-only arm
//                       on a start armed by argv) - loader_rules.h's decisions
//   reshade_beside()    a ReShade beside the exe (loader_rules::kReShadeNames, judged by its version resource), and
//                       whether our add-on sits beside it
//   our_reshade_dll()   ${profile}/reshade/d3d_ReShade64.dll
//   load_our_reshade()  ${profile}/reshade/d3d_ReShade64.dll with its base path set to that folder (ReShade.ini,
//                       ReShade.log and the add-on stay there) and its loading check off, both read in ReShade's
//                       DllMain and put back right after
// One copy for all three, so a check one of them gains is never missing from another (the stage B security review
// found the Unreal loader's own copy without the -AstraConfig check). Kernel32 only (the two proxies call these from
// DllMain, under the loader lock); no dialog, never ends the process.
#include "loader_rules.h"
#include "start_rules.h"
#include "../src/steam_env.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>

namespace start_win
{
	inline std::wstring system_dir()
	{
		wchar_t path[MAX_PATH] = L"";
		const UINT n = GetSystemDirectoryW(path, MAX_PATH);
		return n == 0 || n >= MAX_PATH ? std::wstring(L"C:\\Windows\\System32") : std::wstring(path, n);
	}

	inline uint64_t now_unix_ms()
	{
		FILETIME ft;
		GetSystemTimeAsFileTime(&ft);
		const uint64_t t = (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime; // 100 ns since 1601
		return t < 116444736000000000ull ? 0 : (t - 116444736000000000ull) / 10000;
	}

	inline std::wstring module_path(HMODULE m)
	{
		wchar_t buf[2048];
		const DWORD n = GetModuleFileNameW(m, buf, 2048);
		return n == 0 || n >= 2048 ? std::wstring() : std::wstring(buf, n);
	}

	/// The folder of `path`, with its trailing separator ("" when it has none).
	inline std::wstring dir_of(const std::wstring &path)
	{
		const size_t slash = path.find_last_of(L"\\/");
		return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
	}

	inline std::wstring name_of(const std::wstring &path)
	{
		const size_t slash = path.find_last_of(L"\\/");
		return slash == std::wstring::npos ? path : path.substr(slash + 1);
	}

	inline bool is_file(const std::wstring &path)
	{
		const DWORD a = GetFileAttributesW(path.c_str());
		return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
	}

	inline bool is_dir(const std::wstring &path)
	{
		const DWORD a = GetFileAttributesW(path.c_str());
		return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
	}

	/// Nothing is at `path`, for sure. Any other failure to look (access denied, a share gone for a moment) is not that.
	inline bool absent(const std::wstring &path)
	{
		if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
			return false;
		const DWORD e = GetLastError();
		return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
	}

	/// The whole file when it is at most `limit` bytes; false when it is absent, unreadable or bigger.
	inline bool read_small_file(const std::wstring &path, size_t limit, std::string &out)
	{
		const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (h == INVALID_HANDLE_VALUE)
			return false;
		LARGE_INTEGER size{};
		bool ok = GetFileSizeEx(h, &size) && size.QuadPart >= 0 && uint64_t(size.QuadPart) <= limit;
		if (ok)
		{
			out.resize(size_t(size.QuadPart));
			DWORD got = 0;
			ok = out.empty() || (ReadFile(h, &out[0], DWORD(out.size()), &got, nullptr) && got == out.size());
		}
		CloseHandle(h);
		return ok;
	}

	/// Replaces `path` whole (a temporary file beside it, then a rename): a reader never sees half of it. With `anew` it
	/// only makes a new file, and fails where one is.
	inline bool write_atomic(const std::wstring &path, const std::string &data, bool anew = false)
	{
		const std::wstring tmp = path + L".tmp-" + std::to_wstring(GetCurrentProcessId());
		const HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (h == INVALID_HANDLE_VALUE)
			return false;
		DWORD put = 0;
		const bool ok = WriteFile(h, data.data(), DWORD(data.size()), &put, nullptr) && put == data.size();
		CloseHandle(h);
		if (ok && MoveFileExW(tmp.c_str(), path.c_str(), anew ? 0 : MOVEFILE_REPLACE_EXISTING))
			return true;
		const DWORD e = GetLastError();
		DeleteFileW(tmp.c_str());
		SetLastError(e);
		return false;
	}

	/// ${profile}/astra-loader.log: one line per launch decision and per failure. Appended, started over past
	/// kMaxBytes. Written only into a profile folder that exists (the launcher made it); never creates a folder.
	struct Log
	{
		static constexpr LONGLONG kMaxBytes = 256 * 1024;
		std::wstring path;
		std::string exe;

		/// `text` as one line of the log: its time, the process and the game's exe.
		std::string stamped(const std::string &text) const
		{
			SYSTEMTIME t;
			GetSystemTime(&t);
			char stamp[64];
			std::snprintf(stamp, sizeof(stamp), "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ pid=%lu ", unsigned(t.wYear), unsigned(t.wMonth),
				unsigned(t.wDay), unsigned(t.wHour), unsigned(t.wMinute), unsigned(t.wSecond), unsigned(t.wMilliseconds),
				static_cast<unsigned long>(GetCurrentProcessId()));
			return stamp + exe + ": " + text + "\r\n";
		}

		/// A line for a start with no profile to log into: the game's stderr, which Proton writes to its log
		/// (PROTON_LOG=1: steam-<appid>.log) and Steam to its console. Nothing when the process has none.
		void to_stderr(const std::string &text) const
		{
			const HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
			if (h == nullptr || h == INVALID_HANDLE_VALUE)
				return;
			const std::string all = stamped(text);
			DWORD put = 0;
			WriteFile(h, all.data(), DWORD(all.size()), &put, nullptr);
		}

		void line(const std::string &text) const
		{
			if (path.empty())
				return;
			HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
				FILE_ATTRIBUTE_NORMAL, nullptr);
			if (h == INVALID_HANDLE_VALUE)
				return;
			LARGE_INTEGER size{};
			if (GetFileSizeEx(h, &size) && size.QuadPart > kMaxBytes)
			{
				CloseHandle(h);
				h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
					nullptr);
				if (h == INVALID_HANDLE_VALUE)
					return;
			}
			const std::string all = stamped(text);
			DWORD put = 0;
			WriteFile(h, all.data(), DWORD(all.size()), &put, nullptr);
			CloseHandle(h);
		}
	};

	inline std::string error_text(const char *what, DWORD err)
	{
		return std::string(what) + " (error " + std::to_string(err) + ")";
	}

	struct VersionInfo
	{
		bool ok = false;
		std::wstring product_name, file_description, original_filename, product_version, file_version;
	};

	/// A file's version resource, read with System32's version.dll (loaded by full path: never a version.dll
	/// proxy beside the game's exe), which is let go again.
	inline VersionInfo read_version(const std::wstring &file)
	{
		VersionInfo vi;
		const HMODULE version = LoadLibraryW((system_dir() + L"\\version.dll").c_str());
		if (version == nullptr)
			return vi;
		using SizeFn = DWORD(WINAPI *)(LPCWSTR, LPDWORD);
		using InfoFn = BOOL(WINAPI *)(LPCWSTR, DWORD, DWORD, LPVOID);
		using QueryFn = BOOL(WINAPI *)(LPCVOID, LPCWSTR, LPVOID *, PUINT);
		const auto size_fn = reinterpret_cast<SizeFn>(reinterpret_cast<void *>(GetProcAddress(version, "GetFileVersionInfoSizeW")));
		const auto info_fn = reinterpret_cast<InfoFn>(reinterpret_cast<void *>(GetProcAddress(version, "GetFileVersionInfoW")));
		const auto query_fn = reinterpret_cast<QueryFn>(reinterpret_cast<void *>(GetProcAddress(version, "VerQueryValueW")));
		DWORD handle = 0;
		const DWORD size = size_fn && info_fn && query_fn ? size_fn(file.c_str(), &handle) : 0;
		if (size > 0 && size <= 1024 * 1024)
		{
			std::string block(size, '\0');
			if (info_fn(file.c_str(), 0, size, &block[0]))
			{
				vi.ok = true;
				std::wstring tables[5];
				int n = 0;
				struct Lang
				{
					WORD language, codepage;
				};
				Lang *langs = nullptr;
				UINT bytes = 0;
				if (query_fn(block.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void **>(&langs), &bytes) && langs != nullptr)
				{
					for (UINT i = 0; i < bytes / sizeof(Lang) && n < 4; ++i)
					{
						wchar_t key[32];
						std::swprintf(key, 32, L"%04x%04x", unsigned(langs[i].language), unsigned(langs[i].codepage));
						tables[n++] = key;
					}
				}
				tables[n++] = L"040904b0";
				const auto get = [&](const wchar_t *name) -> std::wstring
				{
					for (int i = 0; i < n; ++i)
					{
						wchar_t *value = nullptr;
						UINT chars = 0;
						const std::wstring key = L"\\StringFileInfo\\" + tables[i] + L"\\" + name;
						if (query_fn(block.data(), key.c_str(), reinterpret_cast<void **>(&value), &chars) && value != nullptr && chars > 0)
							return std::wstring(value, wcsnlen(value, chars));
					}
					return std::wstring();
				};
				vi.product_name = get(L"ProductName");
				vi.file_description = get(L"FileDescription");
				vi.original_filename = get(L"OriginalFilename");
				vi.product_version = get(L"ProductVersion");
				vi.file_version = get(L"FileVersion");
			}
		}
		FreeLibrary(version);
		return vi;
	}

	/// A variable's whole value, however long (`had` false: it is not set).
	inline std::wstring env_full(const wchar_t *name, bool &had)
	{
		had = false;
		const DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
		if (n == 0)
			return std::wstring(); // unset (an empty value reads as unset too: Windows has no empty variables)
		std::wstring v(n, L'\0');
		const DWORD got = GetEnvironmentVariableW(name, &v[0], n);
		if (got == 0 || got >= n)
			return std::wstring();
		v.resize(got);
		had = true;
		return v;
	}

	/// Sets a variable for this process, giving back what to put back (`had` false: it was not set).
	inline void set_env(const wchar_t *name, const std::wstring &value, std::wstring &old, bool &had)
	{
		old = env_full(name, had);
		SetEnvironmentVariableW(name, value.c_str());
	}

	inline void restore_env(const wchar_t *name, const std::wstring &old, bool had)
	{
		SetEnvironmentVariableW(name, had ? old.c_str() : nullptr);
	}

	/// This launch, as the loader sees it at its start.
	struct Launch
	{
		std::wstring exe, exe_dir;
		std::wstring steam_profile; // <astra games root>/<SteamAppId>/ ("" with no appid)
		std::wstring profile;       // -AstraConfig's profile when it exists, else steam_profile
		std::wstring ini_arg;       // -AstraConfig's full path ("" none, or refused)
		bool ini_refused = false;   // an -AstraConfig outside Astra's games root, or not local: as if none was given
		Log log;                    // ${profile}/astra-loader.log
	};

	inline Launch launch()
	{
		Launch l;
		l.exe = module_path(nullptr);
		l.exe_dir = dir_of(l.exe);
		// it picks the folder our ReShade is loaded from: only below Astra's games root, on a local drive, checked
		// before any look-up (steam_env::astra_config_path)
		const std::wstring arg = config_rules::option_value(GetCommandLineW(), L"-AstraConfig");
		// the root's pieces read once, for every look-up of this start (the #6 review)
		const steam_env::RootPieces root = steam_env::root_pieces();
		l.ini_arg = steam_env::astra_config_path(arg, root);
		l.ini_refused = !arg.empty() && l.ini_arg.empty();
		l.steam_profile = steam_env::profile_dir(root);
		// its profile from the games root and the one folder checked, never from the string given
		const std::wstring ini_dir = steam_env::astra_config_profile(l.ini_arg, root);
		l.profile = !ini_dir.empty() && is_dir(ini_dir) ? ini_dir : l.steam_profile;
		l.log.path = config_rules::file_in(l.profile, L"astra-loader.log");
		l.log.exe = loader_rules::utf8(name_of(l.exe));
		// under Wine with no games root there is no profile, so no log: one WARN with the reason where Proton keeps its
		// own, never a silent start without mods (a WINEHOMEDIR off Z:; the #5 review, S3)
		if (!root.no_root_why.empty())
			l.log.to_stderr("WARN Astra's games root not found under Wine, so no profile and no Astra this start: " +
				loader_rules::utf8(root.no_root_why));
		return l;
	}

	struct Start
	{
		bool armed = false;
		std::string by;  // "argv" | "play-arm" ("" not armed)
		std::string why; // not armed: why, for the log
	};

	/// Astra's start: OUR flag (-AstraConfig, which the manifest always passes), or the launcher's play-arm.json in
	/// the SteamAppId profile. A start with no argv that the file arms consumes it (deletes it), so a later plain Steam
	/// start is not taken for Astra's; a start armed by argv rewrites it as a restart-only arm, for the game's own
	/// restart without argv - as loader/dwmapi_proxy.cpp does.
	inline Start judge_start(const Launch &l)
	{
		Start s;
		const bool by_argv = !l.ini_arg.empty();
		const std::wstring arm_path = config_rules::file_in(l.steam_profile, L"play-arm.json");
		const bool arm_present = !arm_path.empty() && is_file(arm_path);
		std::string text;
		// a file over kArmMaxBytes (or unreadable) parses as nothing: malformed, never "no file"
		const loader_rules::Arm arm =
			arm_present && read_small_file(arm_path, loader_rules::kArmMaxBytes, text) ? loader_rules::parse_arm(text) : loader_rules::Arm();
		const uint64_t now = now_unix_ms();
		const loader_rules::ArmVerdict v = loader_rules::judge_arm(arm_present, arm, steam_env::app_id(), now);
		if (!by_argv && v != loader_rules::ArmVerdict::Armed)
		{
			s.why = std::string(l.ini_refused ? "an -AstraConfig outside Astra's games folder, refused" : "no Astra argv") +
				"; play-arm.json: " + loader_rules::verdict_name(v);
			if (v == loader_rules::ArmVerdict::Stale || v == loader_rules::ArmVerdict::Future)
				s.why += ", written " + std::to_string(int64_t(now - arm.started_unix_ms)) + " ms ago";
			return s;
		}
		if (v == loader_rules::ArmVerdict::Armed)
		{
			if (!by_argv)
			{
				if (!DeleteFileW(arm_path.c_str()))
					l.log.line(error_text("play-arm.json could not be deleted (this start is armed all the same)", GetLastError()));
			}
			else if (!write_atomic(arm_path, loader_rules::restart_arm_json(arm.appid, now)))
			{
				const DWORD e = GetLastError();
				const bool gone = DeleteFileW(arm_path.c_str()) != FALSE;
				l.log.line(error_text("play-arm.json could not be rewritten as a restart-only arm", e) + (gone ? "; deleted instead" : "; nor deleted"));
			}
		}
		s.armed = true;
		s.by = by_argv ? "argv" : "play-arm";
		return s;
	}

	struct BesideExe
	{
		bool reshade = false; // a ReShade beside the exe
		bool addon = false;   // ...with our add-on beside it (installed by hand, or a 0.2.x leftover)
		std::string file, version;
	};

	/// A ReShade beside the exe, by the names a ReShade goes by, judged by its version resource.
	inline BesideExe reshade_beside(const std::wstring &exe_dir)
	{
		BesideExe b;
		for (const wchar_t *name : loader_rules::kReShadeNames)
		{
			const std::wstring path = exe_dir + name;
			if (!is_file(path))
				continue;
			const VersionInfo vi = read_version(path);
			if (!vi.ok || !loader_rules::is_reshade(vi.product_name, vi.file_description, vi.original_filename))
				continue;
			b.reshade = true;
			b.addon = is_file(exe_dir + L"astra.addon64");
			b.file = loader_rules::utf8(name);
			b.version = loader_rules::utf8(!vi.product_version.empty() ? vi.product_version : vi.file_version);
			return b;
		}
		return b;
	}

	/// ${profile}/reshade/d3d_ReShade64.dll, in the profile's own separator ("" without a profile).
	inline std::wstring our_reshade_dll(const std::wstring &profile)
	{
		return profile.empty() ? std::wstring() : profile + L"reshade" + std::wstring(1, profile.back()) + loader_rules::kOurReShadeFile;
	}

	/// One generic depth, not two, before ReShade reads its config: with our build of it beside our ReShade
	/// (loader_rules::kGenericDepthFile) the built-in one is turned off in the profile's ReShade.ini, without it turned
	/// back on - she needs one of them to be hidden by what stands in front of her. The file holds the player's own
	/// settings: one that could not be looked at is left alone, and a new one never replaces another. "" or what went
	/// wrong.
	inline std::string settle_generic_depth(const std::wstring &profile)
	{
		const std::wstring dir = profile + L"reshade" + std::wstring(1, profile.back()), path = dir + L"ReShade.ini";
		std::string ini;
		const bool anew = absent(path);
		if (!anew && !read_small_file(path, loader_rules::kReShadeIniMaxBytes, ini))
			return "ReShade.ini could not be read: which generic depth runs is left as it is";
		const std::wstring own = dir + loader_rules::kGenericDepthFile;
		const bool ours = is_file(own);
		if (!ours && !absent(own))
			return "our generic depth could not be looked at: which one runs is left as it is";
		const std::string settled = loader_rules::with_generic_depth(ini, !ours);
		if (settled == ini || write_atomic(path, settled, anew))
			return "";
		return error_text("ReShade.ini could not be written: which generic depth runs is left as it is", GetLastError());
	}

	/// Our ReShade from ${profile}/reshade/ (nullptr and `err` when it did not load), with its base path set to that
	/// folder and its loading check off for its DllMain only. Every loader loads it here, the Unreal proxy too.
	/// `note`: what to say in the log of its generic depth ("": nothing).
	inline HMODULE load_our_reshade(const std::wstring &profile, DWORD &err, std::string &note)
	{
		err = 0;
		if (profile.empty())
			return nullptr;
		const std::wstring reshade_dir = profile + L"reshade";
		const std::wstring reshade_dll = our_reshade_dll(profile);
		note = is_file(reshade_dll) ? settle_generic_depth(profile) : std::string();
		std::wstring old_base, old_check;
		bool had_base = false, had_check = false;
		set_env(L"RESHADE_BASE_PATH_OVERRIDE", reshade_dir, old_base, had_base);
		set_env(L"RESHADE_DISABLE_LOADING_CHECK", L"1", old_check, had_check);
		const HMODULE reshade = LoadLibraryW(reshade_dll.c_str());
		err = reshade == nullptr ? GetLastError() : 0;
		// ReShade read both in its DllMain: put them back, so no child process and no later ReShade sees ours
		restore_env(L"RESHADE_BASE_PATH_OVERRIDE", old_base, had_base);
		restore_env(L"RESHADE_DISABLE_LOADING_CHECK", old_check, had_check);
		return reshade;
	}

	/// ${profile}/astra-loader-status.json for an armed start (loader_rules::status_json; nothing without a profile).
	inline void write_status(const Launch &l, loader_rules::Status st, const std::string &reason)
	{
		const std::wstring path = config_rules::file_in(l.profile, L"astra-loader-status.json");
		st.reason = reason;
		st.unix_ms = now_unix_ms();
		st.pid = GetCurrentProcessId();
		st.exe = l.log.exe;
		if (!path.empty() && !write_atomic(path, loader_rules::status_json(st)))
			l.log.line(error_text("astra-loader-status.json could not be written", GetLastError()));
	}

	/// Takes ${profile}/astra-loader-status.json away (a start that writes none must not leave an older one standing).
	inline void drop_status(const Launch &l)
	{
		const std::wstring path = config_rules::file_in(l.profile, L"astra-loader-status.json");
		if (!path.empty() && is_file(path) && !DeleteFileW(path.c_str()))
			l.log.line(error_text("an older astra-loader-status.json could not be deleted", GetLastError()));
	}

	/// Whether Astra runs in this start, and her ReShade loaded from the profile when it is Astra's (start_rules::decide):
	/// the whole decision of a loader that keeps ReShade in the profile. `who` names it in the log's "not armed" line.
	inline bool astra_runs(const char *who)
	{
		const Launch l = launch();
		const BesideExe beside = reshade_beside(l.exe_dir);
		const Start st = judge_start(l);
		loader_rules::Status status;
		status.armed_by = st.by;
		const std::string armed = "armed by " + st.by;
		const std::string there = beside.file + " " + beside.version;
		switch (start_rules::decide(beside.reshade, beside.addon, st.armed))
		{
		case start_rules::Run::ByHand:
			// no status: its reasons are the Unreal loader's (stale-astra would tell the player nothing of Astra's loaded,
			// while here she runs) - and an older one, from a start of another kind, is taken away
			if (st.armed)
				l.log.line(armed + ": a ReShade with astra.addon64 is beside the exe (" + there + ", installed by hand): it carries her, none loaded from the profile");
			drop_status(l);
			return true;
		case start_rules::Run::Off:
			if (!st.armed)
			{
				l.log.line(std::string(who) + ": not armed (" + st.why + "): idle, the game runs without Astra");
				return false;
			}
			l.log.line(armed + ", but the player's own ReShade is beside the exe (" + there + "): nothing of Astra's loaded");
			status.file = beside.file, status.version = beside.version;
			write_status(l, status, "foreign-reshade");
			return false;
		case start_rules::Run::FromProfile:
			break;
		}
		DWORD err = 0;
		std::string note;
		const HMODULE reshade = load_our_reshade(l.profile, err, note);
		if (!note.empty())
			l.log.line(note);
		if (reshade == nullptr)
		{
			status.error = error_text("ReShade did not load", err);
			l.log.line(armed + ": " + status.error + " from the profile's reshade folder; Astra does not run");
			write_status(l, status, "load-failed");
			return false;
		}
		status.reshade = true;
		l.log.line(armed + ": ReShade loaded from the profile");
		write_status(l, status, "loaded");
		return true;
	}
}
