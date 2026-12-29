#pragma once
// The provider API over a named pipe, for mods that cannot call native code (UE4SS Lua): a thread serves
// \\.\pipe\astra-provider (one client at a time, local only) and turns each line into the provider call it
// names (include/astra_provider.h, PIPE PROTOCOL). It reads all the time, so a writer never fills the pipe.

// The tests serve and open one of their own: the name is the machine's, and a test run beside an open game wrote its
// placements into that game.
#ifdef ASTRA_TEST_PIPE
#define ASTRA_PROVIDER_PIPE L"\\\\.\\pipe\\astra-provider-test"
#else
#define ASTRA_PROVIDER_PIPE L"\\\\.\\pipe\\astra-provider"
#endif

namespace pipeserver
{
	void start();
	/// Joins the thread (FreeLibrary only: at process exit it is already gone).
	void stop();

	struct Stats
	{
		bool serving, connected;
		unsigned long long lines, malformed, clients;
	};
	Stats stats();
}
