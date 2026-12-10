#pragma once
// The portable decision of an in-process loader that is not the game folder's dwmapi.dll (loader/start_win.h; today
// the Cyberpunk RED4ext plugin): whether Astra runs in this start, and where her ReShade comes from. Tested natively
// (tests/loader_tests.cpp); no Windows header here.

namespace start_rules
{
	enum class Run
	{
		Off,         // nothing of Astra's runs: the game as without her
		ByHand,      // a ReShade with our add-on beside the exe (installed by hand): it carries her, none is loaded
		FromProfile, // Astra's start: her ReShade (and the add-on beside it) loaded from the profile
	};

	/// `reshade_beside_exe` / `addon_beside_exe`: start_win::reshade_beside(); `armed`: start_win::judge_start().
	/// A ReShade beside the exe is never joined by ours (two ReShades cannot share a process): with our add-on beside
	/// it, it carries her in any start (the hand install, README "Install by hand"); without, it is the player's own
	/// and nothing of Astra's runs, armed or not. No ReShade there: only Astra's own start runs her.
	inline Run decide(bool reshade_beside_exe, bool addon_beside_exe, bool armed)
	{
		if (reshade_beside_exe)
			return addon_beside_exe ? Run::ByHand : Run::Off;
		return armed ? Run::FromProfile : Run::Off;
	}

	inline const char *run_name(Run r)
	{
		switch (r)
		{
		case Run::Off:
			return "off";
		case Run::ByHand:
			return "by-hand";
		case Run::FromProfile:
			return "from-profile";
		}
		return "?";
	}
}
