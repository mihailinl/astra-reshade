// loader.cpp - The Witcher 3's dsound.dll: the one file of Astra's beside the game's exe. As in Cyberpunk (the owner's
// choice, 2026-12-09, made for The Witcher 3 the same morning), ReShade, our add-on and the provider stay in Astra's
// profile, ${profile}/reshade/, and load ONLY on Astra's own start.
//
// The game imports dsound.dll (DirectSoundCreate8, ordinal 11) and loads it from its own folder at its start, before
// any code of its own runs. Every export of this one is forwarded to System32's dsound.dll by the linker
// (loader/gen_forwarders.py: no stub, no code); on DLL_PROCESS_ATTACH it decides once, as the Cyberpunk plugin does
// (loader/start_win.h, astra_runs): Astra's start (-AstraConfig, or a fresh play-arm.json) loads ReShade from the
// profile, which finds astra.addon64 and AstraW3.addon64 beside it as its add-ons; a plain Steam Play loads nothing
// and the game runs as without her; a ReShade with our add-on beside the exe (the hand install) carries her in any
// start; the player's own ReShade alone keeps her out (two ReShades cannot share a process). From DllMain, as the
// Unreal loader (loader/dwmapi_proxy.cpp) loads ReShade, so ReShade is in before the game makes its D3D12 device.
// What it decided: ${profile}/astra-loader.log and, for Astra's start, ${profile}/astra-loader-status.json.
// Kernel32 only; never a dialog, never the process's end: whatever happens here, the game starts.
#include "../../../../loader/start_win.h"
#include "dsound_forwarders.h" // generated into the build folder (build-win.ps1)

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH)
	{
		DisableThreadLibraryCalls(self);
		try
		{
			start_win::astra_runs("AstraW3 loader");
		}
		catch (...)
		{
		}
	}
	return TRUE;
}
