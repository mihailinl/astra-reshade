// The device-recreate gap (a game destroys its D3D device and makes a new one in the same process - DS2/Decima
// does this once at start-up, as a normal reload): does the add-on's link to Astra's engine, and the provider
// pipe, come back for the NEW device?
//
// main.cpp's on_present/on_destroy_device glue needs a live ReShade host and a D3D device to drive directly (out
// of reach here - no live game run in this lane), but the restart it performs is exactly one call each:
// pipeserver::stop()+enginelink::stop() when the device that started them is destroyed (on_destroy_device), then
// pipeserver::start()+enginelink::start() again on the next present (on_present's `!g_started`). This test drives
// THAT - stop() then start() again, twice over, standing in for "device A's last present -> destroy_device(A) ->
// init_device(B) -> device B's first present" - against the real link.cpp/pipe.cpp/ws.cpp, with layer.cpp (GPU
// resources; not exercised by the link at all) replaced by tests/layer_stub.cpp.
//
// A Windows program (winsock + named pipes): tools/relinktest.sh builds it with clang-cl and runs it under Wine
// (tests/run.sh), the same way as tests/ws_tests.cpp.
#include "ws.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "layer.h"
#include "link.h"
#include "pipe.h"
#include "provider.h"
#include "wine_test_util.h"
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef ASTRA_TEST_PIPE
#error an open game may hold the add-on's own pipe: build this with ASTRA_TEST_PIPE
#endif

using namespace wine_test;

static int g_failed = 0, g_checks = 0;
#define CHECK(x)                                                                                                                                     \
	do                                                                                                                                               \
	{                                                                                                                                                \
		++g_checks;                                                                                                                                  \
		if (!(x))                                                                                                                                    \
		{                                                                                                                                            \
			++g_failed;                                                                                                                              \
			std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x);                                                                                 \
		}                                                                                                                                            \
	} while (0)

void logf(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	std::vprintf(fmt, args);
	va_end(args);
	std::putchar('\n');
}

namespace
{
	bool recv_exact(SOCKET s, void *buf, size_t n, const std::atomic<bool> &quit)
	{
		char *p = static_cast<char *>(buf);
		size_t left = n;
		while (left > 0)
		{
			if (quit)
				return false;
			fd_set set;
			FD_ZERO(&set);
			FD_SET(s, &set);
			timeval slice = {0, 50000};
			const int r = select(0, &set, nullptr, nullptr, &slice);
			if (r < 0)
				return false;
			if (r == 0)
				continue;
			const int got = recv(s, p, int(left), 0);
			if (got <= 0)
				return false;
			p += got;
			left -= size_t(got);
		}
		return true;
	}

	/// A text frame from the client (masked: RFC 6455 requires it client -> server). False: closed or malformed.
	bool recv_text(SOCKET s, std::string &out, const std::atomic<bool> &quit)
	{
		unsigned char head[2];
		if (!recv_exact(s, head, 2, quit))
			return false;
		const int opcode = head[0] & 0x0F;
		if (opcode == 0x8) // close
			return false;
		uint64_t len = head[1] & 0x7F;
		const bool masked = (head[1] & 0x80) != 0;
		if (len == 126)
		{
			unsigned char ext[2];
			if (!recv_exact(s, ext, 2, quit))
				return false;
			len = (uint64_t(ext[0]) << 8) | ext[1];
		}
		else if (len == 127)
		{
			unsigned char ext[8];
			if (!recv_exact(s, ext, 8, quit))
				return false;
			len = 0;
			for (int i = 0; i < 8; ++i)
				len = (len << 8) | ext[i];
		}
		unsigned char mask[4] = {};
		if (masked && !recv_exact(s, mask, 4, quit))
			return false;
		out.assign(size_t(len), '\0');
		if (len > 0 && !recv_exact(s, out.data(), out.size(), quit))
			return false;
		if (masked)
			for (size_t i = 0; i < out.size(); ++i)
				out[i] ^= char(mask[i % 4]);
		return opcode == 0x1 || opcode == 0x0;
	}

