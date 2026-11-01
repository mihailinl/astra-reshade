// The game folder's dwmapi.dll: UE4SS's own generated proxy (RE-UE4SS UE4SS/proxy_generator/main.cpp at
// 3.0.1-1164-g5e627997, MIT - every export forwarded to System32's dwmapi.dll, then UE4SS loaded from DllMain),
// changed in three ways and no other:
//   (a) it loads anything of Astra's ONLY on Astra's own launch: our flag (`-AstraConfig`, which the manifest's
//       [launch].args always passes) or a fresh ${profile}/play-arm.json (loader_rules.h), which the start it arms
//       deletes (a start armed by argv rewrites it as a restart-only arm, for the game's own restart without argv).
//       Any other launch - a plain Steam Play - only forwards, and loads a UE4SS of the player's OWN beside the exe
//       if there is one, found as upstream's proxy finds it: the game runs exactly as it does without Astra.
//   (b) it never shows a dialog and never ends the process (upstream: a MessageBox + ExitProcess(0) when
//       UE4SS.dll is not found - "Failed to load UE4SS.dll" on every plain Steam launch after an Astra install).
//       What went wrong goes to ${profile}/astra-loader.log, or nowhere when there is no profile.
//   (c) when armed, it first loads ReShade from the profile under a name of its own (loader_rules::kOurReShadeFile,
//       d3d_ReShade64.dll: never a system DLL's name such as dxgi.dll, and "d3d" so ReShade hooks DirectX only),
//       with RESHADE_BASE_PATH_OVERRIDE = the profile's reshade folder and RESHADE_DISABLE_LOADING_CHECK set (both
//       read by ReShade's DllMain, so ReShade.ini and ReShade.log stay in the profile), then UE4SS from
//       the profile with UE4SS_MODS_PATHS = its Mods folder (so AstraUE loads even when a game folder from upstream's
//       CustomGameConfigs becomes UE4SS's working directory). A ReShade of the player's own beside the exe
//       (loader_rules::kReShadeNames, judged by its version resource) means neither is loaded: two ReShades cannot
//       share a process, and the player's is left alone; ${profile}/astra-loader-status.json says so.
//       CHAIN MODE: when the player has a UE4SS of their own beside the exe that can carry AstraUE (a 2025-11-24+
//       RE-UE4SS: loader_rules::judge_chain), THEIRS is loaded instead of ours, with UE4SS_MODS_PATHS = the profile's
//       ue4ss/AstraChainMods (AstraUE alone) before any value they had - their mods and Astra, nothing written into
//       their folder. Any other UE4SS of theirs: ours, as above.
// Load order and place are upstream's: from DllMain, on DLL_PROCESS_ATTACH. No hooking, no code patching.
// It imports kernel32 only (no user32: no dialog can be shown); version.dll is loaded from System32 only to read a
// candidate file's version resource. The player's UE4SS.dll is read through (never written) for chain mode's two names.
#include "loader_rules.h"
#include "../src/steam_env.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

#define ASTRA_EXPORT(index, is_named, name, ordinal)
#include "dwmapi_exports.inc" // ASTRA_EXPORT_COUNT
extern "C"
{
	// read by the generated stubs (dwmapi_stubs.s: f<i> jumps through mProcs[i])
	uintptr_t mProcs[ASTRA_EXPORT_COUNT] = {0};
}

namespace
{
	HMODULE g_original = nullptr;

	/// What a call answers when System32's dwmapi.dll (or one of its exports) is not there: the HRESULT every
	/// dwmapi function returns for "not available" - never a jump to null.
	HRESULT WINAPI dwm_unavailable()
	{
		return E_NOTIMPL;
	}

	std::wstring system_dir()
	{
		wchar_t path[MAX_PATH] = L"";
		const UINT n = GetSystemDirectoryW(path, MAX_PATH);
		return n == 0 || n >= MAX_PATH ? std::wstring(L"C:\\Windows\\System32") : std::wstring(path, n);
	}

	void load_original_dll()
	{
		g_original = LoadLibraryW((system_dir() + L"\\dwmapi.dll").c_str());
	}

