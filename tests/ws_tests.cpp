// The WebSocket client (extern/minecraft-in-death-stranding/ds/src/ws.cpp) against local peers that misbehave - one
// that accepts and never answers, one that answers and then never reads, one that answers with another subprotocol,
// one whose message never ends, one that breaks off in the middle of a message. A Windows program (winsock):
// tools/wstest.sh builds it with clang-cl and runs it under Wine (tests/run.sh); cl builds it as well. A client that
// waits without a bound hangs a test: a watchdog fails it and ends the process.
#include "ws.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "wine_test_util.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace wine_test;

/// A listening socket on 127.0.0.1, on a free port (written to `port`).
static SOCKET listen_local(int &port)
{
	const SOCKET l = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	sockaddr_in a = {};
	a.sin_family = AF_INET;
	a.sin_port = 0;
	inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
	bind(l, reinterpret_cast<sockaddr *>(&a), sizeof(a));
	int len = sizeof(a);
	getsockname(l, reinterpret_cast<sockaddr *>(&a), &len);
	port = ntohs(a.sin_port);
	listen(l, 16);
	return l;
}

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

/// A peer on 127.0.0.1 (a free port). `answer`: complete the WebSocket handshake (else never say anything) and send
/// one text message; it never reads after that.
struct Peer
{
	SOCKET listener = INVALID_SOCKET;
	int port = 0;
	bool answer = false;
	std::atomic<int> accepted{0}, gone{0}; // connections accepted; ones the client closed
	std::atomic<bool> quit{false};
	std::vector<SOCKET> held;
	std::thread thread;

	explicit Peer(bool answer_) : answer(answer_)
	{
		listener = listen_local(port);
		thread = std::thread([this] { run(); });
	}
	~Peer()
	{
		quit = true;
		closesocket(listener);
		thread.join();
		for (SOCKET s : held)
			closesocket(s);
	}
	void run()
	{
		std::vector<SOCKET> silent; // watched for the client closing them
		while (!quit)
		{
			fd_set set;
			FD_ZERO(&set);
			FD_SET(listener, &set);
			for (SOCKET s : silent)
				FD_SET(s, &set);
			timeval slice = {0, 20000};
			if (select(0, &set, nullptr, nullptr, &slice) <= 0)
				continue;
			if (FD_ISSET(listener, &set))
			{
				const SOCKET c = accept(listener, nullptr, nullptr);
				if (c == INVALID_SOCKET)
					continue;
				++accepted;
				held.push_back(c);
				if (!answer)
				{
					silent.push_back(c);
					continue;
				}
				// read the request, answer it, say hello - and never read again
				std::string req;
				char ch;
				while (req.find("\r\n\r\n") == std::string::npos && recv(c, &ch, 1, 0) == 1)
					req += ch;
				const std::string ok = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n";
				send(c, ok.data(), int(ok.size()), 0);
				const char frame[] = {char(0x81), 5, 'h', 'e', 'l', 'l', 'o'};
				send(c, frame, int(sizeof(frame)), 0);
			}
			for (size_t i = 0; i < silent.size();)
				if (FD_ISSET(silent[i], &set))
				{
					char buf[4096];
					const int n = recv(silent[i], buf, sizeof(buf), 0);
					if (n <= 0) // the client closed it
					{
						++gone;
						silent.erase(silent.begin() + std::ptrdiff_t(i));
						continue;
					}
					++i;
				}
				else
					++i;
		}
	}
};

/// A peer that serves each connection with `serve(socket, n)` (n from 1), one at a time, then closes it.
struct ScriptedPeer
{
	SOCKET listener = INVALID_SOCKET;
	int port = 0;
	std::atomic<int> accepted{0};
	std::atomic<bool> quit{false};
	std::function<void(SOCKET, int)> serve;
	std::thread thread;

	explicit ScriptedPeer(std::function<void(SOCKET, int)> f) : serve(std::move(f))
	{
		listener = listen_local(port);
		thread = std::thread([this] { run(); });
	}
	~ScriptedPeer()
	{
		quit = true;
		closesocket(listener);
		thread.join();
	}
	void run()
	{
		while (!quit)
		{
			fd_set set;
			FD_ZERO(&set);
			FD_SET(listener, &set);
			timeval slice = {0, 20000};
			if (select(0, &set, nullptr, nullptr, &slice) <= 0)
				continue;
			const SOCKET c = accept(listener, nullptr, nullptr);
			if (c == INVALID_SOCKET)
				continue;
			const int n = ++accepted;
			serve(c, n);
			closesocket(c);
		}
	}
};

