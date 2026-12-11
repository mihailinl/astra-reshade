#pragma once
// The add-on's settings rules, portable (no ReShade, no Windows): tests/core_tests.cpp runs them.
//   option_value()   -AstraConfig <ini> (or -AstraConfig=<ini>) on the game's command line: how Astra's launcher points
//                    the add-on at the ini it writes into its own profile for this game ([bridge] Port= / Token=)
//   local_path()     a path on a drive letter, never a share: what an -AstraConfig is taken from
//   astra_games_root() / inside()   ...and only below Astra's games root, the folder every game's profile lies in
//   wine_dirs() / wine_home_dir()   under Wine, the Unix $HOME / $XDG_DATA_HOME that root comes from, by any Wine's names
//   usable_unix_dir() / plain_parts() / windows_stable_part()   ...taken only absolute, every part as Windows keeps it
//                    (none empty, none ending in a dot or a space: `.`, `..`, `a.`), and DirFault: why one is not
//   wine_no_root_why()   ...and when none is, why: the one WARN a loader writes, with no profile to log into
//   profile_file()   ...exactly one folder below it: <root>/<profile>/<file>, the launcher's ${profile}/astra-reshade.ini
//   profile_dir_of() the profile such a file names: the root as spelled, and that one folder
//   names_a_file()   a path's last part is a windows_stable_part(): not empty, `.`, `..` nor `a.`
//   steam_app_id()   SteamAppId / SteamGameId, as Steam gives them to the game's own process (inherited by every
//                    child, even one started by a launcher that drops OUR argv) - picks the appid out of either
//   steam_profile_dir()   Astra's profile for this game, found without ANY argv: <astra games root>/<appid>/
//   steam_profile_ini()   the SAME ini, found the same way: <that profile>/astra-reshade.ini
//   pick_bridge()    where the engine's port and token come from: the first source that is there decides both
//   clean_token()    a token as the engine's JSON can carry it
//   add_search_path() / kSeeds   the keys of ReShade's own ReShade.ini her effect needs and ReShade's defaults lack,
//                    set at load when missing. Astra's launcher ships no ReShade.ini: ReShade rewrites that file while
//                    the game runs, and every file the launcher places is checked against its digest at each Play.
#include <cstddef>
#include <cwchar>
#include <string>
#include <vector>

namespace config_rules
{
	constexpr int kDefaultPort = 25600;

	inline wchar_t lower(wchar_t c)
	{
		return c >= L'A' && c <= L'Z' ? wchar_t(c - L'A' + L'a') : c;
	}

	inline bool blank(wchar_t c)
	{
		return c == L' ' || c == L'\t';
	}

	/// `line[at...]` starts with `word`, ignoring letter case (ASCII).
	inline bool starts_with_at(const std::wstring &line, size_t at, const wchar_t *word)
	{
		for (size_t i = 0; word[i] != 0; ++i)
			if (at + i >= line.size() || lower(line[at + i]) != lower(word[i]))
				return false;
		return true;
	}