	void setup_functions()
	{
#undef ASTRA_EXPORT
#define ASTRA_EXPORT(index, is_named, name, ordinal)                                                                   \
	mProcs[index] = g_original == nullptr ? 0                                                                          \
		: reinterpret_cast<uintptr_t>(GetProcAddress(g_original, (is_named) ? (name) : MAKEINTRESOURCEA(ordinal)));
#include "dwmapi_exports.inc"
		for (uintptr_t &p : mProcs)
			if (p == 0)
				p = reinterpret_cast<uintptr_t>(&dwm_unavailable);
	}

	uint64_t now_unix_ms()
	{
		FILETIME ft;
		GetSystemTimeAsFileTime(&ft);
		const uint64_t t = (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime; // 100 ns since 1601
		return t < 116444736000000000ull ? 0 : (t - 116444736000000000ull) / 10000;
	}

	std::wstring module_path(HMODULE m)
	{
		wchar_t buf[2048];
		const DWORD n = GetModuleFileNameW(m, buf, 2048);
		return n == 0 || n >= 2048 ? std::wstring() : std::wstring(buf, n);
	}

	/// The folder of `path`, with its trailing separator ("" when it has none).
	std::wstring dir_of(const std::wstring &path)
	{
		const size_t slash = path.find_last_of(L"\\/");
		return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
	}

	std::wstring name_of(const std::wstring &path)
	{
		const size_t slash = path.find_last_of(L"\\/");
		return slash == std::wstring::npos ? path : path.substr(slash + 1);
	}

	bool is_file(const std::wstring &path)
	{
		const DWORD a = GetFileAttributesW(path.c_str());
		return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
	}

	bool is_dir(const std::wstring &path)
	{
		const DWORD a = GetFileAttributesW(path.c_str());
		return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
	}

	/// The whole file when it is at most `limit` bytes; false when it is absent, unreadable or bigger.
	bool read_small_file(const std::wstring &path, size_t limit, std::string &out)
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

	/// Replaces `path` whole (a temporary file beside it, then a rename): a reader never sees half of it.
	bool write_atomic(const std::wstring &path, const std::string &data)
	{
		const std::wstring tmp = path + L".tmp-" + std::to_wstring(GetCurrentProcessId());
		const HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (h == INVALID_HANDLE_VALUE)
			return false;
		DWORD put = 0;
		const bool ok = WriteFile(h, data.data(), DWORD(data.size()), &put, nullptr) && put == data.size();
		CloseHandle(h);
		if (ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
			return true;
		DeleteFileW(tmp.c_str());
		return false;
	}

	/// ${profile}/astra-loader.log: one line per launch decision and per failure. Appended, started over past
	/// kMaxBytes. Written only into a profile folder that exists (the launcher made it); never creates a folder.
	struct Log
	{
		static constexpr LONGLONG kMaxBytes = 256 * 1024;
		std::wstring path;
		std::string exe;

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
			SYSTEMTIME t;
			GetSystemTime(&t);
			char stamp[64];
			std::snprintf(stamp, sizeof(stamp), "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ pid=%lu ", unsigned(t.wYear), unsigned(t.wMonth),
				unsigned(t.wDay), unsigned(t.wHour), unsigned(t.wMinute), unsigned(t.wSecond), unsigned(t.wMilliseconds),
				static_cast<unsigned long>(GetCurrentProcessId()));
			const std::string all = stamp + exe + ": " + text + "\r\n";
			DWORD put = 0;
			WriteFile(h, all.data(), DWORD(all.size()), &put, nullptr);
			CloseHandle(h);
		}
	};

	std::string error_text(const char *what, DWORD err)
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
	VersionInfo read_version(const std::wstring &file)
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

	/// Feeds the whole of `path` to `scan` and `sha` in 1 MB reads; false when it cannot be opened or read through, or is over
	/// loader_rules::kChainScanMaxBytes. Read-only, shared with every other reader and writer.
	bool scan_file(const std::wstring &path, loader_rules::MarkerScan &scan, loader_rules::Sha256 &sha)
	{
		const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
		if (h == INVALID_HANDLE_VALUE)
			return false;
		LARGE_INTEGER size{};
		bool ok = GetFileSizeEx(h, &size) && size.QuadPart > 0 && uint64_t(size.QuadPart) <= loader_rules::kChainScanMaxBytes;
		if (ok)
		{
			std::vector<char> buf(1 << 20);
			uint64_t left = uint64_t(size.QuadPart);
			while (ok && left > 0)
			{
				DWORD got = 0;
				ok = ReadFile(h, buf.data(), DWORD(buf.size()), &got, nullptr) && got > 0;
				if (ok)
				{
					scan.feed(buf.data(), got);
					sha.feed(buf.data(), got);
					left -= got < left ? got : left;
				}
			}
		}
		CloseHandle(h);
		return ok;
	}

	/// A variable's whole value, however long (`had` false: it is not set).
	std::wstring env_full(const wchar_t *name, bool &had)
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
	void set_env(const wchar_t *name, const std::wstring &value, std::wstring &old, bool &had)
	{
		old = env_full(name, had);
		SetEnvironmentVariableW(name, value.c_str());
	}

	void restore_env(const wchar_t *name, const std::wstring &old, bool had)
	{
		SetEnvironmentVariableW(name, had ? old.c_str() : nullptr);
	}

	/// `w` in the ANSI code page, as getenv hands it out; false when it cannot be held there (a character with no
	/// mapping, or a lone surrogate under ACP 65001). Under ACP 65001 WideCharToMultiByte REFUSES a non-null
	/// lpUsedDefaultChar (ERROR_INVALID_PARAMETER), so there invalid input is caught by WC_ERR_INVALID_CHARS instead.
	bool acp_bytes(const std::wstring &w, std::string &out)
	{
		out.clear();
		if (w.empty())
			return true;
		const bool utf8_acp = GetACP() == CP_UTF8;
		const UINT cp = utf8_acp ? CP_UTF8 : CP_ACP;
		const DWORD flags = utf8_acp ? WC_ERR_INVALID_CHARS : 0;
		const int n = WideCharToMultiByte(cp, flags, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
		if (n <= 0)
			return false;
		out.assign(size_t(n), '\0');
		BOOL lossy = FALSE;
		if (WideCharToMultiByte(cp, flags, w.data(), int(w.size()), &out[0], n, nullptr, utf8_acp ? nullptr : &lossy) != n || lossy)
			return false;
		return true;
	}

	/// ucrtbase.dll's _wputenv_s and getenv: the SHARED UCRT's own copy of the environment, which UE4SS (built /MD)
	/// reads UE4SS_MODS_PATHS from. ucrtbase is loaded from System32 when the game has not loaded one (UE4SS.dll would
	/// load it anyway). False, with `why`, when it cannot be had.
	struct Crt
	{
		int(__cdecl *put)(const wchar_t *, const wchar_t *) = nullptr;
		char *(__cdecl *get)(const char *) = nullptr;
	};
	bool shared_crt(Crt &c, std::string &why)
	{
		HMODULE crt = GetModuleHandleW(L"ucrtbase.dll");
		if (crt == nullptr)
			crt = LoadLibraryW((system_dir() + L"\\ucrtbase.dll").c_str());
		if (crt == nullptr)
		{
			why = error_text("ucrtbase.dll did not load", GetLastError());
			return false;
		}
		c.put = reinterpret_cast<int(__cdecl *)(const wchar_t *, const wchar_t *)>(reinterpret_cast<void *>(GetProcAddress(crt, "_wputenv_s")));
		c.get = reinterpret_cast<char *(__cdecl *)(const char *)>(reinterpret_cast<void *>(GetProcAddress(crt, "getenv")));
		if (c.put == nullptr || c.get == nullptr)
		{
			why = "ucrtbase.dll has no _wputenv_s or getenv";
			return false;
		}
		return true;
	}

	/// Puts `name` = `value` ("" removes it) into the shared UCRT's copy of the environment (_wputenv_s also sets the
	/// process's), then READS IT BACK through that UCRT's getenv. That copy is not the process's environment: under
	/// Proton the builtin ucrtbase takes it when it loads, before this DllMain, so SetEnvironmentVariableW alone never
	/// reached UE4SS (v0.3.0's live checks: no "Environment variable 'UE4SS_MODS_PATHS' present" in any UE4SS.log); on
	/// Windows UE4SS reads it from a main-thread APC its DllMain queues, which runs after every DllMain but BEFORE the
	/// exe's own CRT start-up fills the environment. So this runs before UE4SS.dll is loaded, and the read-back - the
	/// narrow bytes getenv answers, which UE4SS then decodes as UTF-8 (loader_rules::ue4ss_reads_back) - is the only
	/// proof UE4SS will get the value. "" when it reads back as UE4SS needs it, else what failed, in words.
	std::string crt_setenv(const wchar_t *name, const std::wstring &value)
	{
		Crt c;
		std::string why;
		if (!shared_crt(c, why))
			return why;
		const int e = c.put(name, value.c_str());
		if (e != 0)
			return "ucrtbase.dll's _wputenv_s failed (errno " + std::to_string(e) + ")";
		const char *got = c.get(loader_rules::utf8(name).c_str()); // an ASCII name
		if (value.empty())
			return got == nullptr ? std::string() : "ucrtbase.dll's getenv still has a value";
		std::string want;
		if (!acp_bytes(value, want))
			return "the value has characters the ANSI code page cannot hold: getenv cannot give it back";
		if (got == nullptr || want != got)
			return std::string("ucrtbase.dll's getenv reads it back as ") + (got == nullptr ? "unset" : "another value");
		return loader_rules::ue4ss_reads_back(want, value) ? std::string() : "getenv's bytes are not the value's UTF-8, which UE4SS decodes them as";
	}

	/// Puts a variable back in both copies, as it was (`had` false: removed). No read-back: nothing of ours reads it.
	void restore_env_everywhere(const wchar_t *name, const std::wstring &old, bool had)
	{
		SetEnvironmentVariableW(name, had ? old.c_str() : nullptr);
		Crt c;
		std::string why;
		if (shared_crt(c, why))
			c.put(name, had ? old.c_str() : L"");
	}

	/// `entry` as UE4SS can read it back from getenv (loader_rules::ue4ss_reads_back): itself, else its 8.3 short
	/// name (GetShortPathNameW: the folder must exist, and the volume must make 8.3 names). "" when neither is.
	std::wstring readable_entry(const std::wstring &entry)
	{
		std::string narrow;
		if (acp_bytes(entry, narrow) && loader_rules::ue4ss_reads_back(narrow, entry))
			return entry;
		wchar_t buf[2048];
		const DWORD n = GetShortPathNameW(entry.c_str(), buf, 2048);
		if (n == 0 || n >= 2048)
			return std::wstring();
		const std::wstring shortened(buf, n);
		return acp_bytes(shortened, narrow) && loader_rules::ue4ss_reads_back(narrow, shortened) ? shortened : std::wstring();
	}

	bool is_absolute(const std::wstring &p)
	{
		return (p.size() > 1 && p[1] == L':') || (!p.empty() && (p[0] == L'\\' || p[0] == L'/'));
	}

	/// The player's OWN UE4SS, found the way UE4SS's own proxy finds it (proxy_generator's load_ue4ss_dll): their
	/// --ue4ss-path (relative to this DLL's folder), the first line of override.txt beside this DLL (a folder, relative
	/// to it, + UE4SS.dll), <this DLL's folder>/ue4ss/UE4SS.dll, <this DLL's folder>/UE4SS.dll. Upstream's last rung, a
	/// bare LoadLibrary("UE4SS.dll") through the DLL search path, is left out: it is not a UE4SS the player put here.
	/// Every rung that is a file, in that order (upstream tries the next when one does not load). `with_arg` false:
	/// the game folder's rungs only (on Astra's start, whose --ue4ss-path is ours).
	std::vector<std::wstring> their_ue4ss(const std::wstring &dll_dir, const std::wstring &ue4ss_arg, bool with_arg)
	{
		std::vector<std::wstring> found;
		if (with_arg && !ue4ss_arg.empty())
		{
			const std::wstring p = is_absolute(ue4ss_arg) ? ue4ss_arg : dll_dir + ue4ss_arg;
			if (is_file(p))
				found.push_back(p);
		}
		std::string line;
		if (read_small_file(dll_dir + L"override.txt", 64 * 1024, line))
		{
			line = line.substr(0, line.find_first_of("\r\n"));
			if (!line.empty())
			{
				std::wstring w(line.size() + 1, L'\0');
				const int n = MultiByteToWideChar(CP_ACP, 0, line.data(), int(line.size()), &w[0], int(w.size()));
				w.resize(n > 0 ? size_t(n) : 0);
				if (!w.empty())
				{
					std::wstring p = is_absolute(w) ? w : dll_dir + w;
					if (p.back() != L'\\' && p.back() != L'/')
						p += L'\\';
					p += L"UE4SS.dll";
					if (is_file(p))
						found.push_back(p);
				}
			}
		}
		for (const wchar_t *rel : {L"ue4ss\\UE4SS.dll", L"UE4SS.dll"})
			if (is_file(dll_dir + rel))
				found.push_back(dll_dir + rel);
		return found;
	}

	/// The whole decision, from DllMain's DLL_PROCESS_ATTACH (as upstream loads UE4SS from there).
	void attach(HMODULE self)
	{
		load_original_dll();
		const DWORD original_error = g_original == nullptr ? GetLastError() : 0;
		setup_functions();

		const std::wstring cmd = GetCommandLineW();
		const std::wstring exe = module_path(nullptr);
		const std::wstring exe_dir = dir_of(exe);
		const std::wstring dll_dir = dir_of(module_path(self));
		const std::wstring ini_arg = config_rules::option_value(cmd, L"-AstraConfig");
		const std::wstring ue4ss_arg = config_rules::option_value(cmd, L"--ue4ss-path");
		const std::wstring steam_profile = steam_env::profile_dir();
		// the profile: -AstraConfig's folder (the launcher's own ini lives there), else the one SteamAppId names
		const std::wstring ini_dir = dir_of(ini_arg);
		const std::wstring profile = !ini_dir.empty() && is_dir(ini_dir) ? ini_dir : steam_profile;

		Log log;
		log.path = config_rules::file_in(profile, L"astra-loader.log");
		log.exe = loader_rules::utf8(name_of(exe));
		if (g_original == nullptr)
			log.line(error_text("System32's dwmapi.dll did not load: every call answers E_NOTIMPL", original_error));

		if (loader_rules::has_flag(cmd, L"--disable-ue4ss"))
		{
			log.line("--disable-ue4ss on the command line: nothing loaded");
			return;
		}

		// Astra's start: OUR flag (-AstraConfig, which the manifest always passes - never --ue4ss-path, which a player
		// may use for their own UE4SS), or the launcher's play-arm.json. A start with no argv that the file arms
		// consumes it (deletes it), so a later plain Steam start is not taken for Astra's. A start armed by argv
		// consumes it too, rewriting it as a restart-only arm (kRestartWindowMs): a game may end that start and
		// start itself again WITHOUT our argv - GTA III DE's LibertyCity.exe, given our argv by Steam, exits and the
		// Rockstar launcher starts it again with none ~20 s later (2026-10-30) - and that restart must be armed too.
		const bool by_argv = !ini_arg.empty();
		const std::wstring arm_path = config_rules::file_in(steam_profile, L"play-arm.json");
		const bool arm_present = !arm_path.empty() && is_file(arm_path);
		std::string text;
		// a file over kArmMaxBytes (or unreadable) parses as nothing: malformed, never "no file"
		const loader_rules::Arm arm =
			arm_present && read_small_file(arm_path, loader_rules::kArmMaxBytes, text) ? loader_rules::parse_arm(text) : loader_rules::Arm();
		const uint64_t now = now_unix_ms();
		const loader_rules::ArmVerdict v = loader_rules::judge_arm(arm_present, arm, steam_env::app_id(), now);
		if (!by_argv && v != loader_rules::ArmVerdict::Armed)
		{
			std::string why = std::string("not armed (no Astra argv; play-arm.json: ") + loader_rules::verdict_name(v);
			if (v == loader_rules::ArmVerdict::Stale || v == loader_rules::ArmVerdict::Future)
				why += ", written " + std::to_string(int64_t(now - arm.started_unix_ms)) + " ms ago";
			// the player's own UE4SS beside the exe, if any, loads as their own proxy would load it: silently
			const std::vector<std::wstring> theirs = their_ue4ss(dll_dir, ue4ss_arg, true);
			if (theirs.empty())
			{
				log.line(why + "): only forwarding, the game runs without mods");
				return;
			}
			// ...never with Astra's folders in UE4SS_MODS_PATHS: a start that is not Astra's may have inherited them
			// from one that was (the game's own restart, a child it starts) - their UE4SS must not run AstraUE
			bool had_inherited = false;
			const std::wstring inherited = env_full(L"UE4SS_MODS_PATHS", had_inherited);
			if (had_inherited)
			{
				const std::wstring kept =
					loader_rules::strip_astra_mods_paths(inherited, profile.empty() ? std::wstring() : profile + L"ue4ss",
						[](const std::wstring &parent) { return is_dir(parent + L"\\" + loader_rules::kChainModsDir); });
				if (kept != inherited)
				{
					SetEnvironmentVariableW(L"UE4SS_MODS_PATHS", kept.empty() ? nullptr : kept.c_str());
					const std::string crt = crt_setenv(L"UE4SS_MODS_PATHS", kept);
					why += "; Astra's folders taken out of an inherited UE4SS_MODS_PATHS" + (crt.empty() ? std::string() : " (" + crt + ")");
				}
			}
			std::string tried;
			for (const std::wstring &p : theirs)
			{
				if (LoadLibraryW(p.c_str()) != nullptr)
				{
					log.line(why + "): " + tried + "the player's own UE4SS " + loader_rules::utf8(p) + " loaded, as their own proxy would");
					return;
				}
				tried += error_text((loader_rules::utf8(p) + " did not load").c_str(), GetLastError()) + "; ";
			}
			log.line(why + "): " + tried + "no UE4SS of the player's own loaded, only forwarding");
			return;
		}
		if (v == loader_rules::ArmVerdict::Armed)
		{
			if (!by_argv)
			{
				if (!DeleteFileW(arm_path.c_str()))
					log.line(error_text("play-arm.json could not be deleted (this start is armed all the same)", GetLastError()));
			}
			else if (!write_atomic(arm_path, loader_rules::restart_arm_json(arm.appid, now)))
			{
				const DWORD e = GetLastError();
				const bool gone = DeleteFileW(arm_path.c_str()) != FALSE;
				log.line(error_text("play-arm.json could not be rewritten as a restart-only arm", e) +
					(gone ? "; deleted instead" : "; nor deleted"));
			}
		}

		loader_rules::Status st;
		st.armed_by = by_argv ? "argv" : "play-arm";
		st.pid = GetCurrentProcessId();
		st.exe = log.exe;
		// the player's own UE4SS: the game folder's rungs (this start's --ue4ss-path is ours)
		const std::vector<std::wstring> theirs = their_ue4ss(dll_dir, ue4ss_arg, false);
		st.their_ue4ss = !theirs.empty();
		const std::wstring status_path = config_rules::file_in(profile, L"astra-loader-status.json");
		const auto finish = [&](const std::string &reason)
		{
			st.reason = reason;
			st.unix_ms = now_unix_ms();
			if (!status_path.empty() && !write_atomic(status_path, loader_rules::status_json(st)))
				log.line(error_text("astra-loader-status.json could not be written", GetLastError()));
		};

		// a ReShade beside the exe: the player's own (leave it alone), or our own 0.2.x one (astra.addon64 beside it,
		// a leftover the launcher cleans) - either way two ReShades cannot share a process: load nothing of ours
		for (const wchar_t *name : loader_rules::kReShadeNames)
		{
			const std::wstring path = exe_dir + name;
			if (!is_file(path))
				continue;
			const VersionInfo vi = read_version(path);
			if (!vi.ok || !loader_rules::is_reshade(vi.product_name, vi.file_description, vi.original_filename))
				continue;
			st.file = loader_rules::utf8(name);
			st.version = loader_rules::utf8(!vi.product_version.empty() ? vi.product_version : vi.file_version);
			const bool ours = is_file(exe_dir + L"astra.addon64");
			log.line("armed by " + st.armed_by + ", but " + (ours ? "Astra's own 0.2.x ReShade" : "the player's own ReShade") +
				" is beside the exe (" + st.file + " " + st.version + "): nothing of Astra's loaded, the game runs without mods");
			finish(ours ? "stale-astra" : "foreign-reshade");
			return;
		}

		if (profile.empty())
		{
			// no log, no status: there is nowhere to write them
			return;
		}
		const wchar_t sep = profile.back();
		const std::wstring sep_s(1, sep);

		// ReShade, from the profile, under a name of its own
		const std::wstring reshade_dir = profile + L"reshade";
		const std::wstring reshade_dll = reshade_dir + sep_s + loader_rules::kOurReShadeFile;
		std::wstring old_base, old_check;
		bool had_base = false, had_check = false;
		set_env(L"RESHADE_BASE_PATH_OVERRIDE", reshade_dir, old_base, had_base);
		set_env(L"RESHADE_DISABLE_LOADING_CHECK", L"1", old_check, had_check);
		const HMODULE reshade = LoadLibraryW(reshade_dll.c_str());
		const DWORD reshade_error = reshade == nullptr ? GetLastError() : 0;
		// ReShade read both in its DllMain: put them back, so no child process and no later ReShade sees ours
		restore_env(L"RESHADE_BASE_PATH_OVERRIDE", old_base, had_base);
		restore_env(L"RESHADE_DISABLE_LOADING_CHECK", old_check, had_check);
		if (reshade == nullptr)
		{
			st.error = error_text("ReShade did not load", reshade_error);
			log.line("armed by " + st.armed_by + ": " + st.error + " from " + loader_rules::utf8(reshade_dll) +
				"; UE4SS not loaded either, the game runs without mods");
			finish("load-failed");
			return;
		}
		st.reshade = true;

		// UE4SS. CHAIN MODE first: the player's own, when the first rung their proxy would load can carry AstraUE
		// (loader_rules::judge_chain) - loaded with our AstraUE-only folder listed first in UE4SS_MODS_PATHS, which it
		// reads from a main-thread APC its DllMain queues (run after every DllMain, this one included), through the
		// shared UCRT (crt_setenv: set there and read back first), so the variable stays set. Their old value is kept,
		// an entry UE4SS could not decode replaced by its 8.3 name
		const std::wstring ue4ss_dll = profile + L"ue4ss" + sep_s + L"UE4SS.dll";
		std::wstring old_mods;
		bool had_mods = false;
		old_mods = env_full(L"UE4SS_MODS_PATHS", had_mods);
		std::string chain_note;
		if (!theirs.empty())
		{
			const std::wstring &their_dll = theirs.front();
			const std::wstring chain_mods = profile + L"ue4ss" + sep_s + loader_rules::kChainModsDir;
			loader_rules::MarkerScan scan;
			loader_rules::Sha256 sha;
			const bool readable = scan_file(their_dll, scan, sha);
			const VersionInfo vi = read_version(their_dll);
			const std::wstring their_version = !vi.ok ? std::wstring() : !vi.product_version.empty() ? vi.product_version : vi.file_version;
			st.their_ue4ss_version = loader_rules::utf8(their_version);
			loader_rules::Chain chain = loader_rules::judge_chain(readable, readable ? sha.hex() : std::string(), scan,
				loader_rules::leading_major(their_version),
				is_dir(chain_mods + sep_s + L"AstraUE"));
			if (chain == loader_rules::Chain::Chained)
			{
				// every entry as UE4SS can read it back (a non-ASCII path under ACP 1251 makes it load NO mod), else ours
				std::wstring paths;
				std::wstring unreadable;
				std::vector<std::wstring> entries{chain_mods};
				if (had_mods)
					for (const std::wstring &e : loader_rules::split_mods_paths(old_mods))
						entries.push_back(e);
				for (const std::wstring &e : entries)
				{
					const std::wstring r = readable_entry(e);
					if (r.empty())
					{
						unreadable = e;
						break;
					}
					paths += (paths.empty() ? L"" : L";") + r;
				}
				std::string crt;
				if (unreadable.empty())
				{
					SetEnvironmentVariableW(L"UE4SS_MODS_PATHS", paths.c_str());
					crt = crt_setenv(L"UE4SS_MODS_PATHS", paths);
				}
				if (!unreadable.empty())
				{
					// nothing was set: the variable is still the game's
					chain_note = ": UE4SS could not read " + loader_rules::utf8(unreadable) + " back from UE4SS_MODS_PATHS (not ASCII, no 8.3 name)";
					chain = loader_rules::Chain::PathNotAscii;
				}
				else if (!crt.empty())
				{
					chain_note = ": " + crt;
					chain = loader_rules::Chain::CrtUnreachable;
				}
				else if (LoadLibraryW(their_dll.c_str()) != nullptr)
				{
					st.ue4ss = true;
					st.ue4ss_source = "theirs";
					st.their_ue4ss_chain = loader_rules::chain_name(chain);
					log.line("armed by " + st.armed_by + ": ReShade " + loader_rules::utf8(reshade_dll) + " and the player's own UE4SS " +
						loader_rules::utf8(their_dll) + (st.their_ue4ss_version.empty() ? "" : " " + st.their_ue4ss_version) +
						" loaded, their mods and AstraUE (UE4SS_MODS_PATHS " + loader_rules::utf8(paths) + ")");
					finish("loaded");
					return;
				}
				else
				{
					chain_note = error_text(" did not load", GetLastError());
					chain = loader_rules::Chain::LoadFailed;
				}
				if (chain != loader_rules::Chain::PathNotAscii)
					restore_env_everywhere(L"UE4SS_MODS_PATHS", old_mods, had_mods); // ours leaves it as the game had it
			}
			st.their_ue4ss_chain = loader_rules::chain_name(chain);
			chain_note = "; not the player's own UE4SS " + loader_rules::utf8(their_dll) + chain_note + " (" + st.their_ue4ss_chain + ")";
		}

		// ...else ours: the profile's (never a --ue4ss-path), with UE4SS_MODS_PATHS NEVER set - our root Mods/ and every
		// per-game folder's Mods/ carry AstraUE, and a path UE4SS cannot decode (a non-ASCII profile under ACP 1251)
		// would make it load no mod at all (loader_rules::ue4ss_reads_back) - which is also why a value the game
		// already had (the player's, or one inherited) loses every entry UE4SS could not decode, in both copies (an
		// entry with an 8.3 name that decodes is kept by that name)
		if (had_mods)
		{
			std::wstring kept;
			std::string dropped;
			for (const std::wstring &e : loader_rules::split_mods_paths(old_mods))
			{
				const std::wstring r = readable_entry(e);
				if (r.empty())
					dropped += (dropped.empty() ? "" : ", ") + loader_rules::utf8(e);
				else
					kept += (kept.empty() ? L"" : L";") + r;
			}
			if (kept != old_mods)
			{
				SetEnvironmentVariableW(L"UE4SS_MODS_PATHS", kept.empty() ? nullptr : kept.c_str());
				const std::string crt = crt_setenv(L"UE4SS_MODS_PATHS", kept);
				chain_note += "; UE4SS_MODS_PATHS had entries UE4SS could not decode (it would load no mod): " +
					(dropped.empty() ? std::string("kept by their 8.3 names") : "dropped " + dropped) + (crt.empty() ? "" : " (" + crt + ")");
			}
		}
		const HMODULE ue4ss = LoadLibraryW(ue4ss_dll.c_str());
		if (ue4ss == nullptr)
		{
			st.error = error_text("UE4SS.dll did not load", GetLastError());
			log.line("armed by " + st.armed_by + ": ReShade loaded; " + st.error + " from " + loader_rules::utf8(ue4ss_dll) + chain_note);
			finish("load-failed");
			return;
		}
		st.ue4ss = true;
		st.ue4ss_source = "ours";
		log.line("armed by " + st.armed_by + ": ReShade " + loader_rules::utf8(reshade_dll) + " and UE4SS " + loader_rules::utf8(ue4ss_dll) +
			" loaded" + chain_note);
		finish("loaded");
	}
}

BOOL WINAPI DllMain(HMODULE hInstDll, DWORD fdwReason, LPVOID lpvReserved)
{
	(void)lpvReserved;
	if (fdwReason == DLL_PROCESS_ATTACH)
	{
		// nothing thrown leaves DllMain (an escaped C++ exception would end the game through the CRT's terminate)
		try
		{
			attach(hInstDll);
		}
		catch (...)
		{
			for (uintptr_t &p : mProcs)
				if (p == 0)
					p = reinterpret_cast<uintptr_t>(&dwm_unavailable);
		}
	}
	else if (fdwReason == DLL_PROCESS_DETACH && g_original != nullptr)
		FreeLibrary(g_original);
	return TRUE;
}
