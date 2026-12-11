#pragma once
// The game process's environment as Astra reads it, shared by the add-on (src/config.cpp) and the game folder's
// dwmapi.dll (loader/dwmapi_proxy.cpp), so both find the SAME profile for a Steam launch with no argv at all:
//   env_value()            one variable ("" when unset or too long)
//   ntdll_is_wine()        ntdll exports wine_get_version: Wine itself, not a variable that says so
//   app_id()               the Steam appid of this launch (SteamAppId, else SteamGameId)
//   profile_dir()          Astra's profile for this game, <astra games root>/<appid>/ (config_rules::steam_profile_dir)
//   root_pieces()          what the games root is built from: read once per start and handed to every one below
//   local_drive_path()     an -AstraConfig path on a local drive: never a share, nor a mapped network drive
//   games_root()           Astra's games root, <astra games root>/ (config_rules::astra_games_root)
//   astra_config_path()    the -AstraConfig to take: local, a file in one profile once made full ("" refused)
//   astra_config_profile() ...and its profile, spelled as profile_dir() spells it
// Kernel32 only: the loader calls these from its DllMain, under the loader lock.
#include "config_rules.h"
#include <windows.h>
#include <string>

namespace steam_env
{
	/// A variable's value ("" unset or too long); `set` becomes true when it is set.
	inline std::wstring env_value(const wchar_t *name, bool &set)
	{
		wchar_t v[300] = L"";
		const DWORD n = GetEnvironmentVariableW(name, v, 300);
		if (n == 0 || n >= 300)
			return std::wstring();
		set = true;
		return v;
	}

	inline std::wstring env_value(const wchar_t *name)
	{
		bool set = false;
		return env_value(name, set);
	}

	/// ntdll exports wine_get_version: every Wine build does, native Windows never does.
	inline bool ntdll_is_wine()
	{
		const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
		return ntdll != nullptr && GetProcAddress(ntdll, "wine_get_version") != nullptr;
	}

	/// The appid Steam gave this process (config_rules::steam_app_id); "" for a launch Steam did not make.
	inline std::wstring app_id()
	{
		return config_rules::steam_app_id(env_value(L"SteamAppId"), env_value(L"SteamGameId"));
	}

	/// An -AstraConfig path to take: config_rules::local_path and not on a mapped network drive (a share as well).
	/// Checked before any look-up of the path itself.
	inline bool local_drive_path(const std::wstring &p)
	{
		return config_rules::local_path(p) && GetDriveTypeW(p.substr(0, 3).c_str()) != DRIVE_REMOTE;
	}

	/// What Astra's games root is built from in this process. `wine`: Proton/Wine, not native Windows - ntdll_is_wine(),
	/// or Steam told this process where its Proton compat prefix is (STEAM_COMPAT_DATA_PATH, set for a Linux Steam
	/// launch before Windows env vars like %APPDATA% can even be asked); either is enough. Under Wine the Unix $HOME and
	/// $XDG_DATA_HOME as Wine passed them on (config_rules::wine_dirs: their WINE_HOST_ names on Wine 11+,
	/// XDG_DATA_HOME and WINEHOMEDIR on Wine 10 and older - Proton 9 and 10 - those two only when ntdll_is_wine()),
	/// natively %APPDATA%. games_root() and profile_dir() both build on it, so an -AstraConfig start and a play-arm
	/// start never find two roots (the #5 review, S3). `no_root_why`: under Wine with no root, why
	/// (config_rules::wine_no_root_why), for the loaders' one WARN.
	struct RootPieces
	{
		bool wine = false;
		std::wstring home, xdg_data_home, appdata, no_root_why;
	};

	inline RootPieces root_pieces()
	{
		RootPieces p;
		config_rules::WineEnv e;
		e.ntdll_is_wine = ntdll_is_wine();
		p.wine = e.ntdll_is_wine || !env_value(L"STEAM_COMPAT_DATA_PATH").empty();
		if (!p.wine)
		{
			p.appdata = env_value(L"APPDATA");
			return p;
		}
		e.host_home = env_value(L"WINE_HOST_HOME");
		e.host_xdg_data_home = env_value(L"WINE_HOST_XDG_DATA_HOME");
		if (e.ntdll_is_wine)
		{
			e.xdg_data_home = env_value(L"XDG_DATA_HOME");
			e.winehomedir = env_value(L"WINEHOMEDIR");
		}
		const config_rules::WineDirs w = config_rules::wine_dirs(e);
		p.home = w.home;
		p.xdg_data_home = w.xdg_data_home;
		p.no_root_why = config_rules::wine_no_root_why(e);
		return p;
	}

	/// Astra's games root (config_rules::astra_games_root, from the same pieces as profile_dir below).
	inline std::wstring games_root(const RootPieces &p)
	{
		return config_rules::astra_games_root(p.wine, p.home, p.xdg_data_home, p.appdata);
	}

	/// The -AstraConfig to take: its full path, or "" refused. Taken only on a local drive (local_drive_path, checked
	/// before any look-up; GetFullPathNameW only works on the string), when its last part names a file
	/// (config_rules::names_a_file: not `.`, `..`, nor empty) and when its full path - `..` resolved, as Windows
	/// resolves it again when the file is opened - names a file in one of Astra's profiles, exactly
	/// <games root>/<profile>/<file> (config_rules::profile_file): the one place Astra's launcher writes it (the stage
	/// B security review, S2/S3). What is checked is what is used: the full path, never the string given; its profile
	/// is astra_config_profile().
	inline std::wstring astra_config_path(const std::wstring &arg, const RootPieces &root)
	{
		if (!local_drive_path(arg) || !config_rules::names_a_file(arg))
			return std::wstring();
		wchar_t full[1024];
		const DWORD n = GetFullPathNameW(arg.c_str(), 1024, full, nullptr);
		if (n == 0 || n >= 1024)
			return std::wstring();
		const std::wstring path(full, n);
		return config_rules::profile_file(path, games_root(root)) ? path : std::wstring();
	}

	/// The profile of an -AstraConfig astra_config_path() took: <games root>/<its folder>/, spelled as profile_dir()
	/// spells it (config_rules::profile_dir_of); "" for "".
	inline std::wstring astra_config_profile(const std::wstring &path, const RootPieces &root)
	{
		return path.empty() ? std::wstring() : config_rules::profile_dir_of(path, games_root(root));
	}

	/// <astra games root>/<appid>/ with its trailing separator, "" when this launch has no appid. Under Wine the root
	/// comes from the Unix $HOME/$XDG_DATA_HOME, which no Wine gives this process under those names (root_pieces):
	/// Wine 11+ renames them WINE_HOST_HOME / WINE_HOST_XDG_DATA_HOME (seen live under proton-cachyos-slr and WineHQ's
	/// wine 11.0); Wine 10 and older keep XDG_DATA_HOME and drop HOME, leaving WINEHOMEDIR (Ubuntu's wine 9.0).
	inline std::wstring profile_dir(const RootPieces &p)
	{
		return config_rules::steam_profile_dir(p.wine, app_id(), p.home, p.xdg_data_home, p.appdata);
	}

	/// profile_dir() for a caller that needs nothing else of the root (the add-on's Link session, src/main.cpp).
	inline std::wstring profile_dir()
	{
		return profile_dir(root_pieces());
	}
}