	/// The value of the option `key` on a Windows command line, "" when it is absent or has none; the first one wins.
	/// Forms: `key <value>` (Astra's launcher passes the two arguments `-AstraConfig` `<path>`) and `key=<value>`; the key
	/// is matched whole (not `-AstraConfigX`) and ignoring letter case. Quoting: the value ("C:\a b\x.ini") or the whole
	/// argument ("-AstraConfig=C:\a b\x.ini"). Unquoted, the value ends at the first blank - except an .ini path with
	/// blanks in it (a launch that drops the quotes: `-AstraConfig C:\Users\A B\astra.ini -next`), which ends after the
	/// first ".ini" that ends a word before the next option. Parsed by hand: no shell32 in the game's process.
	inline std::wstring option_value(const std::wstring &line, const wchar_t *key)
	{
		const size_t n = std::wcslen(key);
		for (size_t p = 0; p + n <= line.size(); ++p)
		{
			if ((p > 0 && !blank(line[p - 1]) && line[p - 1] != L'"') || !starts_with_at(line, p, key))
				continue;
			const bool quoted_arg = p > 0 && line[p - 1] == L'"';
			size_t v = p + n;
			bool in_quotes = false;
			if (v == line.size())
				return std::wstring();
			if (line[v] == L'=')
			{
				++v;
				in_quotes = quoted_arg; // "-AstraConfig=C:\a b\x.ini"
			}
			else if (blank(line[v]) || (quoted_arg && line[v] == L'"'))
			{
				if (line[v] == L'"')
					++v; // the end of a quoted "-AstraConfig"
				while (v < line.size() && blank(line[v]))
					++v;
				if (v < line.size() && line[v] == L'-')
					return std::wstring(); // `-AstraConfig -next`: no value
			}
			else
				continue; // another option that starts the same: -AstraConfigX
			if (!in_quotes && v < line.size() && line[v] == L'"')
			{
				in_quotes = true;
				++v;
			}
			size_t end = v;
			if (in_quotes)
			{
				while (end < line.size() && line[end] != L'"')
					++end;
				return line.substr(v, end - v);
			}
			while (end < line.size() && !blank(line[end]))
				++end;
			if (!(end - v >= 4 && starts_with_at(line, end - 4, L".ini")))
			{
				// not an .ini word: an .ini path with blanks, if one ends before the next option
				for (size_t i = v; i + 4 <= line.size(); ++i)
				{
					if (blank(line[i]) && i + 1 < line.size() && line[i + 1] == L'-')
						break;
					if (starts_with_at(line, i, L".ini") && (i + 4 == line.size() || blank(line[i + 4]) || line[i + 4] == L'"'))
					{
						end = i + 4;
						break;
					}
				}
			}
			return line.substr(v, end - v);
		}
		return std::wstring();
	}

	/// Steam gives the game's own process its appid as `SteamAppId` (plain digits) or `SteamGameId` (digits,
	/// optionally `_<modid>`-suffixed for workshop content) - inherited by every child of that process, even one a
	/// launcher starts without forwarding OUR OWN argv (Poppy Playtime's PlaytimeLauncher does exactly that, which
	/// is why this exists: UE4SS's proxy then finds no `-AstraConfig`, but SteamAppId still reaches it). The first
	/// one present and parseable wins; "" when neither is.
	inline std::wstring steam_app_id(const std::wstring &steam_app_id_env, const std::wstring &steam_game_id_env)
	{
		const auto digits_prefix = [](const std::wstring &s) -> std::wstring
		{
			size_t n = 0;
			while (n < s.size() && s[n] >= L'0' && s[n] <= L'9')
				++n;
			return n > 0 && (n == s.size() || s[n] == L'_') ? s.substr(0, n) : std::wstring();
		};
		const std::wstring a = digits_prefix(steam_app_id_env);
		return !a.empty() ? a : digits_prefix(steam_game_id_env);
	}

	inline std::wstring no_trailing_slash(std::wstring s, wchar_t slash)
	{
		while (!s.empty() && s.back() == slash)
			s.pop_back();
		return s;
	}

	/// A path's part that Windows - and Wine through Z: - opens as it is spelled: not empty, and not ending in a dot or
	/// a space, which Windows drops (`.`, `..`, `...`, `a.`, `a `: each names another folder or file than the string).
	/// The one rule for a root's parts (plain_parts) and an -AstraConfig's last part (names_a_file): the stage B review,
	/// S3, and the #6 review, S3 (HOME=/home/a. gave the root Z:/home/a./..., so an -AstraConfig was refused while a
	/// start with no argv opened /home/a/...).
	inline bool windows_stable_part(const std::wstring &part)
	{
		return !part.empty() && part.back() != L'.' && part.back() != L' ';
	}