/// Reads the client's request and answers 101, with `extra` header lines (each ending in \r\n).
static void answer_handshake(SOCKET c, const std::string &extra)
{
	std::string req;
	char ch;
	while (req.find("\r\n\r\n") == std::string::npos && recv(c, &ch, 1, 0) == 1)
		req += ch;
	const std::string ok = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n" + extra + "\r\n";
	send(c, ok.data(), int(ok.size()), 0);
}

/// One unmasked frame, as a server sends it; false when the client is gone.
static bool send_frame(SOCKET c, int opcode, bool fin, const std::string &payload)
{
	std::string f(1, char((fin ? 0x80 : 0) | opcode));
	const uint64_t n = payload.size();
	if (n < 126)
		f += char(n);
	else if (n < 65536)
		f += char(126), f += char(n >> 8), f += char(n & 0xFF);
	else
	{
		f += char(127);
		for (int i = 7; i >= 0; --i)
			f += char((n >> (8 * i)) & 0xFF);
	}
	f += payload;
	return send(c, f.data(), int(f.size()), 0) == int(f.size());
}

/// The client closed `c` within `ms` (it sends nothing after its handshake, so anything read is the end).
static bool client_closed_within(SOCKET c, int ms)
{
	const auto t0 = Clock::now();
	while (ms_since(t0) < ms)
	{
		fd_set set;
		FD_ZERO(&set);
		FD_SET(c, &set);
		timeval slice = {0, 20000};
		char buf[4096];
		if (select(0, &set, nullptr, nullptr, &slice) > 0 && recv(c, buf, sizeof(buf), 0) <= 0)
			return true;
	}
	return false;
}

