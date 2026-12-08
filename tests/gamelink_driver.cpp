// The add-on's Astra Link as a game runs it - src/gamelink.cpp on its own thread, the WebSocket client, the provider
// API's four calls - driven by a script, against tools/link-mock.py: tests/gamelink_mock_test.py starts the mock, runs
// this with ASTRA_LINK_FILE naming the mock's link file, and reads both sides. A Windows program (winsock).
//   gamelink_driver.exe <seconds>
// It names its integration, hands over a context before any session, waits for the session, then says
// session_started, a quiet on and off, a burst of player_hurt (more than the rate) and a new context; it prints every
// change of the link's state as "state <0|1|2> at <ms>" and stops after <seconds>.
#include "astra_provider.h"
#include "gamelink.h"
#include <windows.h>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

static std::mutex g_out;

void logf(const char *fmt, ...)
{
	std::lock_guard<std::mutex> lock(g_out);
	va_list a;
	va_start(a, fmt);
	std::printf("log: ");
	std::vprintf(fmt, a);
	std::printf("\n");
	std::fflush(stdout);
	va_end(a);
}

static void say(const char *fmt, ...)
{
	std::lock_guard<std::mutex> lock(g_out);
	va_list a;
	va_start(a, fmt);
	std::vprintf(fmt, a);
	std::printf("\n");
	std::fflush(stdout);
	va_end(a);
}

int main(int argc, char **argv)
{
	const double seconds = argc > 1 ? std::atof(argv[1]) : 10.0;
	const auto t0 = std::chrono::steady_clock::now();
	auto ms = [&] { return long(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()); };

	astra_provider_identity("astra.cyberpunk2077", "Cyberpunk 2077");
	astra_provider_link_context("{\"district\":\"watson\",\"hour\":21,\"combat\":false}");
	gamelink::start(L"", L"");

	int last = -1;
	bool started = false, quieted = false, unquieted = false, burst = false, moved = false;
	long live_at = -1;
	while (ms() < long(seconds * 1000))
	{
		const int s = astra_provider_link_state();
		if (s != last)
		{
			say("state %d at %ld", s, ms());
			last = s;
			if (s == 2 && live_at < 0)
				live_at = ms();
		}
		if (live_at >= 0)
		{
			const long since = ms() - live_at;
			if (!started && since > 100)
			{
				astra_provider_link_event("session_started", "");
				started = true;
			}
			if (!quieted && since > 300)
			{
				astra_provider_link_quiet(1);
				quieted = true;
			}
			if (!unquieted && since > 1200)
			{
				astra_provider_link_quiet(0);
				unquieted = true;
			}
			if (!burst && since > 1500)
			{
				for (int i = 0; i < 12; ++i)
					astra_provider_link_event("player_hurt", "{\"health_pct\":80}");
				burst = true;
			}
			if (!moved && since > 2000)
			{
				astra_provider_link_context("{\"district\":\"kabuki\",\"hour\":22,\"combat\":true}");
				moved = true;
			}
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	gamelink::stop();
	say("stopped at %ld, state %d", ms(), astra_provider_link_state());
	return 0;
}