	/// Every part of `path` is a windows_stable_part(): none empty (`a//b`, a leading `//`), none `.`, `..` or `a.`.
	/// Either slash separates. A drive (`C:`) and the one separator after it, or a leading separator, open the path; a
	/// trailing separator closes it and makes no part. A root built from a path with any other part is not the folder
	/// its string says: the full path an -AstraConfig is judged by has it resolved, a profile found without argv does
	/// not (the #5 review, S3).
	inline bool plain_parts(const std::wstring &path)
	{
		size_t i = path.size() >= 2 && path[1] == L':' ? 2 : 0;
		if (i < path.size() && (path[i] == L'\\' || path[i] == L'/'))
			++i;
		while (i < path.size())
		{
			const size_t end = path.find_first_of(L"\\/", i);
			if (!windows_stable_part(path.substr(i, end == std::wstring::npos ? std::wstring::npos : end - i)))
				return false;
			if (end == std::wstring::npos || end + 1 == path.size())
				return true;
			i = end + 1;
		}
		return true;
	}

	/// Why a folder is no base for the games root: unset, relative, a part plain_parts() refuses, or (WINEHOMEDIR) off
	/// Z:. One verdict for both usable_unix_dir() and the WARN's reason (wine_no_root_why), so the two never disagree.
	enum class DirFault
	{
		none,
		unset,
		relative,
		odd_part,
		off_z,
	};

	inline const wchar_t *fault_text(DirFault f)
	{
		switch (f)
		{
		case DirFault::unset: return L"is unset";
		case DirFault::relative: return L"is not absolute";
		case DirFault::odd_part: return L"has an empty part or one Windows changes (`.`, `..`, a trailing dot or space)";
		case DirFault::off_z: return L"is not on Z:";
		case DirFault::none: break;
		}
		return L"is usable";
	}

	/// A Unix folder the games root may be built on: absolute (`/...`; a relative XDG_DATA_HOME is no value at all - the
	/// XDG spec, and the daemon's `directories` ignores it too) and plain_parts() (a `\` counts as a separator: through
	/// Z: Windows reads it as one).
	inline DirFault unix_dir_fault(const std::wstring &dir)
	{
		return dir.empty() ? DirFault::unset : dir[0] != L'/' ? DirFault::relative : !plain_parts(dir) ? DirFault::odd_part : DirFault::none;
	}

	/// `dir` itself when unix_dir_fault() finds none, else "".
	inline std::wstring usable_unix_dir(const std::wstring &dir)
	{
		return unix_dir_fault(dir) == DirFault::none ? dir : std::wstring();
	}

	/// WINEHOMEDIR as a Unix path: its path on Z:, the drive Wine maps to `/` (`\??\` or not, either slash, Z in either
	/// case), from its first separator on, its `\` turned `/`; "" when it is no path on Z: (a prefix with no such drive
	/// gives `\??\unix\...`, which no Windows API opens).
	inline std::wstring wine_home_unix(const std::wstring &winehomedir)
	{
		const std::wstring s = winehomedir.compare(0, 4, L"\\??\\") == 0 ? winehomedir.substr(4) : winehomedir;
		if (s.size() < 3 || lower(s[0]) != L'z' || s[1] != L':' || (s[2] != L'\\' && s[2] != L'/'))
			return std::wstring();
		std::wstring unix_path = s.substr(2);
		for (wchar_t &c : unix_path)
			if (c == L'\\')
				c = L'/';
		return unix_path;
	}

	/// Why WINEHOMEDIR names no home: unset, off Z:, or its Unix path's unix_dir_fault().
	inline DirFault wine_home_fault(const std::wstring &winehomedir)
	{
		if (winehomedir.empty())
			return DirFault::unset;
		const std::wstring unix_path = wine_home_unix(winehomedir);
		return unix_path.empty() ? DirFault::off_z : unix_dir_fault(unix_path);
	}

	/// The Unix home Wine names in WINEHOMEDIR (`\??\Z:\home\<user>`: ntdll's NT name for $HOME, which every Wine
	/// sets, `..` resolved): `/home/<user>`, or "" when wine_home_fault() finds one.
	inline std::wstring wine_home_dir(const std::wstring &winehomedir)
	{
		return wine_home_fault(winehomedir) == DirFault::none ? wine_home_unix(winehomedir) : std::wstring();
	}

	/// The Unix $HOME and $XDG_DATA_HOME as Wine passes them on to this process: the `home` and `xdg_data_home`
	/// astra_games_root() and steam_profile_dir() take.
	struct WineDirs
	{
		std::wstring home, xdg_data_home;
	};

