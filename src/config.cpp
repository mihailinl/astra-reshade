#include "config.h"
#include "config_rules.h"
#include "steam_env.h"
#include <windows.h>
#include <cwchar>

namespace config
{
	namespace
	{
		std::wstring dir_of(const std::wstring &path)
		{
			const size_t slash = path.find_last_of(L"\\/");
			return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
		}

		/// The file is there and this process may read it (a folder is not).
		bool readable(const std::wstring &path)
		{
			const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
				OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
			if (h == INVALID_HANDLE_VALUE)
				return false;
			CloseHandle(h);
			return true;
		}

		/// This add-on's own file (astra.addon64), wherever ReShade loaded it from.
		std::wstring own_module_path()
		{
			HMODULE self = nullptr;
			wchar_t path[MAX_PATH] = L"";
			if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
					reinterpret_cast<LPCWSTR>(&own_module_path), &self))
				GetModuleFileNameW(self, path, MAX_PATH);
			return path;
		}

		std::wstring ini_value(const std::wstring &ini, const wchar_t *section, const wchar_t *key)
		{
			wchar_t v[300] = L"";
			GetPrivateProfileStringW(section, key, L"", v, 300, ini.c_str());
			return v;
		}

		void read_exposure(const std::wstring &v, float &exposure)
		{
			if (v.empty())
				return;
			const float e = std::wcstof(v.c_str(), nullptr);
			if (e > 0.0f && e < 100.0f)
				exposure = e;
		}
	}

	Settings load(const ReShadeKeys &reshade_ini)
	{
		Settings s;
		// No ini found (below): the log goes beside the add-on itself - in Astra's profile, where the launcher
		// placed it - never into the game's folder, which holds nothing of ours but the loader's dwmapi.dll.
		s.log_path = dir_of(own_module_path()) + L"astra-reshade.log";

		const std::wstring arg = config_rules::option_value(GetCommandLineW(), L"-AstraConfig");
		// only below Astra's games root on a local drive, never a share (its look-up alone hands the player's login
		// out): the loaders' own rule (steam_env::astra_config_path)
		// the root's pieces read once, for all three look-ups below (the #6 review)
		const steam_env::RootPieces root = steam_env::root_pieces();
		const std::wstring ini = steam_env::astra_config_path(arg, root);
		const bool ini_ok = !ini.empty() && readable(ini);

		// The same ini, found with no argv at all: <astra games root>/<SteamAppId>/astra-reshade.ini.
		const std::wstring profile_ini = config_rules::file_in(steam_env::profile_dir(root), L"astra-reshade.ini");
		const bool profile_ini_ok = !profile_ini.empty() && readable(profile_ini);

		std::vector<config_rules::BridgeSource> sources(4);
		// 1. the -AstraConfig ini
		sources[0].name = ini;
		sources[0].present = ini_ok;
		if (ini_ok)
		{
			sources[0].port = ini_value(ini, L"bridge", L"Port");
			sources[0].token = ini_value(ini, L"bridge", L"Token");
		}
		// 2. the profile ini found by SteamAppId, no argv needed
		sources[1].name = profile_ini.empty() ? L"profile (no SteamAppId)" : profile_ini;
		sources[1].present = profile_ini_ok;
		if (profile_ini_ok)
		{
			sources[1].port = ini_value(profile_ini, L"bridge", L"Port");
			sources[1].token = ini_value(profile_ini, L"bridge", L"Token");
		}
		// 3. the environment (a hand-made launch option)
		sources[2].name = L"environment";
		sources[2].port = steam_env::env_value(L"ASTRA_BRIDGE_PORT", sources[2].present);
		sources[2].token = steam_env::env_value(L"ASTRA_BRIDGE_TOKEN", sources[2].present);
		// 4. ReShade.ini [ASTRA]
		sources[3].name = L"ReShade.ini [ASTRA]";
		sources[3].present = !reshade_ini.port.empty() || !reshade_ini.token.empty();
		sources[3].port = reshade_ini.port;
		sources[3].token = reshade_ini.token;

		const config_rules::Bridge b = config_rules::pick_bridge(sources);
		s.port = b.port;
		s.token = b.token;
		s.source = b.source;
		// a refused path is not repeated into the log: it came from a link anyone could have written
		if (!arg.empty() && ini.empty())
			s.source += L" (-AstraConfig outside Astra's games folder, refused)";
		else if (!ini.empty() && !ini_ok)
			s.source += L" (-AstraConfig file missing or unreadable: " + ini + L")";

		// [tone]: whichever ini supplied the bridge settings above (-AstraConfig, else the SteamAppId-found
		// profile ini), else the environment.
		const bool have_ini = ini_ok || profile_ini_ok;
		const std::wstring &effective_ini = ini_ok ? ini : profile_ini;
		if (have_ini)
		{
			// the log in the ini's profile: from the games root and the one folder checked, never the string given
			s.log_path = (ini_ok ? steam_env::astra_config_profile(ini, root) : dir_of(profile_ini)) + L"astra-reshade.log";
			read_exposure(ini_value(effective_ini, L"tone", L"Exposure"), s.tone_exposure);
			s.tone_path = tone_path_of(ini_value(effective_ini, L"tone", L"Path").c_str());
			s.tone_engine = config_rules::clean_token(ini_value(effective_ini, L"tone", L"Engine"));
			// [reshade]: every line, "key=value\0...\0\0" (a section longer than the buffer is cut, its last line dropped)
			wchar_t lines[4096] = L"";
			const DWORD n = GetPrivateProfileSectionW(L"reshade", lines, 4096, effective_ini.c_str());
			for (const wchar_t *p = lines; p < lines + n && *p != 0; p += std::wcslen(p) + 1)
			{
				std::string line;
				for (const wchar_t *c = p; *c != 0; ++c)
					line.push_back(*c < 0x80 ? char(*c) : '\x01'); // not ASCII: refused below
				config_rules::ReShadeKey k;
				if (config_rules::parse_reshade_key(line, k))
					s.reshade.push_back(k);
				else
					++s.reshade_refused;
			}
		}
		else
		{
			bool set2 = false;
			read_exposure(steam_env::env_value(L"ASTRA_TONE_EXPOSURE", set2), s.tone_exposure);
			s.tone_path = tone_path_of(steam_env::env_value(L"ASTRA_TONE_PATH", set2).c_str());
			s.tone_engine = config_rules::clean_token(steam_env::env_value(L"ASTRA_TONE_ENGINE", set2));
		}
		return s;
	}
}