	/// An unmasked frame to the client (RFC 6455: server -> client frames are not masked).
	void send_text(SOCKET s, const std::string &text)
	{
		std::vector<char> frame;
		frame.push_back(char(0x81));
		if (text.size() < 126)
			frame.push_back(char(text.size()));
		else
		{
			frame.push_back(char(126));
			frame.push_back(char((text.size() >> 8) & 0xFF));
			frame.push_back(char(text.size() & 0xFF));
		}
		frame.insert(frame.end(), text.begin(), text.end());
		send(s, frame.data(), int(frame.size()), 0);
	}

	/// A stand-in for Astra's engine: completes the WebSocket handshake, answers every hello with its own (naming
	/// a different ring each connection, so a test can tell the SECOND connection's reply from the first's), and
	/// counts connections and hellos separately - proof that a reconnect is a REAL new connection with its own
	/// hello, not the add-on just believing an old one is still good.
	struct FakeEngine
	{
		SOCKET listener = INVALID_SOCKET;
		int port = 0;
		std::atomic<bool> quit{false};
		std::atomic<int> accepted{0};
		std::atomic<int> hellos{0};
		std::thread acceptThread;
		std::vector<std::thread> connThreads;
		std::mutex connLock;
		std::string caps;                 // its hello reply's, inside the brackets
		std::string more;                 // ...and after them
		std::string hello;                // the last hello it was sent (connLock)
		std::vector<std::string> avatars; // the placements it was sent since (connLock)
		std::string light;                // the last light it was sent (connLock)
		SOCKET last = INVALID_SOCKET;     // the connection it answered last (connLock)

		void say(const char *text)
		{
			std::lock_guard<std::mutex> lock(connLock);
			send_text(last, text);
		}

		FakeEngine()
		{
			listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
			sockaddr_in a = {};
			a.sin_family = AF_INET;
			inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
			bind(listener, reinterpret_cast<sockaddr *>(&a), sizeof(a));
			int len = sizeof(a);
			getsockname(listener, reinterpret_cast<sockaddr *>(&a), &len);
			port = ntohs(a.sin_port);
			listen(listener, 8);
			acceptThread = std::thread([this] { accept_loop(); });
		}
		~FakeEngine()
		{
			quit = true;
			closesocket(listener);
			if (acceptThread.joinable())
				acceptThread.join();
			std::lock_guard<std::mutex> lock(connLock);
			for (std::thread &t : connThreads)
				if (t.joinable())
					t.join();
		}

		void accept_loop()
		{
			while (!quit)
			{
				fd_set set;
				FD_ZERO(&set);
				FD_SET(listener, &set);
				timeval slice = {0, 50000};
				if (select(0, &set, nullptr, nullptr, &slice) <= 0)
					continue;
				const SOCKET c = accept(listener, nullptr, nullptr);
				if (c == INVALID_SOCKET)
					continue;
				const int generation = ++accepted;
				std::lock_guard<std::mutex> lock(connLock);
				connThreads.emplace_back([this, c, generation] { serve(c, generation); });
			}
		}

		void serve(SOCKET c, int generation)
		{
			std::string req;
			char ch;
			while (req.find("\r\n\r\n") == std::string::npos)
			{
				if (!recv_exact(c, &ch, 1, quit))
				{
					closesocket(c);
					return;
				}
				req += ch;
			}
			const std::string ok = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n";
			send(c, ok.data(), int(ok.size()), 0);
			while (!quit)
			{
				std::string m;
				if (!recv_text(c, m, quit))
					break;
				if (m.rfind("{\"t\":\"hello\"", 0) == 0)
				{
					++hellos;
					char reply[160];
					std::snprintf(reply, sizeof(reply), "{\"t\":\"hello\",\"shm\":\"ring-%d\",\"caps\":[%s]%s}", generation, caps.empty() && generation == 1 ? "\"rest\",\"player_back\"" : caps.c_str(),
						more.c_str());
					std::lock_guard<std::mutex> lock(connLock);
					hello = m;
					last = c;
					send_text(c, reply);
				}
				else if (m.rfind("{\"t\":\"avatar\"", 0) == 0)
				{
					std::lock_guard<std::mutex> lock(connLock);
					avatars.push_back(m);
				}
				else if (m.rfind("{\"t\":\"light\"", 0) == 0)
				{
					std::lock_guard<std::mutex> lock(connLock);
					light = m;
				}
			}
			closesocket(c);
		}
	};
}