	/// Wine 11 and newer rename both (`WINE_HOST_HOME`, `WINE_HOST_XDG_DATA_HOME`: ntdll's env.c renames HOME and every
	/// XDG_* since wine-11.0), and are then taken at their word. Wine 10 and older - Proton 9 and 10, the Steam Deck's -
	/// pass XDG_DATA_HOME as it is and drop HOME, whose one trace is WINEHOMEDIR (wine_home_dir; env.c of wine-9.0,
	/// 9.22 and 10.0, and `wine cmd /c set` under wine 9.0). So: the WINE_HOST_ names, else XDG_DATA_HOME, else
	/// WINEHOMEDIR - XDG_DATA_HOME before a home either way, as astra_games_root() and the daemon order them. A branch
	/// is chosen by a USABLE value (usable_unix_dir), not a set one: a relative WINE_HOST_XDG_DATA_HOME with no
	/// WINE_HOST_HOME no longer shuts WINEHOMEDIR out (the #5 review, S3); an unusable value comes back "". All four
	/// come from the environment, never from the game's argv: a steam:// link cannot set them.
	inline WineDirs wine_dirs(const std::wstring &host_home, const std::wstring &host_xdg_data_home,
		const std::wstring &xdg_data_home, const std::wstring &winehomedir)
	{
		const std::wstring hh = usable_unix_dir(host_home), hx = usable_unix_dir(host_xdg_data_home);
		if (!hh.empty() || !hx.empty())
			return {hh, hx};
		return {wine_home_dir(winehomedir), usable_unix_dir(xdg_data_home)};
	}

	/// What a Wine process's environment holds for the root, as steam_env::root_pieces() reads it. `ntdll_is_wine`:
	/// ntdll exports wine_get_version. Only then are the raw XDG_DATA_HOME and WINEHOMEDIR names Wine's: a native
	/// Windows process that a stray STEAM_COMPAT_DATA_PATH alone made look like Wine must not build a root from an
	/// XDG_DATA_HOME of MSYS's or anyone's (the #5 review, S3). The WINE_HOST_ names exist only under Wine 11+.
	struct WineEnv
	{
		std::wstring host_home, host_xdg_data_home, xdg_data_home, winehomedir;
		bool ntdll_is_wine = false;
	};

	inline WineDirs wine_dirs(const WineEnv &e)
	{
		return e.ntdll_is_wine ? wine_dirs(e.host_home, e.host_xdg_data_home, e.xdg_data_home, e.winehomedir)
			: wine_dirs(e.host_home, e.host_xdg_data_home, std::wstring(), std::wstring());
	}

	/// Astra's games root, `<root>/` with its trailing separator: the folder every game's profile lies in, from the same
	/// pieces as steam_profile_dir below, no appid needed. "" when the piece its branch needs is missing, or under Wine
	/// is no usable_unix_dir().
	inline std::wstring astra_games_root(bool is_wine, const std::wstring &home, const std::wstring &xdg_data_home,
		const std::wstring &appdata)
	{
		if (is_wine)
		{
			const std::wstring xdg = usable_unix_dir(xdg_data_home), h = usable_unix_dir(home);
			const std::wstring base = !xdg.empty() ? xdg : (!h.empty() ? no_trailing_slash(h, L'/') + L"/.local/share" : std::wstring());
			return base.empty() ? base : L"Z:" + no_trailing_slash(base, L'/') + L"/astra/games/";
		}
		return appdata.empty() ? appdata : no_trailing_slash(appdata, L'\\') + L"\\astra\\astra\\data\\games\\";
	}

