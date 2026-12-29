// A game's end with a thread of the add-on still running (src/process_end.h): the process must leave with the game's own
// code. And FreeLibrary must still destroy the module's statics.
//
// One source, two programs (tools/exittest.sh; cl builds them as well): with EXIT_DLL the module - a static std::thread
// nobody joins, as pipe.cpp's is when a game leaves without releasing its device - else the host, which runs itself as
// the game. Without process_end.h in the module the game's end is abort(): 0xc0000409, not 42.
#include <windows.h>
#include <cstdio>
#include <string>
#include <thread>

#ifdef EXIT_DLL
#ifndef EXIT_WITHOUT
#include "process_end.h"
#endif

namespace
{
	std::thread g_thread;
	int *g_destroyed = nullptr;
	struct Static
	{
		~Static()
		{
			if (g_destroyed != nullptr)
				*g_destroyed = 1;
		}
	} g_static;
}

extern "C" __declspec(dllexport) void leave_a_thread()
{
	g_thread = std::thread([] { Sleep(INFINITE); });
}

extern "C" __declspec(dllexport) void tell_when_destroyed(int *flag)
{
	g_destroyed = flag;
}

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID)
{
	return TRUE;
}
#else
namespace
{
	int g_failed = 0;

	void check(bool ok, const char *what)
	{
		std::printf("%s: %s\n", ok ? "ok" : "FAIL", what);
		g_failed += !ok;
	}

	template <class F>
	F entry(HMODULE m, const char *name)
	{
		return m != nullptr ? reinterpret_cast<F>(GetProcAddress(m, name)) : nullptr;
	}

	/// The game: the module loaded, its thread started, then ExitProcess with everything still in place.
	int game()
	{
		SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
		const auto start = entry<void (*)()>(LoadLibraryW(L"exit_module.dll"), "leave_a_thread");
		if (start == nullptr)
			return 1;
		start();
		ExitProcess(42);
	}
}

int main(int argc, char **)
{
	if (argc > 1)
		return game();
	wchar_t me[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, me, MAX_PATH);
	std::wstring line = L"\"" + std::wstring(me) + L"\" game";
	STARTUPINFOW si = {sizeof(si)};
	PROCESS_INFORMATION pi = {};
	DWORD code = 0;
	if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
	{
		if (WaitForSingleObject(pi.hProcess, 30000) != WAIT_OBJECT_0)
			TerminateProcess(pi.hProcess, 2);
		WaitForSingleObject(pi.hProcess, INFINITE);
		GetExitCodeProcess(pi.hProcess, &code);
	}
	std::printf("the game left with 0x%lx\n", code);
	check(code == 42, "a game that leaves with the module's thread running leaves with its own code");

	int destroyed = 0;
	HMODULE m = LoadLibraryW(L"exit_module.dll");
	if (const auto tell = entry<void (*)(int *)>(m, "tell_when_destroyed"))
		tell(&destroyed);
	if (m != nullptr)
		FreeLibrary(m);
	check(destroyed == 1, "FreeLibrary destroys the module's statics");
	return g_failed != 0;
}
#endif