namespace layer
{
	// test_*: defined in tests/layer_stub.cpp, not declared in layer.h.
	unsigned long long test_map_count();
	std::string test_last_where();
	float test_engine_dark();
	void test_picture_read(bool yes);
}

/// 0.2.3: the hello was already gated on a provider camera (test_engine_relink's comment below); the SOCKET
/// itself must be too - the engine closes an unauthorised connection it got no hello from in time, and that
/// refusal would grow enginelink's own back-off for OUR silence while nothing has sent a camera yet (the
/// owner's GTA III DE live evidence, 2026-10-19: UE4SS's AstraUE found no Pawn and sent nothing; the add-on's
/// log showed the socket already refused, backing off 2 -> 4 -> 8 -> 16 -> 30 s, before her first camera ever
/// could have arrived). Driven FIRST in main(), before test_engine_relink() puts a camera into
/// provider::state() - a process-wide singleton nothing in this binary ever resets.
static void test_link_waits_for_camera_before_opening_the_socket()
{
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
	FakeEngine engine;

	enginelink::start(engine.port, "");
	// half a second of frames with no camera yet: the socket must stay untouched (no TCP accept at the fake
	// engine, no back-off growth - there is nothing for the engine to have refused)
	within(2000, "camera gate: waits with no camera", [&] {
		wait_for([&] { enginelink::frame(1920, 1080); return false; }, 500);
	});
	CHECK(engine.accepted.load() == 0);
	CHECK(!enginelink::connected());
	CHECK(engine.hellos.load() == 0);
	std::printf("camera gate: half a second of waiting opened no socket (%d TCP accept(s), %d hello(s))\n", engine.accepted.load(),
		engine.hellos.load());

	// her first camera line (any provider's, pipe or in-process - this test's own push stands in)
	provider::Camera seen{};
	seen.fwd[2] = -1.0f;
	seen.up[1] = 1.0f;
	seen.fov_deg = 60.0f;
	seen.near_m = 0.1f;
	provider::state().cameras.push(seen);

	// the very next frame opens the socket and says hello - no back-off wait, since nothing was ever refused
	within(2000, "camera gate: connects within one frame of the first camera", [&] {
		CHECK(wait_for(
			[&] {
				enginelink::frame(1920, 1080);
				return enginelink::stats().answered;
			},
			1800));
	});
	CHECK(engine.accepted.load() == 1);
	CHECK(engine.hellos.load() == 1);
	std::printf("camera gate: connected and said hello right after the first camera (%d connection(s), %d hello(s))\n", engine.accepted.load(),
		engine.hellos.load());

	within(4000, "enginelink::stop() after the camera-gate test", [] { enginelink::stop(); });
}