	/// Why a Wine process found no games root: each name it was asked for, and why it was not taken. "" when wine_dirs()
	/// gives a root. With no root there is no profile, so no loader log: a loader writes this as its one WARN line to
	/// the game's stderr (Proton's log), where a WINEHOMEDIR off Z: no longer means a silent start without mods (the #5
	/// review, S3). Values are quoted, control characters as `?`.
	inline std::wstring wine_no_root_why(const WineEnv &e)
	{
		const WineDirs w = wine_dirs(e);
		if (!astra_games_root(true, w.home, w.xdg_data_home, std::wstring()).empty())
			return std::wstring();
		const auto quoted = [](const wchar_t *name, const std::wstring &v) {
			std::wstring q = std::wstring(name) + L"=\"";
			for (const wchar_t c : v)
				q += c < 0x20 || c == 0x7F ? L'?' : c;
			return q + L"\"";
		};
		const auto one = [&](const wchar_t *name, const std::wstring &v, DirFault f) {
			return (f == DirFault::unset ? std::wstring(name) : quoted(name, v)) + L" " + fault_text(f);
		};
		std::wstring why = one(L"WINE_HOST_HOME", e.host_home, unix_dir_fault(e.host_home)) + L", " +
			one(L"WINE_HOST_XDG_DATA_HOME", e.host_xdg_data_home, unix_dir_fault(e.host_xdg_data_home));
		if (!e.ntdll_is_wine)
			return why + L"; XDG_DATA_HOME and WINEHOMEDIR not read: ntdll has no wine_get_version (STEAM_COMPAT_DATA_PATH only)";
		return why + L", " + one(L"XDG_DATA_HOME", e.xdg_data_home, unix_dir_fault(e.xdg_data_home)) + L", " +
			one(L"WINEHOMEDIR", e.winehomedir, wine_home_fault(e.winehomedir));
	}

	/// Astra's launcher profile for this game, found with NO argv at all: `<astra games root>/<app_id>/`, with its
	/// trailing separator. `app_id` is `steam_app_id()`'s result; "" (no SteamAppId) means no path. `is_wine` says
	/// this process is Proton/Wine (steam_env.h: ntdll's `wine_get_version` export, or `STEAM_COMPAT_DATA_PATH`
	/// set) - then the root is the LINUX one Astra's own daemon writes to: `home` and `xdg_data_home` are the Unix
	/// $HOME and $XDG_DATA_HOME as Wine passed them on (wine_dirs: the WINE_HOST_ names on Wine 11+, XDG_DATA_HOME
	/// and WINEHOMEDIR on Wine 10 and older; `xdg_data_home` only when $XDG_DATA_HOME was set upstream). The root is
	/// `xdg_data_home/astra/games`, or else `home/.local/share/astra/games`, opened through `Z:`. Native Windows:
	/// `%APPDATA%\astra\astra\data\games` (ROAMING AppData - `directories`' `ProjectDirs::from("com","astra",
	/// "astra")`; NEVER %LOCALAPPDATA%). "" when `app_id` is empty, or the one env piece the matching branch needs
	/// (home/xdg under Wine, appdata natively) is missing too. Read by the add-on (steam_profile_ini) and by the
	/// game folder's dwmapi.dll (loader/), which finds its arm file and its log there.
	inline std::wstring steam_profile_dir(bool is_wine, const std::wstring &app_id, const std::wstring &home,
		const std::wstring &xdg_data_home, const std::wstring &appdata)
	{
		if (app_id.empty())
			return std::wstring();
		const std::wstring root = astra_games_root(is_wine, home, xdg_data_home, appdata);
		return root.empty() ? root : root + app_id + (is_wine ? L"/" : L"\\");
	}

	/// `path` lies below `root` (astra_games_root), never the root itself: either slash as one, ASCII letters in any
	/// case, as Windows compares them. `path` must be full (GetFullPathNameW's: no `.` or `..` segment left). Only an
	/// -AstraConfig inside Astra's own games folder is taken: any other folder - a Workshop item's, a download's -
	/// could hold a reshade\ folder of its own that a loader would load (the stage B security review, S3).
	inline bool inside(const std::wstring &path, const std::wstring &root)
	{
		auto norm = [](std::wstring s) {
			for (wchar_t &c : s)
				c = c == L'/' ? L'\\' : (c >= L'A' && c <= L'Z' ? wchar_t(c - L'A' + L'a') : c);
			return s;
		};
		if (root.empty())
			return false;
		std::wstring r = norm(root);
		if (r.back() != L'\\')
			r += L'\\';
		const std::wstring p = norm(path);
		return p.size() > r.size() && p.compare(0, r.size(), r) == 0;
	}