int main()
{
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);

	// 1. a peer that accepts and never answers: stop() during the handshake returns at once (it waited forever, the
	//    socket out of stop()'s reach)
	{
		Peer peer(false);
		WsClient ws;
		ws.start("127.0.0.1", peer.port);
		CHECK(wait_for([&] { return peer.accepted.load() >= 1; }, 3000));
		Sleep(100); // inside the handshake's wait now
		const auto t0 = Clock::now();
		within(4000, "stop() during a handshake nobody answers", [&] { ws.stop(); });
		const long long took = ms_since(t0);
		std::printf("ws: stop() during an unanswered handshake took %lld ms\n", took);
		CHECK(took < 500 && !ws.connected());
	}
	// 2. ...and not stopped: the handshake is given up on after kHandshakeMs and tried again
	{
		Peer peer(false);
		WsClient ws;
		ws.start("127.0.0.1", peer.port);
		const auto t0 = Clock::now();
		CHECK(wait_for([&] { return peer.gone.load() >= 1; }, WsClient::kHandshakeMs + 2000));
		const long long gave_up = ms_since(t0);
		CHECK(wait_for([&] { return peer.accepted.load() >= 2; }, 3000));
		std::printf("ws: an unanswered handshake given up after %lld ms, tried again\n", gave_up);
		CHECK(gave_up >= WsClient::kHandshakeMs - 500 && !ws.connected());
		within(4000, "stop()", [&] { ws.stop(); });
	}
	// 3. stop() right after start() (before or while it connects), many times: never a hang
	{
		Peer peer(false);
		long long worst = 0;
		for (int i = 0; i < 40; ++i)
		{
			WsClient ws;
			ws.start("127.0.0.1", peer.port);
			if (i % 2)
				Sleep(i % 7);
			const auto t0 = Clock::now();
			within(4000, "stop() right after start()", [&] { ws.stop(); });
			worst = std::max(worst, ms_since(t0));
		}
		std::printf("ws: stop() right after start(), 40 times: worst %lld ms\n", worst);
		CHECK(worst < 500);
	}
	// 4. a peer that answers, then never reads: its message arrives; sends stop blocking (each within kSendMs and a
	//    margin) and the link is dropped instead of hanging the sender (the game's present thread)
	{
		Peer peer(true);
		WsClient ws;
		ws.start("127.0.0.1", peer.port);
		const auto t0 = Clock::now();
		while (!ws.connected() && ms_since(t0) < 3000)
			Sleep(5);
		CHECK(ws.connected());
		std::string m;
		const auto t1 = Clock::now();
		while (!ws.poll(m) && ms_since(t1) < 2000)
			Sleep(5);
		CHECK(m == "hello");
		const std::string big(64 * 1024, 'x');
		long long worst = 0;
		bool refused = false;
		within(20000, "send() to a peer that never reads", [&] {
			for (int i = 0; i < 4000 && !refused; ++i)
			{
				const auto t = Clock::now();
				refused = !ws.send(big);
				worst = std::max(worst, ms_since(t));
			}
		});
		std::printf("ws: sends to a peer that never reads: the slowest took %lld ms, then the link was dropped: %s\n", worst, refused ? "yes" : "no");
		CHECK(refused && worst < WsClient::kSendMs + 1000);
		within(4000, "stop()", [&] { ws.stop(); });
	}
	// 5. a subprotocol offered: a peer that does not answer it back exactly (none, another, a list) is not connected
	//    to, nor its message taken (RFC 6455 4.1: another program's server on Link's port - the stage B security
	//    review); one that does, whatever the case of the header's name and the spaces around its value, is
	for (const char *answer : {"", "Sec-WebSocket-Protocol: other.1\r\n", "Sec-WebSocket-Protocol: astra-link.1, x\r\n"})
	{
		ScriptedPeer peer([&](SOCKET c, int) {
			answer_handshake(c, answer);
			send_frame(c, 0x1, true, "hello");
		});
		WsClient ws;
		ws.start("127.0.0.1", peer.port, "/link", "astra-link.1");
		CHECK(wait_for([&] { return peer.accepted.load() >= 2; }, 4000)); // refused, and tried again
		std::string m;
		CHECK(ws.generation() == 0 && !ws.poll(m));
		within(4000, "stop()", [&] { ws.stop(); });
	}
	{
		ScriptedPeer peer([&](SOCKET c, int) {
			answer_handshake(c, "sec-websocket-protocol:  astra-link.1 \r\n");
			send_frame(c, 0x1, true, "hello");
			client_closed_within(c, 3000);
		});
		WsClient ws;
		ws.start("127.0.0.1", peer.port, "/link", "astra-link.1");
		std::string m;
		CHECK(wait_for([&] { return ws.poll(m); }, 3000) && m == "hello" && ws.generation() >= 1);
		within(4000, "stop()", [&] { ws.stop(); });
	}
	// 6. a message that never ends (continuation frames of 16 KiB, never a final one) past the cap start() was given:
	//    the client drops the connection, and the next connection's message arrives alone - nothing of the first
	{
		std::atomic<bool> dropped{false};
		ScriptedPeer peer([&](SOCKET c, int n) {
			answer_handshake(c, "Sec-WebSocket-Protocol: astra-link.1\r\n");
			if (n == 1)
			{
				const std::string chunk(16 * 1024, 'x');
				bool ok = send_frame(c, 0x1, false, chunk);
				for (int i = 0; i < 63 && ok; ++i) // a MiB in all, never final
					ok = send_frame(c, 0x0, false, chunk);
				dropped = client_closed_within(c, 3000);
			}
			else
			{
				send_frame(c, 0x1, true, "fresh");
				client_closed_within(c, 3000);
			}
		});
		WsClient ws;
		ws.start("127.0.0.1", peer.port, "/link", "astra-link.1", 64 * 1024);
		std::string m;
		CHECK(wait_for([&] { return ws.poll(m); }, 8000));
		std::printf("ws: a message without an end past 64 KiB: dropped by the client %s; the next message %zu bytes\n", dropped ? "yes" : "no", m.size());
		CHECK(dropped && m == "fresh");
		within(4000, "stop()", [&] { ws.stop(); });
	}
	// 7. a peer that breaks off in the middle of a message (a first frame, not final, then gone): the half is not
	//    glued to the next connection's first message (it was: the welcome came malformed, and Link was off)
	{
		ScriptedPeer peer([&](SOCKET c, int n) {
			answer_handshake(c, "");
			if (n == 1)
				send_frame(c, 0x1, false, "{\"t\":\"wel");
			else
			{
				send_frame(c, 0x1, true, "whole");
				client_closed_within(c, 3000);
			}
		});
		WsClient ws;
		ws.start("127.0.0.1", peer.port);
		std::string m;
		CHECK(wait_for([&] { return ws.poll(m); }, 5000) && m == "whole");
		within(4000, "stop()", [&] { ws.stop(); });
	}
	std::printf("ws: %d checks, %d failed\n", g_checks, g_failed);
	return g_failed == 0 ? 0 : 1;
}
