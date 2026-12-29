#pragma once
// process_end: the module's entry point, so that a game's end does not destroy the module's C++ statics. Include it in
// exactly one .cpp of a DLL - the one with DllMain.
//
// At ExitProcess Windows ends every other thread first and then sends DLL_PROCESS_DETACH (reserved != nullptr). The
// CRT's own entry point calls DllMain and then runs the destructors of the statics. A std::thread nobody joined ends
// the process with abort() there - and nobody could have joined it: not every game releases its device before it
// leaves (on_destroy_device never comes), and in DllMain a join is too late. The Witcher 3, Satisfactory and
// Astroneer all closed with a crash report naming astra.addon64 this way (0xc0000409, pipe.cpp's thread).
// At the process's end there is nothing to give back: Windows takes the memory, handles and sockets. So DllMain still
// runs and the destructors do not. FreeLibrary (reserved == nullptr) goes the CRT's whole way, as before.
// tests/exit_tests.cpp ends a process both ways.
#include <windows.h>

extern "C" BOOL WINAPI _DllMainCRTStartup(HINSTANCE module, DWORD reason, LPVOID reserved); // the CRT's own
BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved);

extern "C" BOOL WINAPI AstraDllEntry(HINSTANCE module, DWORD reason, LPVOID reserved)
{
	if (reason == DLL_PROCESS_DETACH && reserved != nullptr)
		return DllMain(module, reason, reserved);
	return _DllMainCRTStartup(module, reason, reserved);
}
#pragma comment(linker, "/ENTRY:AstraDllEntry") // here, so that no build script has to know of it
