#pragma once
// The game's upscaler's jitter (upscaler_rules.h says why): the game executable's imports of the upscalers'
// per-frame calls are pointed at this add-on, which keeps the jitter of each call and calls on to the SDK.
//   Streamline (sl.interposer.dll): slSetConstants, slEvaluateFeature - DLSS and DLAA
//   FidelityFX API (amd_fidelityfx_loader_dx12.dll): ffxDispatch - FSR 3.1 / 4
//   XeSS (libxess.dll): xessD3D12Execute
// The Witcher 3 (5.02) and Cyberpunk 2077 (2.3) import all three by name (2026-12-07). A game that loads its SDK by
// GetProcAddress instead is not seen: the effect then tests her as with no upscaler. [ASTRA] UpscalerJitter=0 in
// ReShade.ini leaves the game's imports alone.
// Read and logged too, for drawing her into the frame before the upscaler later (PRE-TAA-PLAN.md in the lane): what
// the game tags for it (slSetTag / slSetTagForFrame, tags among slEvaluateFeature's inputs: the input colour, depth,
// motion vectors - their sizes and formats), the frame constants beside the jitter, and whether the command list it
// evaluates on is one this add-on knows. Nothing of it changes a call.
#include "upscaler_rules.h"

namespace upscaler
{
	/// From DllMain: marks every Direct3D 12 command list at its creation (private data), so the one the game evaluates
	/// its upscaler on is recognised behind any wrapper.
	void register_events();
	/// Points the imports at the hooks. At the first present (the game's executable bound its imports at its start).
	void install();
	/// Puts the game's own entries back where ours still are: by DLL_PROCESS_DETACH of a FreeLibrary (ReShade unloads
	/// its add-ons with every device it drops) - an entry left pointing into an unloaded add-on crashes the game at
	/// its next frame.
	void uninstall();
	/// Once per run of the effects (each present): the jitter of the newest frame the upscaler evaluated (api kNone:
	/// none lately); `previous`, the one returned at the run before.
	upscaler_rules::Jitter at_present(upscaler_rules::Jitter *previous = nullptr);
	/// The frame matrices of the evaluation the last at_present() took the jitter of (Motion::known false: none, or not
	/// Streamline's): what her motion vectors into the upscaler are made with.
	upscaler_rules::Motion motion();
	/// Those of the evaluation that is under way, asked from inside it (her pass before the upscaler). Not known anywhere
	/// else: the newest are of a picture before there.
	upscaler_rules::Motion motion_now();
	/// Those of the picture being presented, asked at the start of its Present (she is drawn over it there): known when the
	/// game set them once for it and no upscaler took them.
	upscaler_rules::Motion motion_shown();
	/// Log the next events again, as after install (livetune's `retrace`: the first ones are a menu's).
	void retrace();
	/// One line for the overlay.
	const char *status();
}
