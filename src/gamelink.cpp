#include "gamelink.h"
#include "gamelink_rules.h"
#include "log.h"
#include "provider.h"
#include "ws.h"
#include <windows.h>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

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
		// the provider's newest context, quiet, tools and world from before the session was made (under g_lock): the
		// session takes them when it is made (take_pending)
		struct Pending
		{
			std::optional<std::string> context;
			std::optional<bool> quiet, world;
			std::optional<std::vector<std::string>> tools;
		} g_pending;

		void take_pending(Session &made)
		{
			if (g_pending.context)
				made.context(*g_pending.context);
			if (g_pending.quiet)
				made.quiet(*g_pending.quiet);
			if (g_pending.tools)
				made.tools(*g_pending.tools);
			if (g_pending.world)
				made.world(*g_pending.world);
			g_pending = Pending();
		}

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
				take_pending(*made);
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

		/// `v` to the session through `to`; while none is made yet, kept in `pending` (the newest one; only when
		/// `keep` says so, under g_lock) for the session to take when it is made.
		template <class T, class To, class Keep>
		void give(std::optional<T> &pending, T v, To to, Keep keep)
		{
			Session *s;
			{
				std::lock_guard<std::mutex> lock(g_lock);
				s = g_session.get();
				if (s == nullptr)
				{
					if (keep(v))
						pending = std::move(v);
					return;
				}
			}
			to(*s, v);
		}
		template <class T, class To>
		void give(std::optional<T> &pending, T v, To to)
		{
			give(pending, std::move(v), to, [](const T &) { return true; });
		}
	}

	void context(const char *json)
	{
		give(g_pending.context, std::string(json != nullptr ? json : ""), [](Session &s, const std::string &v) { s.context(v); },
			[](const std::string &v) { return !g_noFile && v.size() <= gamelink_rules::kMaxContextBytes; }); // checked when taken
	}

	void event(const char *word, const char *json)
	{
		if (Session *s = session(); s != nullptr && word != nullptr)
			s->event(word, json != nullptr ? json : "", now_ms());
	}

	void quiet(int on)
	{
		give(g_pending.quiet, on != 0, [](Session &s, bool v) { s.quiet(v); });
	}

	void tools(const char *names)
	{
		// "money, time where": any run of commas and blanks parts two names
		std::vector<std::string> list;
		std::string n;
		for (const char *p = names != nullptr ? names : "";; ++p)
		{
			if (*p == '\0' || *p == ',' || *p == ' ' || *p == '\t')
			{
				if (!n.empty() && list.size() < 64)
					list.push_back(n);
				n.clear();
				if (*p == '\0')
					break;
			}
			else if (n.size() <= 32)
				n += *p; // a longer one is not a tool name: kept just long enough for the session to refuse it
		}
		give(g_pending.tools, std::move(list), [](Session &s, const std::vector<std::string> &v) { s.tools(v); });
	}

	namespace
	{
		/// `v` into `to` (`size` bytes, the NUL included): false when it does not fit.
		bool copy_out(const std::string &v, char *to, int size)
		{
			if (to == nullptr || size <= 0 || v.size() >= size_t(size))
				return false;
			memcpy(to, v.c_str(), v.size() + 1);
			return true;
		}
	}

	int take_call(char *id, int id_size, char *tool, int tool_size, char *args, int args_size)
	{
		Session *s = session();
		if (s == nullptr)
			return 0;
		gamelink_rules::Call c;
		while (s->take_call(c, now_ms()))
		{
			if (copy_out(c.id, id, id_size) && copy_out(c.tool, tool, tool_size) && copy_out(c.args, args, args_size))
				return 1;
			// the provider's buffers are too small for this one: answered for it, and the next one tried
			logf("Astra Link: a call for '%s' does not fit the provider's buffers (args %u bytes): answered failed", c.tool.c_str(),
				unsigned(c.args.size()));
			s->result(c.id, false, "failed", now_ms());
		}
		return 0;
	}

	void result(const char *id, int ok, const char *json)
	{
		if (Session *s = session(); s != nullptr && id != nullptr)
			s->result(id, ok != 0, json != nullptr ? json : "", now_ms());
	}

	void world(int alone)
	{
		give(g_pending.world, alone != 0, [](Session &s, bool v) { s.world(v); });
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