	/// `path` names a file in a profile: exactly `<root>/<one folder>/<file>` (full, as inside()), the only shape
	/// Astra's launcher writes (`${profile}/astra-reshade.ini`). Never a file in the root itself, whose folder would
	/// make the whole games root a profile, nor one deeper down (the stage B security review's re-check). Neither `path`
	/// nor `root` may have a `.`, `..` or empty part (plain_parts): `<root>\..\x.ini` names no profile, and a root that
	/// is not the folder it spells has none (the #5 review, S3).
	inline bool profile_file(const std::wstring &path, const std::wstring &root)
	{
		if (!plain_parts(path) || !plain_parts(root) || !inside(path, root))
			return false;
		size_t skip = root.size();
		if (root.back() != L'\\' && root.back() != L'/')
			++skip;
		const std::wstring rest = path.substr(skip);
		const size_t slash = rest.find_first_of(L"\\/");
		return slash != std::wstring::npos && slash > 0 && slash + 1 < rest.size() &&
			rest.find_first_of(L"\\/", slash + 1) == std::wstring::npos;
	}

	/// The profile a file in one names (profile_file()): `root` as it is spelled, its folder's name and root's own
	/// separator - never the folder of the string given, so `<root>\P\x\y\..` cannot make `<root>\P\x\y\` a profile,
	/// and an -AstraConfig start and a play-arm one see the same profile, byte for byte (steam_profile_dir; under Wine
	/// the root is `Z:/...`, a full path `Z:\...`). "" when `path` is no such file.
	inline std::wstring profile_dir_of(const std::wstring &path, const std::wstring &root)
	{
		if (!profile_file(path, root))
			return std::wstring();
		const bool ends = root.back() == L'\\' || root.back() == L'/';
		const wchar_t sep = ends ? root.back() : root.find(L'\\') == std::wstring::npos && root.find(L'/') != std::wstring::npos ? L'/' : L'\\';
		const std::wstring base = ends ? root : root + sep;
		const std::wstring rest = path.substr(base.size());
		return base + rest.substr(0, rest.find_first_of(L"\\/")) + sep;
	}

	/// The string's last part names a file: a windows_stable_part() - not empty (a path that ends in a separator), not
	/// `.`, `..`, nor one ending in a dot or a space, which Windows resolves away, so the check on the full path would
	/// see another file than the one meant (the stage B security review, S3).
	inline bool names_a_file(const std::wstring &path)
	{
		const size_t slash = path.find_last_of(L"\\/");
		return windows_stable_part(slash == std::wstring::npos ? path : path.substr(slash + 1));
	}

	/// A path Astra's launcher could have written: absolute, on a drive letter (`C:\...`; `Z:\...` under Wine). Never a
	/// share (`\\host\...`, `//host/...`), a `\\?\` or device path, nor a relative one. An -AstraConfig picks the folder
	/// a loader loads our ReShade (and every add-on beside it) from, and a share's mere look-up hands the player's
	/// Windows login to its host (the stage B review, 2026-12-10: a `steam://run/<appid>//-AstraConfig \\host\...`).
	inline bool local_path(const std::wstring &p)
	{
		const wchar_t d = p.size() >= 3 ? p[0] : L'\0';
		return ((d >= L'A' && d <= L'Z') || (d >= L'a' && d <= L'z')) && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/');
	}

	/// `name` in `dir` (a path with its trailing separator, as steam_profile_dir() gives it); "" when `dir` is "".
	inline std::wstring file_in(const std::wstring &dir, const wchar_t *name)
	{
		return dir.empty() ? dir : dir + name;
	}

	/// The add-on's ini in that profile: `steam_profile_dir()` + `astra-reshade.ini` ("" when it is "").
	inline std::wstring steam_profile_ini(bool is_wine, const std::wstring &app_id, const std::wstring &home,
		const std::wstring &xdg_data_home, const std::wstring &appdata)
	{
		return file_in(steam_profile_dir(is_wine, app_id, home, xdg_data_home, appdata), L"astra-reshade.ini");
	}