/// Device A's present loop starts the link; device A is destroyed (enginelink::stop(), as on_destroy_device
/// does); device B's first present starts it again (enginelink::start(), as on_present's `!g_started` does). If
/// the gap named in the brief is real, the second half never reconnects: no new TCP connection, no second hello,
/// the ring never re-mapped for device B.
static void test_engine_relink()
{
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
	FakeEngine engine;

	// link.cpp's hello is gated on a provider camera having arrived at least once (never claim her for a game
	// nothing can show a picture of - core_tests.cpp's test_link_waits_for_a_provider_camera_before_hello): this
	// test's own in-process push stands in for AstraUE's (or any provider's) first camera line. provider::state()
	// is a process-wide singleton the device recreate never resets, so one push here covers both device A and B.
	provider::Camera seen{};
	seen.fwd[2] = -1.0f;
	seen.up[1] = 1.0f;
	seen.fov_deg = 60.0f;
	seen.near_m = 0.1f;
	provider::state().cameras.push(seen);
	// layer::test_map_count() is process-wide too (layer_stub.cpp) - a baseline, not the test's own first map,
	// since test_link_waits_for_camera_before_opening_the_socket (run first in main()) already mapped one ring.
	const unsigned long long map_before = layer::test_map_count();

	// enginelink::frame() is what a present calls (main.cpp's begin_frame, once per presented frame) - it is the
	// only place a hello is sent. Driven from this (the test's single) thread, exactly as one present thread
	// would drive it for every present of either device - never concurrently with start()/stop() themselves.
	const auto pump_until_answered = [&](int limit_ms) {
		return wait_for(
			[&] {
				enginelink::frame(1920, 1080);
				return enginelink::stats().answered;
			},
			limit_ms);
	};

	// The sign that this engine takes the rests (engine 1 does, engine 2 does not), as a mod at the pipe looks for it.
	const auto there = [](const wchar_t *sign) {
		const HANDLE h = CreateFileW(sign, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (h != INVALID_HANDLE_VALUE)
			CloseHandle(h);
		return h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_NOT_FOUND;
	};
	const auto rests = [&] { return there(ASTRA_PROVIDER_PIPE L"-rests") && there(ASTRA_PROVIDER_PIPE L"-player-back"); };
	const auto neither = [&] { return !there(ASTRA_PROVIDER_PIPE L"-rests") && !there(ASTRA_PROVIDER_PIPE L"-player-back"); };
	CHECK(neither());

	// --- device A: on_present's first call for it (g_started false -> true) ---
	enginelink::start(engine.port, "");
	within(4000, "device A links", [&] { CHECK(pump_until_answered(3500)); });
	CHECK(engine.accepted.load() == 1);
	CHECK(engine.hellos.load() == 1);
	CHECK(layer::test_map_count() == map_before + 1);
	CHECK(layer::test_last_where() == "ring-1");
	CHECK(rests() && rests()); // there, and there again after someone looked
	std::printf("relink: device A linked (%d connection(s), %d hello(s), ring mapped at %s)\n", engine.accepted.load(), engine.hellos.load(),
		layer::test_last_where().c_str());

	// --- device A destroyed: on_destroy_device(deviceA) ---
	within(4000, "enginelink::stop() for device A", [] { enginelink::stop(); });
	CHECK(!enginelink::connected());
	CHECK(neither());

	// --- device B: on_present's first call for it (g_started false again -> true) ---
	enginelink::start(engine.port, "");
	within(6000, "device B relinks", [&] { CHECK(pump_until_answered(5500)); });
	CHECK(engine.accepted.load() == 2); // a REAL new TCP connection, not the old one believed still good
	CHECK(engine.hellos.load() == 2);   // device B's own hello, not device A's reused
	CHECK(layer::test_map_count() == map_before + 2);
	CHECK(neither());
	CHECK(layer::test_last_where() == "ring-2"); // the ring was re-mapped for the new connection's reply
	std::printf("relink: device B relinked (%d connection(s), %d hello(s), ring remapped at %s)\n", engine.accepted.load(), engine.hellos.load(),
		layer::test_last_where().c_str());

	within(4000, "enginelink::stop() for device B", [] { enginelink::stop(); });
}

/// The same shape for the provider pipe (\\.\pipe\astra-provider, pipe.cpp): pipeserver::stop() when the device
/// goes, pipeserver::start() again for the next one. A provider's identity line proves end to end that BOTH
/// pipe sessions' bytes actually reached provider::state(), not just that CreateFile succeeded.
static void test_pipe_relink()
{
	const wchar_t *name = ASTRA_PROVIDER_PIPE;

	pipeserver::start();
	HANDLE h1 = INVALID_HANDLE_VALUE;
	CHECK(wait_for(
		[&] {
			h1 = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
			return h1 != INVALID_HANDLE_VALUE;
		},
		3000));
	CHECK(h1 != INVALID_HANDLE_VALUE);
	{
		const char line[] = "I test1 Game1\n";
		DWORD written = 0;
		WriteFile(h1, line, DWORD(sizeof(line) - 1), &written, nullptr);
	}
	std::string integ, game;
	CHECK(wait_for(
		[&] {
			provider::state().identity(integ, game);
			return integ == "test1";
		},
		2000));
	CHECK(game == "Game1");
	std::printf("relink: pipe session 1 reached the provider (identity %s/%s)\n", integ.c_str(), game.c_str());
	CloseHandle(h1);

	within(4000, "pipeserver::stop() for device A", [] { pipeserver::stop(); });
	CHECK(!pipeserver::stats().connected);

	pipeserver::start();
	HANDLE h2 = INVALID_HANDLE_VALUE;
	const bool reconnected = wait_for(
		[&] {
			h2 = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
			return h2 != INVALID_HANDLE_VALUE;
		},
		3000);
	CHECK(reconnected);
	CHECK(h2 != INVALID_HANDLE_VALUE);
	{
		const char line[] = "I test2 Game2\n";
		DWORD written = 0;
		WriteFile(h2, line, DWORD(sizeof(line) - 1), &written, nullptr);
	}
	CHECK(wait_for(
		[&] {
			provider::state().identity(integ, game);
			return integ == "test2";
		},
		2000));
	CHECK(game == "Game2");
	std::printf("relink: pipe session 2 reached the provider (identity %s/%s)\n", integ.c_str(), game.c_str());
	CloseHandle(h2);

	within(4000, "pipeserver::stop() for device B", [] { pipeserver::stop(); });
}

/// Where she comes back to a body (gather_rules.h), end to end: a provider on the pipe names its file, her engine says
/// where her star is, the file has it - from the floating origin back to the world - and the placement the provider
/// answers with goes out as a cut, without the speed it was never meant to have. The end, a point nobody acted on in
/// time, and an engine that does not know the word.
static void test_gather()
{
	FakeEngine engine;
	engine.caps = "\"cues\",\"carrier\"";
	char temp[MAX_PATH] = "", path[MAX_PATH] = "";
	GetTempPathA(MAX_PATH, temp);
	std::snprintf(path, sizeof(path), "%sastra-gather test %lu.txt", temp, GetCurrentProcessId());
	CloseHandle(CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
	const auto in_file = [&] {
		char text[256] = "";
		DWORD got = 0;
		const HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
		ReadFile(f, text, sizeof(text) - 1, &got, nullptr);
		CloseHandle(f);
		return std::string(text, got);
	};

	pipeserver::start();
	HANDLE pipe = INVALID_HANDLE_VALUE;
	CHECK(wait_for([&] { return (pipe = CreateFileW(ASTRA_PROVIDER_PIPE, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr)) != INVALID_HANDLE_VALUE; }, 3000));
	const auto tell = [&](const std::string &lines) {
		DWORD wrote = 0;
		WriteFile(pipe, lines.data(), DWORD(lines.size()), &wrote, nullptr);
	};
	tell("I test3 Game3\nS " + std::string(path) + "\n");
	CHECK(wait_for([&] { return provider::state().gathers.load(); }, 2000));

	unsigned long long n = 0;
	std::string before_her; // lines to go right before her next placement
	const auto play = [&](int ms, const auto &until) {
		return wait_for(
			[&] {
				char lines[256];
				std::snprintf(lines, sizeof(lines), "A 5000.5 20 -3 0 0 1 0 1 0 1 0 0 1 0 1\nC %llu 5000 21 0 0 0 -1 0 1 0 60 v 0 0.1\n", ++n);
				tell(before_her + lines);
				before_her.clear();
				Sleep(5);
				enginelink::frame(1920, 1080);
				return until();
			},
			ms);
	};
	const auto cuts = [&](size_t &all) {
		std::lock_guard<std::mutex> lock(engine.connLock);
		size_t with = 0;
		for (const std::string &a : engine.avatars)
			if (a.find("\"cut\":true") != std::string::npos)
			{
				++with;
				CHECK(a.find("\"vel\"") == std::string::npos);
			}
		all = engine.avatars.size();
		return with;
	};
	size_t all = 0;
	enginelink::start(engine.port, "");
	CHECK(play(3500, [&] { return enginelink::stats().answered && cuts(all) == 0 && all > 3; }));
	{
		std::lock_guard<std::mutex> lock(engine.connLock);
		CHECK(engine.hello.find("\"caps\":[\"gather\",\"size\"]") != std::string::npos);
	}
	CHECK(in_file().rfind("0 0 ", 0) == 0); // nowhere yet

	engine.say("{\"t\":\"gather\",\"pos\":[1.5,22.25,-4]}"); // the origin is 5000 0 -1000 by then
	CHECK(play(2000, [&] { return in_file().rfind("0 0 ", 0) != 0; }));
	unsigned first = 0, again = 0;
	int state = 0;
	double x = 0, y = 0, z = 0;
	std::string text = in_file();
	CHECK(std::sscanf(text.c_str(), "%u %d %lf %lf %lf %u", &first, &state, &x, &y, &z, &again) == 6 && first == again && first != 0 && state == 1);
	CHECK(text.size() == gather_rules::kRecord && x == 5001.5 && y == 22.25 && z == -1004.0);
	before_her = "D\n"; // she is put there
	CHECK(play(2000, [&] { return cuts(all) == 1; }));
	play(150, [] { return false; });
	CHECK(cuts(all) == 1); // once
	CHECK(play(2000, [&] { return in_file().find(" 2 ") == in_file().find(' '); })); // too old now to act on, and it lasts
	engine.say("{\"t\":\"gather\",\"pos\":null}");
	CHECK(play(2000, [&] { return in_file().rfind("0 0 ", 0) == 0; }));
	engine.say("{\"t\":\"gather\",\"pos\":[0,20,0]}");
	CHECK(play(2000, [&] { return std::sscanf(in_file().c_str(), "%u %d", &again, &state) == 2 && again == first + 1 && state == 1; })); // a new one
	enginelink::stop(); // her engine is gone
	CHECK(play(2000, [&] { return in_file().rfind("0 0 ", 0) == 0; }));

	// an engine from before the word: her placement goes as ever
	{
		std::lock_guard<std::mutex> lock(engine.connLock);
		engine.caps = "\"cues\"";
		engine.avatars.clear();
	}
	enginelink::start(engine.port, "");
	CHECK(play(3500, [&] { return enginelink::stats().answered && cuts(all) == 0 && all > 3; }));
	before_her = "D\n";
	play(200, [] { return false; });
	CHECK(cuts(all) == 0);
	enginelink::stop();
	CloseHandle(pipe);
	pipeserver::stop();
	provider::state().set_gather(nullptr, 0, 0);
	std::printf("gather: her star's place reached the provider, her new place went out as a cut\n");
}

/// Who darkens her in a dark picture: the effect, until an engine that takes the word was told what the picture shows,
/// then that engine, handed over in kHandOverMs - and the effect again with an engine that does not take it, or none that
/// takes a light at all. Never both, never neither.
static void test_who_darkens_her()
{
	FakeEngine engine;
	const auto caps = [&](const char *list) {
		std::lock_guard<std::mutex> lock(engine.connLock);
		engine.caps = list;
		engine.light.clear();
	};
	const auto light = [&] {
		std::lock_guard<std::mutex> lock(engine.connLock);
		return engine.light;
	};
	const auto play = [&](int ms, const auto &until) {
		return wait_for(
			[&] {
				provider::Camera cam{};
				cam.fwd[2] = -1.0f;
				cam.up[1] = 1.0f;
				cam.fov_deg = 60.0f;
				cam.near_m = 0.1f;
				cam.at_ms = provider::now_ms();
				provider::state().cameras.push(cam);
				provider::Avatar at{};
				at.at_ms = cam.at_ms;
				provider::state().avatar.write(at);
				Sleep(5);
				enginelink::frame(1920, 1080);
				return until();
			},
			ms);
	};
	const auto told = [&] { return light().find("\"seen\":{") != std::string::npos; };

	layer::test_picture_read(false);
	caps("\"light\",\"light.seen\"");
	enginelink::start(engine.port, "");
	CHECK(play(3500, [&] { return !light().empty(); }));
	CHECK(!told() && layer::test_engine_dark() == 0.0f); // the picture was not read yet: the effect's
	layer::test_picture_read(true);
	CHECK(play(2000, [&] { return layer::test_engine_dark() > 0.0f; }));
	CHECK(layer::test_engine_dark() < 1.0f); // not at once
	CHECK(play(2500, [&] { return layer::test_engine_dark() == 1.0f; }));
	CHECK(told());
	enginelink::engine_light() = false;
	CHECK(play(2000, [&] { return layer::test_engine_dark() == 0.0f && !told(); }));
	enginelink::engine_light() = true;
	CHECK(play(3500, [&] { return layer::test_engine_dark() == 1.0f; }));
	enginelink::stop();

	for (const char *list : {"\"light\"", "\"cues\""}) // an engine from before the word, and from before any light
	{
		caps(list);
		enginelink::start(engine.port, "");
		CHECK(play(3500, [&] { return enginelink::stats().answered; }));
		play(600, [] { return false; });
		CHECK(!told() && layer::test_engine_dark() == 0.0f);
		enginelink::stop();
		caps("\"light\",\"light.seen\"");
		enginelink::start(engine.port, ""); // and the one that takes it, before the next that does not
		// what the picture shows goes with this connection's first light: at once, no second of both or of neither
		CHECK(play(6000, [&] { return layer::test_engine_dark() > 0.0f; }));
		CHECK(layer::test_engine_dark() == 1.0f);
		CHECK(play(1000, told)); // (the engine's own thread reads it)
		enginelink::stop();
	}
	layer::test_picture_read(false);
	std::printf("light: her engine darkens her once it was told what the picture shows, the effect until then\n");
}

/// Her size in this game (size_rules.h), end to end: every placement that goes out has it exactly once - multiplied in by
/// the add-on until the provider says that it does, by the provider from then on, by the add-on again when the provider
/// is gone - from the first one of a connection, across a change, an engine lost and found, and one that has no such word.
static void test_size()
{
	FakeEngine engine;
	engine.caps = "\"cues\",\"size\"";
	engine.more = ",\"size\":0.5";
	char temp[MAX_PATH] = "", path[MAX_PATH] = "";
	GetTempPathA(MAX_PATH, temp);
	std::snprintf(path, sizeof(path), "%sastra-size test %lu.txt", temp, GetCurrentProcessId());
	CloseHandle(CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
	const auto in_file = [&] {
		char text[64] = "";
		DWORD got = 0;
		const HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
		ReadFile(f, text, sizeof(text) - 1, &got, nullptr);
		CloseHandle(f);
		unsigned a = 0, b = 0;
		float k = 0;
		return got == size_rules::kRecord && std::sscanf(text, "%u %f %u", &a, &k, &b) == 3 && a == b ? k : 0.0f;
	};
	HANDLE pipe = INVALID_HANDLE_VALUE;
	const auto connect = [&] {
		CHECK(wait_for([&] { return (pipe = CreateFileW(ASTRA_PROVIDER_PIPE, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr)) != INVALID_HANDLE_VALUE; }, 3000));
	};
	const auto tell = [&](const std::string &lines) {
		DWORD wrote = 0;
		WriteFile(pipe, lines.data(), DWORD(lines.size()), &wrote, nullptr);
	};
	unsigned long long n = 1000000;
	bool multiplies = false; // the provider, as AstraUE does it: after its first record
	const auto play = [&](int ms, const auto &until) {
		return wait_for(
			[&] {
				const float k = multiplies ? in_file() : 1.0f;
				char lines[256];
				std::snprintf(lines, sizeof(lines), "A 5000.5 20 -3 0 0 1 0 1 0 1 0 0 1 0 %.4f\nC %llu 5000 21 0 0 0 -1 0 1 0 60 v 0 0.1\n", 1.1 * k, ++n);
				tell(lines);
				Sleep(5);
				enginelink::frame(1920, 1080);
				return until();
			},
			ms);
	};
	// how many placements went out since the last look, and whether all were at `scale`
	const auto sent = [&](double scale) {
		std::lock_guard<std::mutex> lock(engine.connLock);
		char want[32];
		std::snprintf(want, sizeof(want), "\"scale\":%.3f,", scale);
		size_t good = 0;
		for (const std::string &a : engine.avatars)
		{
			if (a.find(want) != std::string::npos)
				++good;
			else
				std::printf("size: not at %.3f: %s\n", scale, a.c_str()), good = 1000000;
		}
		return good;
	};
	const auto forget = [&] {
		std::lock_guard<std::mutex> lock(engine.connLock);
		engine.avatars.clear();
	};
	const auto some = [&](double scale) {
		forget();
		CHECK(play(2000, [&] { return sent(scale) > 20; }));
		CHECK(sent(scale) < 1000000);
	};

	pipeserver::start();
	connect();
	tell("I test4 Game4\n");
	enginelink::start(engine.port, "");
	some(0.55); // the very first one too
	engine.say("{\"t\":\"size\",\"k\":2}");
	play(200, [] { return false; });
	some(2.2);
	// the provider takes it over while she is on the screen: not a placement at another size
	forget();
	tell("Z " + std::string(path) + "\n");
	CHECK(play(2000, [&] { return in_file() == 2.0f; }));
	tell("Z 1\n");
	multiplies = true;
	play(300, [] { return false; });
	CHECK(sent(2.2) > 5 && sent(2.2) < 1000000);
	engine.say("{\"t\":\"size\",\"k\":0.5}");
	CHECK(play(2000, [&] { return in_file() == 0.5f; }));
	play(100, [] { return false; });
	some(0.55);
	// her engine goes and comes back
	enginelink::stop();
	CHECK(play(2000, [&] { return in_file() == 1.0f; }));
	forget();
	enginelink::start(engine.port, "");
	CHECK(play(3500, [&] { return sent(0.55) > 20; }) && sent(0.55) < 1000000);
	// ...an engine that has no such word
	enginelink::stop();
	{
		std::lock_guard<std::mutex> lock(engine.connLock);
		engine.caps = "\"cues\"";
		engine.more.clear();
	}
	CHECK(play(2000, [&] { return in_file() == 1.0f; }));
	forget();
	enginelink::start(engine.port, "");
	CHECK(play(3500, [&] { return sent(1.1) > 20; }) && sent(1.1) < 1000000);
	enginelink::stop();
	// the provider goes; another one that never heard of it comes
	{
		std::lock_guard<std::mutex> lock(engine.connLock);
		engine.caps = "\"cues\",\"size\"";
		engine.more = ",\"size\":2";
	}
	CloseHandle(pipe);
	CHECK(wait_for([] { return !provider::state().sizes_her; }, 2000));
	multiplies = false;
	connect();
	Sleep(3200); // the last placement of the one before is stale by then
	forget();
	enginelink::start(engine.port, "");
	CHECK(play(3500, [&] { return sent(2.2) > 20; }) && sent(2.2) < 1000000);
	enginelink::stop();
	CloseHandle(pipe);
	pipeserver::stop();
	DeleteFileA(path);
	std::printf("size: every placement had it once\n");
}

int main()
{
	// a game with the add-on is open: its pipe has another name than this test's, but nothing here runs beside it
	// (looked for, never opened: an open is a provider of its own to that game)
	if (WaitNamedPipeW(L"\\\\.\\pipe\\astra-provider", 1) || GetLastError() != ERROR_FILE_NOT_FOUND)
	{
		std::printf("relink: a game with the add-on is open: not run\n");
		return 3;
	}
	test_link_waits_for_camera_before_opening_the_socket();
	test_engine_relink();
	test_pipe_relink();
	test_gather();
	test_who_darkens_her();
	test_size();
	std::printf("relink: %d checks, %d failed\n", g_checks, g_failed);
	return g_failed == 0 ? 0 : 1;
}
