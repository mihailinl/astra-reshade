#include "gamelink.h"
#include "gamelink_rules.h"
#include "log.h"
#include "provider.h"
#include "ws.h"
#include <windows.h>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace gamelink
{
	namespace
	{
		using gamelink_rules::LinkFile;
		using gamelink_rules::Session;

		std::mutex g_lock; // the session's creation and the thread's start/stop
		std::unique_ptr<Session> g_session; // made once, kept across devices (its resume token survives a device recreate)
		std::wstring g_profile, g_settingsDir;
		std::thread g_thread;
		std::atomic<bool> g_stop{false};
		std::atomic<bool> g_noFile{false}; // looked, found none: Link is off for this process
		std::wstring g_filePath;
		// the provider's newest context and quiet from before the session was made (under g_lock)
		std::optional<std::string> g_pendingContext;
		int g_pendingQuiet = -1;

		int64_t now_ms()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}
		int64_t unix_ms()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		}

		bool exists(const std::wstring &p)
		{
			const DWORD a = GetFileAttributesW(p.c_str());
			return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
		}

		/// Where the link file is (link-v1.md §2): ASTRA_LINK_FILE when Astra started the game itself and it names a
		/// file, else link\astra-link.json in the profile (launcher 0.6.1 and later), else at the profile's root (0.6.0);
		/// each of the two profile guesses in turn. "" when none is there.
		std::wstring locate()
		{
			wchar_t v[1024] = L"";
			const DWORD n = GetEnvironmentVariableW(L"ASTRA_LINK_FILE", v, 1024);
			if (n > 0 && n < 1024 && exists(v))
				return v;
			for (const std::wstring *dir : {&g_profile, &g_settingsDir})
			{
				if (dir->empty())
					continue;
				if (exists(*dir + L"link\\astra-link.json"))
					return *dir + L"link\\astra-link.json";
				if (exists(*dir + L"astra-link.json"))
					return *dir + L"astra-link.json";
			}
			return std::wstring();
		}

		/// The file's text, opened shared for writing and deleting and closed at once: a new Play replaces it (a rename
		/// over it), which Windows refuses while it is held open without those - the reader must never be in the way.
		bool read_text(const std::wstring &path, std::string &out)
		{
			out.clear();
			const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
				FILE_ATTRIBUTE_NORMAL, nullptr);
			if (h == INVALID_HANDLE_VALUE)
				return false;
			char buf[gamelink_rules::kMaxFileBytes + 1];
			DWORD got = 0;
			const BOOL ok = ReadFile(h, buf, DWORD(sizeof buf), &got, nullptr);
			CloseHandle(h);
			if (!ok)
				return false;
			out.assign(buf, got); // more than kMaxFileBytes: read_link_file refuses it
			if (out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF && static_cast<unsigned char>(out[1]) == 0xBB &&
				static_cast<unsigned char>(out[2]) == 0xBF)
				out.erase(0, 3);
			return true;
		}

		std::string narrow(const std::wstring &w)
		{
			if (w.empty())
				return std::string();
			const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
			std::string s(size_t(n > 0 ? n : 0), '\0');
			if (n > 0)
				WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), s.data(), n, nullptr, nullptr);
			return s;
		}

		/// The link file, read and checked for the session's integration; false (and why, logged) when unusable.
		bool read_file(Session &s, LinkFile &out)
		{
			const std::wstring path = locate();
			if (path.empty())
				return false;
			std::string text, why;
			if (!read_text(path, text))
			{
				logf("Astra Link: the link file %s cannot be read", narrow(path).c_str());
				return false;
			}
			if (!gamelink_rules::read_link_file(text, s.integration(), unix_ms(), out, why))
			{
				logf("Astra Link: the link file %s is not used: %s", narrow(path).c_str(), why.c_str());
				return false;
			}
			g_filePath = path;
			return true;
		}

		void sleep_ms(int ms)
		{
			for (int waited = 0; waited < ms && !g_stop; waited += 50)
				std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}

		void run()
		{
			// 1. the provider names its integration (it may start after the add-on), then the file is looked for once
			Session *s = nullptr;
			while (!g_stop && s == nullptr)
			{
				{
					std::lock_guard<std::mutex> lock(g_lock);
					s = g_session.get();
				}
				if (s != nullptr)
					break;
				std::string integration, game;
				provider::state().identity(integration, game);
				if (integration.empty())
				{
					sleep_ms(500);
					continue;
				}
				auto made = std::make_unique<Session>(integration, "astra-reshade", [](const std::string &line) { logf("%s", line.c_str()); });
				LinkFile f;
				if (!read_file(*made, f))
				{
					g_noFile = true;
					logf("Astra Link: no link file for %s (a game started outside Astra, or not from its catalogue): Link is off",
						integration.c_str());
					return;
				}
				made->set_file(f);
				logf("Astra Link: link file %s for %s, Astra at 127.0.0.1:%d%s", narrow(g_filePath).c_str(), integration.c_str(), f.port,
					f.path.c_str());
				std::lock_guard<std::mutex> lock(g_lock);
				// what the provider said before there was a session (it starts before the file is found): its newest
				if (g_pendingContext)
					made->context(*g_pendingContext);
				if (g_pendingQuiet >= 0)
					made->quiet(g_pendingQuiet != 0);
				g_pendingContext.reset();
				g_pendingQuiet = -1;
				g_session = std::move(made);
				s = g_session.get();
			}
			if (s == nullptr || s->over())
				return;

			// 2. the socket: a hello at every connection, the daemon's messages in, what is due out
			LinkFile f = s->file();
			WsClient ws;
			ws.start(f.host.c_str(), f.port, f.path.c_str(), gamelink_rules::kSubprotocol, gamelink_rules::kMaxMessageBytes);
			int generation = 0;
			bool open = false;
			while (!g_stop && !s->over())
			{
				// what came first goes first: an `end` the daemon sent before it closed must be read before a reconnect
				// says hello again (the client reconnects at once)
				std::string m;
				while (ws.poll(m))
					s->on_text(m, now_ms());
				if (s->over())
					break;
				if (ws.generation() != generation)
				{
					if (open)
						s->on_close(); // dropped and reconnected between two looks
					generation = ws.generation();
					if (s->needs_new_file())
					{
						LinkFile again;
						if (read_file(*s, again))
						{
							s->set_file(again);
							if (again.port != f.port || again.path != f.path)
							{
								// a new Play named another socket: connect there
								f = again;
								ws.stop();
								generation = ws.generation(); // the client's count goes on: the hello waits for a connection
								ws.start(f.host.c_str(), f.port, f.path.c_str(), gamelink_rules::kSubprotocol, gamelink_rules::kMaxMessageBytes);
								open = false;
								continue;
							}
						}
					}
					const std::string hello = s->on_open(now_ms(), unix_ms());
					if (hello.empty())
						break; // nothing to say hello with: the session is over (logged)
					open = ws.send(hello);
					if (!open)
						s->on_close();
				}
				else if (open && !ws.connected())
				{
					open = false;
					s->on_close();
				}
				if (open && s->should_drop(now_ms()))
				{
					logf("Astra Link: no answer to hello in time");
					ws.stop();
					s->on_close();
					open = false;
					// the client's count goes on across a restart (taken after its thread is joined, before a new
					// connection can count): a hello at 0 went out on no socket and spent a resume try (the stage B review)
					generation = ws.generation();
					ws.start(f.host.c_str(), f.port, f.path.c_str(), gamelink_rules::kSubprotocol, gamelink_rules::kMaxMessageBytes);
					continue;
				}
				if (open)
					for (const std::string &out : s->take_outgoing(now_ms()))
						if (!ws.send(out))
							break; // the socket closed: the next look sees it
				sleep_ms(50);
			}
			ws.stop();
			if (open)
				s->on_close();
		}
	}

	void start(const std::wstring &profile_dir, const std::wstring &settings_dir)
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (g_thread.joinable() || g_noFile)
			return;
		if (g_session != nullptr && g_session->over())
			return;
		g_profile = profile_dir;
		g_settingsDir = settings_dir;
		g_stop = false;
		g_thread = std::thread(run);
	}

	void stop()
	{
		std::thread t;
		{
			std::lock_guard<std::mutex> lock(g_lock);
			g_stop = true;
			t = std::move(g_thread);
		}
		if (t.joinable())
			t.join();
	}

	namespace
	{
		Session *session()
		{
			std::lock_guard<std::mutex> lock(g_lock);
			return g_session.get(); // never freed once made: safe to use outside the lock
		}
	}

	void context(const char *json)
	{
		const std::string v = json != nullptr ? json : "";
		Session *s;
		{
			std::lock_guard<std::mutex> lock(g_lock);
			s = g_session.get();
			if (s == nullptr)
			{
				if (!g_noFile && v.size() <= gamelink_rules::kMaxContextBytes)
					g_pendingContext = v; // checked when the session takes it
				return;
			}
		}
		s->context(v);
	}

	void event(const char *word, const char *json)
	{
		if (Session *s = session(); s != nullptr && word != nullptr)
			s->event(word, json != nullptr ? json : "", now_ms());
	}

	void quiet(int on)
	{
		Session *s;
		{
			std::lock_guard<std::mutex> lock(g_lock);
			s = g_session.get();
			if (s == nullptr)
			{
				g_pendingQuiet = on != 0 ? 1 : 0;
				return;
			}
		}
		s->quiet(on != 0);
	}

	int state()
	{
		Session *s = session();
		if (s == nullptr || s->over())
			return 0;
		return s->live() ? 2 : 1;
	}

	std::string status()
	{
		if (g_noFile)
			return "off (no link file: a game started outside Astra, or not from its catalogue)";
		Session *s = session();
		if (s == nullptr)
			return "waiting for the provider's integration";
		return s->state();
	}
}
