#pragma once
// Where the add-on gets its settings, read once at load (the rules: config_rules.h). The engine's port and this
// session's token come from the first of these that is there:
//   1. the ini named on the game's command line: -AstraConfig <path> (or -AstraConfig=<path>), its [bridge] Port= /
//      Token=. Astra's launcher writes that ini into its own profile for this game at every Play and passes its path
//      (a Steam launch carries arguments, not environment); by hand it is the developer's override;
//   2. the SAME ini, found with NO argv at all: <astra games root>/<SteamAppId>/astra-reshade.ini
//      (config_rules::steam_app_id / steam_profile_ini). SteamAppId (or SteamGameId) is in the env Steam gives the
//      game's own process, inherited even by a launcher that starts the real exe without forwarding OUR argv (the
//      failure this rung exists for: Poppy Playtime's PlaytimeLauncher does exactly that). The games root: native
//      Windows %APPDATA%\astra\astra\data\games (ROAMING, never %LOCALAPPDATA%); under Proton/Wine (detected in
//      config.cpp: ntdll's wine_get_version export, or STEAM_COMPAT_DATA_PATH set) the LINUX root Astra's daemon
//      writes to, $XDG_DATA_HOME/astra/games or $HOME/.local/share/astra/games, opened through Z: - those two as
//      Wine passes them on (steam_env::root_pieces): WINE_HOST_XDG_DATA_HOME / WINE_HOST_HOME on Wine 11+,
//      XDG_DATA_HOME / WINEHOMEDIR on Wine 10 and older (Proton 9 and 10, which drop HOME itself; those two only
//      where ntdll exports wine_get_version), each only absolute and with no `.`, `..` or empty part;
//   3. the environment: ASTRA_BRIDGE_PORT, ASTRA_BRIDGE_TOKEN (a hand-made launch option);
//   4. ReShade.ini's [ASTRA] Port= / Token=;
//   5. port 25600, no token.
// A named ini (1 or 2) that is missing or unreadable is skipped, and the one load line in the log says so. The
// token is never logged, only which rung it came from. The log goes beside whichever ini supplied the settings (1
// or 2), else beside the game's exe: astra-reshade.log.
// [tone] (game data the launcher may write) comes from whichever ini won the bridge settings above (1 or 2);
// Engine=unreal declares the game's engine when its provider does not (pretone_rules.h: her pass goes before the
// game's tonemapper only in an Unreal game); Exposure= her brightness in the game's scene before its tone curve
// (1); Path=auto (before the tonemapper where the engine allows, the default) | present (always at Present) |
// upscaler (into the game's upscaler's input colour: a prototype, pretone.h). Without either ini, ASTRA_TONE_ENGINE /
// ASTRA_TONE_EXPOSURE / ASTRA_TONE_PATH. [reshade] (game data too, the same ini): ReShade.ini keys set over its own
// values at load, DEPTH.Key=value only (config_rules::ReShadeKey).
#include "config_rules.h"
#include <cwctype>
#include <string>
#include <vector>

namespace config
{
	struct Settings
	{
		int port = 25600;
		std::string token;
		std::wstring log_path;
		std::wstring source; // what the port and token came from, for the log
		float tone_exposure = 1.0f;
		int tone_path = 0; // [tone] Path: 0 auto, 1 present, 2 upscaler (pretone::path)
		std::string tone_engine; // [tone] Engine= ("" none)
		std::vector<config_rules::ReShadeKey> reshade; // [reshade] DEPTH.Key=value: set over ReShade.ini at load
		int reshade_refused = 0;                      // [reshade] lines not of that form, or of another section
	};

	/// [tone] Path's word -> pretone::path (anything else: auto).
	inline int tone_path_of(const wchar_t *word)
	{
		const std::wstring w = word;
		auto is = [&w](const wchar_t *v) {
			if (w.size() != std::char_traits<wchar_t>::length(v))
				return false;
			for (size_t i = 0; i < w.size(); ++i)
				if (towlower(w[i]) != v[i])
					return false;
			return true;
		};
		return is(L"present") ? 1 : is(L"upscaler") ? 2 : 0;
	}

	/// ReShade.ini's [ASTRA] Port= / Token=, as main.cpp reads them through ReShade's API ("" absent).
	struct ReShadeKeys
	{
		std::wstring port, token;
	};

	Settings load(const ReShadeKeys &reshade_ini);
}