	/// A token is sent inside JSON: keep it to what a token is (printable ASCII, no quotes or backslashes, <= 256).
	inline std::string clean_token(const std::wstring &w)
	{
		std::string out;
		for (const wchar_t c : w)
			if (c > 0x20 && c < 0x7F && c != L'"' && c != L'\\' && out.size() < 256)
				out.push_back(char(c));
		return out;
	}

	/// One place the engine's port and token may come from, as read.
	struct BridgeSource
	{
		std::wstring name;    // for the log: the ini's path, "environment", "ReShade.ini [ASTRA]"
		bool present = false; // the file is there and readable / a variable is set / a key is set
		std::wstring port;    // as written; "" none
		std::wstring token;
	};

	struct Bridge
	{
		int port = kDefaultPort;
		std::string token;
		std::wstring source = L"defaults";
	};

	/// A port as written ("25601", blanks around it allowed); 0 when it is not one (1..65535).
	inline int parse_port(const std::wstring &s)
	{
		size_t i = 0;
		while (i < s.size() && blank(s[i]))
			++i;
		long v = 0;
		size_t digits = 0;
		for (; i < s.size() && s[i] >= L'0' && s[i] <= L'9' && digits < 6; ++i, ++digits)
			v = v * 10 + (s[i] - L'0');
		while (i < s.size() && blank(s[i]))
			++i;
		return digits > 0 && i == s.size() && v >= 1 && v <= 65535 ? int(v) : 0;
	}

	/// The first source that is present decides both values: a source is one unit (Astra's launcher writes the port and
	/// this session's token together; an empty token there must not let a stale one from further down through). A port
	/// that is not 1..65535 is the default one. Nothing present: port 25600, no token.
	inline Bridge pick_bridge(const std::vector<BridgeSource> &sources)
	{
		Bridge b;
		for (const BridgeSource &s : sources)
		{
			if (!s.present)
				continue;
			const int port = parse_port(s.port);
			b.port = port != 0 ? port : kDefaultPort;
			b.token = clean_token(s.token);
			b.source = s.name;
			return b;
		}
		return b;
	}

	/// ReShade's list values come through its API as elements each ended by '\0'.
	inline std::vector<std::string> split_list(const char *data, size_t size)
	{
		std::vector<std::string> out;
		std::string cur;
		for (size_t i = 0; i < size; ++i)
		{
			if (data[i] != 0)
				cur.push_back(data[i]);
			else if (!cur.empty())
				out.push_back(std::move(cur)), cur.clear();
		}
		if (!cur.empty())
			out.push_back(std::move(cur));
		return out;
	}

	inline std::string join_list(const std::vector<std::string> &items)
	{
		std::string out;
		for (const std::string &s : items)
			out += s, out.push_back('\0');
		return out;
	}

	/// Where ReShade finds her effect (AstraPassthrough.fx, AstraGame.fxh, ReShade.fxh), relative to ReShade's folder:
	/// the game's exe folder, where astra.addon64 itself sits so that ReShade's DEFAULT AddonPath finds it.
	constexpr const char *kEffectSearchPath = ".\\astra-reshade\\Shaders\\**";

	/// A search path as Windows compares it: letter case and the kind of slash ignored.
	inline std::string path_key(const std::string &p)
	{
		std::string out;
		for (const char c : p)
			out.push_back(c == '/' ? '\\' : (c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c));
		return out;
	}

	/// Adds `ours` at the end of ReShade's EffectSearchPaths when it is not among them; false when nothing changed.
	/// A missing key reads as no paths, so the list becomes `ours` alone (ReShade's own default, ".\", would search the
	/// game's exe folder).
	inline bool add_search_path(std::vector<std::string> &paths, const std::string &ours)
	{
		const std::string key = path_key(ours);
		for (const std::string &p : paths)
			if (path_key(p) == key)
				return false;
		paths.push_back(ours);
		return true;
	}

