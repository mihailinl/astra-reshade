// The game folder's dwmapi.dll: UE4SS's own generated proxy (RE-UE4SS UE4SS/proxy_generator/main.cpp at
// 3.0.1-1164-g5e627997, MIT - every export forwarded to System32's dwmapi.dll, then UE4SS loaded from DllMain),
// changed in three ways and no other:
//   (a) it loads anything ONLY on Astra's own launch: our argv (`-AstraConfig` / `--ue4ss-path`, which the
//       manifest's [launch].args always passes) or a fresh ${profile}/play-arm.json (loader_rules.h), which the
//       start it arms deletes (a start armed by argv leaves it for the game's own restart without argv). Any other
//       launch - a plain Steam Play - only forwards, so the game runs exactly as it does without mods.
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
// Load order and place are upstream's: from DllMain, on DLL_PROCESS_ATTACH. No hooking, no code patching.
// It imports kernel32 only (no user32: no dialog can be shown); version.dll is loaded from System32 only to read a
// candidate file's version resource.
#include "loader_rules.h"
#include "../src/steam_env.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>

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

	/// Sets a variable for this process, giving back what to put back (`had` false: it was not set).
	void set_env(const wchar_t *name, const std::wstring &value, std::wstring &old, bool &had)
	{
		had = false;
		old = steam_env::env_value(name, had);
		SetEnvironmentVariableW(name, value.c_str());
	}

	void restore_env(const wchar_t *name, const std::wstring &old, bool had)
	{
		SetEnvironmentVariableW(name, had ? old.c_str() : nullptr);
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
		const bool by_argv = !ini_arg.empty() || !ue4ss_arg.empty();
		if (!by_argv)
		{
			// The launcher's play-arm.json arms a start with no argv, and the start it arms CONSUMES it, so a later
			// plain Steam start inside the window is not taken for Astra's (a failed delete is logged; this start
			// stays armed). A start armed by argv leaves it alone: a game may end that start and start itself again
			// WITHOUT our argv - GTA III DE's LibertyCity.exe, given our argv by Steam, exits and the Rockstar
			// launcher starts it again with none (2026-10-30) - and that second start is the one the file is for.
			std::string text;
			const std::wstring arm_path = config_rules::file_in(steam_profile, L"play-arm.json");
			const bool present = !arm_path.empty() && read_small_file(arm_path, loader_rules::kArmMaxBytes, text);
			const loader_rules::Arm arm = present ? loader_rules::parse_arm(text) : loader_rules::Arm();
			const uint64_t now = now_unix_ms();
			const loader_rules::ArmVerdict v = loader_rules::judge_arm(present, arm, steam_env::app_id(), now);
			if (v != loader_rules::ArmVerdict::Armed)
			{
				std::string why = std::string("not armed (no Astra argv; play-arm.json: ") + loader_rules::verdict_name(v);
				if (v == loader_rules::ArmVerdict::Stale || v == loader_rules::ArmVerdict::Future)
					why += ", written " + std::to_string(int64_t(now - arm.started_unix_ms)) + " ms ago";
				log.line(why + "): only forwarding, the game runs without mods");
				return;
			}
			if (!DeleteFileW(arm_path.c_str()))
				log.line(error_text("play-arm.json could not be deleted (this start is armed all the same)", GetLastError()));
		}

		loader_rules::Status st;
		st.armed_by = by_argv ? "argv" : "play-arm";
		st.pid = GetCurrentProcessId();
		st.exe = log.exe;
		const std::wstring status_path = config_rules::file_in(profile, L"astra-loader-status.json");
		const auto finish = [&](const std::string &reason)
		{
			st.reason = reason;
			st.unix_ms = now_unix_ms();
			if (!status_path.empty() && !write_atomic(status_path, loader_rules::status_json(st)))
				log.line(error_text("astra-loader-status.json could not be written", GetLastError()));
		};

		// the player's own ReShade beside the exe: leave it alone, load nothing of ours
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
			log.line("armed by " + st.armed_by + ", but the player's own ReShade is beside the exe (" + st.file + " " + st.version +
				"): nothing of Astra's loaded, the game runs without mods");
			finish("foreign-reshade");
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

		// UE4SS: --ue4ss-path (upstream's own argument; relative to this DLL's folder), else the profile's
		std::wstring ue4ss_dll = ue4ss_arg;
		if (!ue4ss_dll.empty() && !(ue4ss_dll.size() > 1 && (ue4ss_dll[1] == L':' || ue4ss_dll[0] == L'\\' || ue4ss_dll[0] == L'/')))
			ue4ss_dll = dir_of(module_path(self)) + ue4ss_dll;
		if (ue4ss_dll.empty() || !is_file(ue4ss_dll))
			ue4ss_dll = profile + L"ue4ss" + sep_s + L"UE4SS.dll";
		const std::wstring mods = dir_of(ue4ss_dll) + L"Mods";
		std::wstring old_mods;
		bool had_mods = false;
		set_env(L"UE4SS_MODS_PATHS", mods, old_mods, had_mods);
		if (had_mods && !old_mods.empty())
			SetEnvironmentVariableW(L"UE4SS_MODS_PATHS", (old_mods + L";" + mods).c_str());
		const HMODULE ue4ss = LoadLibraryW(ue4ss_dll.c_str());
		if (ue4ss == nullptr)
		{
			st.error = error_text("UE4SS.dll did not load", GetLastError());
			restore_env(L"UE4SS_MODS_PATHS", old_mods, had_mods);
			log.line("armed by " + st.armed_by + ": ReShade loaded; " + st.error + " from " + loader_rules::utf8(ue4ss_dll));
			finish("load-failed");
			return;
		}
		st.ue4ss = true;
		log.line("armed by " + st.armed_by + ": ReShade " + loader_rules::utf8(reshade_dll) + " and UE4SS " + loader_rules::utf8(ue4ss_dll) +
			" loaded (UE4SS_MODS_PATHS " + loader_rules::utf8(mods) + ")");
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
