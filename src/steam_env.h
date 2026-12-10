#pragma once
// The game process's environment as Astra reads it, shared by the add-on (src/config.cpp) and the game folder's
// dwmapi.dll (loader/dwmapi_proxy.cpp), so both find the SAME profile for a Steam launch with no argv at all:
//   env_value()            one variable ("" when unset or too long)
//   running_under_wine()   Proton/Wine, not native Windows
//   app_id()               the Steam appid of this launch (SteamAppId, else SteamGameId)
//   profile_dir()          Astra's profile for this game, <astra games root>/<appid>/ (config_rules::steam_profile_dir)
//   local_drive_path()     an -AstraConfig path on a local drive: never a share, nor a mapped network drive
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

	/// This process is Proton/Wine, not native Windows: ntdll exports wine_get_version (every Wine build does;
	/// native Windows never does), or Steam told this process where its Proton compat prefix is
	/// (STEAM_COMPAT_DATA_PATH - set for a Linux Steam launch before Windows env vars like %APPDATA% can even
	/// be asked). Either is enough on its own.
	inline bool running_under_wine()
	{
		if (!env_value(L"STEAM_COMPAT_DATA_PATH").empty())
			return true;
		const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
		return ntdll != nullptr && GetProcAddress(ntdll, "wine_get_version") != nullptr;
	}

	/// The appid Steam gave this process (config_rules::steam_app_id); "" for a launch Steam did not make.
	inline std::wstring app_id()
	{
		return config_rules::steam_app_id(env_value(L"SteamAppId"), env_value(L"SteamGameId"));
	}

	/// <astra games root>/<appid>/ with its trailing separator, "" when this launch has no appid. Wine does NOT
	/// import HOME/XDG_DATA_HOME into the Windows env it gives this process (confirmed empirically, `wine cmd /c set`
	/// under proton-cachyos-slr: neither appears, even set explicitly right before exec'ing wine) - it deliberately
	/// clears a list of Unix-looking names so Windows programs never see a Unix-style value under a familiar name.
	/// What it DOES do (built into ntdll, so present on any Wine carrying this ntdll - confirmed the same way) is
	/// re-expose the ones it had under WINE_HOST_<NAME>: WINE_HOST_HOME, WINE_HOST_XDG_DATA_HOME (present only when
	/// XDG_DATA_HOME was set upstream, same as the Unix side).
	/// An -AstraConfig path to take: config_rules::local_path and not on a mapped network drive (a share as well).
	/// Checked before any look-up of the path itself.
	inline bool local_drive_path(const std::wstring &p)
	{
		return config_rules::local_path(p) && GetDriveTypeW(p.substr(0, 3).c_str()) != DRIVE_REMOTE;
	}

	inline std::wstring profile_dir()
	{
		return config_rules::steam_profile_dir(running_under_wine(), app_id(), env_value(L"WINE_HOST_HOME"),
			env_value(L"WINE_HOST_XDG_DATA_HOME"), env_value(L"APPDATA"));
	}
}