	/// ReShade.ini keys set only when missing (a person's own value is never overwritten).
	struct Seed
	{
		const char *section, *key, *value;
	};
	constexpr Seed kSeeds[] = {
		// her effect's settings in her folder, not ReShadePreset.ini beside the game's exe
		{ "GENERAL", "PresetPath", ".\\astra-reshade\\AstraPreset.ini" },
		// ReShade's first-start tutorial banner skipped, as the ReShade.ini the manual install shipped did
		{ "OVERLAY", "TutorialProgress", "4" },
		// The game's depth buffer, which hides her behind walls (ReShade's own generic-depth add-on picks it, reading
		// these at the game's first device - after add-ons load, so these seeds reach its first session): Unreal draws
		// its scene below the output resolution (screen percentage, TSR, DLSS, FSR), and the default "similar aspect
		// ratio" rule throws out a depth buffer more than 1.85x smaller than the screen - Poppy Playtime draws at 768x436
		// for 2560x1440 and she showed through every wall (the owner, 2026-10-20: picking it by hand fixed it). So no
		// size rule (0), and only Unreal's scene depth format, D32S8 (6): its shadow maps are D16 and never chosen.
		{ "DEPTH", "UseAspectRatioHeuristics", "0" },
		{ "DEPTH", "FilterFormat", "6" },
	};

	/// A ReShade.ini key a game's profile ini sets: `[reshade] SECTION.Key=value` - game data its integration ships,
	/// applied at load OVER ReShade.ini's own value (unlike kSeeds: ReShade writes back every key it knows, so "only when
	/// missing" would never reach a game that ran once). It reaches ReShade's generic-depth add-on as the seeds do (read
	/// at the game's first device). Cyberpunk 2077 2.x under FSR 2.1: the depth that add-on picks is a full-size buffer
	/// that is noise behind the car's glass, and her hair vanished in its dots; with DEPTH.DepthCopyBeforeClears=1 it
	/// picks the scene's own depth (1506x847) and her hair stays whole (2026-12-08).
	/// Only the sections of kReShadeSections: the generic-depth add-on's switches and numbers. Never GENERAL, ADDON,
	/// SCREENSHOT and the like, whose keys name folders ReShade loads effects and add-ons from or writes into - a
	/// profile ini's line could point them at a share (the stage B security review, S3).
	struct ReShadeKey
	{
		std::string section, key, value;
	};

	/// The ReShade.ini sections a profile's [reshade] may set (ReShadeKey).
	constexpr const char *kReShadeSections[] = {"DEPTH"};

	/// One line of [reshade] as GetPrivateProfileSection gives it (`SECTION.Key=value`, spaces around the parts
	/// dropped). False: not of that form - a section of kReShadeSections, spelled as ReShade spells it, a key of letters,
	/// digits and '_', one dot between them, and a plain value: letters, digits, '.', ',', '-', '_' and spaces (a
	/// number, a switch, a list of them; never a path).
	inline bool parse_reshade_key(const std::string &line, ReShadeKey &out)
	{
		auto trim = [](const std::string &s) {
			size_t a = 0, b = s.size();
			while (a < b && (s[a] == ' ' || s[a] == '\t'))
				++a;
			while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t'))
				--b;
			return s.substr(a, b - a);
		};
		auto name = [](const std::string &s) {
			if (s.empty())
				return false;
			for (const char c : s)
				if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
					return false;
			return true;
		};
		const size_t eq = line.find('=');
		if (eq == std::string::npos)
			return false;
		const std::string lhs = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
		const size_t dot = lhs.find('.');
		if (dot == std::string::npos)
			return false;
		const std::string section = lhs.substr(0, dot), key = lhs.substr(dot + 1);
		if (!name(section) || !name(key))
			return false;
		bool known = false;
		for (const char *s : kReShadeSections)
			known = known || section == s;
		if (!known)
			return false;
		for (const char c : value)
			if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == ',' || c == '-' ||
					c == '_' || c == ' '))
				return false;
		out = ReShadeKey{section, key, value};
		return true;
	}
}
