#pragma once
// Live tuning for a check in a running game with no hand on ReShade's overlay: while `astra-tune.ini` lies beside the
// add-on's log, each change to it sets the uniforms of AstraPassthrough.fx it names (`DebugView=3`, `JitterSign=1,-1`)
// and keeps them over reloads; a change to the effect file itself reloads the effect; `retrace=<anything new>` logs the
// upscaler's next events again (upscaler.h); `EdgeRoom=1` draws her no wider than the screen (link.h). Without that
// file nothing of this runs but one file check a quarter second.
#include <string>

namespace livetune
{
	/// `dir`: the folder of the add-on's log (its tune file and, under astra-reshade\Shaders, the effect it watches).
	void install(const std::wstring &dir);
}
