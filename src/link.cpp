#include "link.h"
#include "camera_pace.h"
#include "cue_rules.h"
#include "feet_rules.h"
#include "record_file.h"
#include "hello_rules.h"
#include "layer.h"
#include "light_rules.h"
#include "seen.h"
#include "log.h"
#include "outbox.h"
#include "pipe.h"
#include "provider.h"
#include "ws.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <thread>

namespace enginelink
{
	namespace
	{
		constexpr const char *kFoundation = "0.3.6";       // this add-on's version, told to the engine
		constexpr double kRebase = 1500.0;                 // move the floating origin when she is this far from it
		constexpr float kFar = 300.0f;                     // she is never far: a short depth range keeps it precise
		constexpr int64_t kStaleMs = 300;                  // a provider silent this long: she is hidden
		constexpr int64_t kLightStaleMs = 2000;
		constexpr ULONGLONG kLightEveryMs = 100;

		WsClient g_ws;
		std::string g_host = "127.0.0.1";
		int g_port = 0;
		hello_rules::Backoff g_backoff; // an engine that refused the hello is asked again later, not at every reconnect
		bool g_parked = false;          // the socket is stopped until g_backoff says
		bool g_opened = false;          // the socket has been asked to open at least once (never before a camera)
		std::thread g_stopper;          // stops it off the present thread (WsClient::stop joins its thread: up to ~0.1 s)
		std::string g_lastShm;          // the ring the last hello reply named
		bool g_helloUnanswered = false; // this connection said hello and no reply came (yet)
		ULONGLONG g_helloLogAt = 0;
		unsigned g_hellosUnlogged = 0;
		Outbox g_outbox; // every message goes out through it: a frame never waits for the network
		std::string g_token;
		int g_generation = -1;
		bool g_answered = false; // the engine's hello came for this connection
		bool g_capsLight = false, g_capsSeen = false, g_capsCues = false, g_capsTime = false, g_capsGround = false, g_capsTouch = false, g_capsRebase = false, g_capsStance = false, g_capsCut = false;
		// the revision of the bone list (her feet) the last hello reply streams: 0 - none, or no reply on this connection yet
		std::atomic<int> g_bonesRev{0};
		// the world's time scale this connection's engine was told (NaN: its own rate - what a new connection starts at)
		float g_timeSaid = std::numeric_limits<float>::quiet_NaN();
		// a touch was said and its end not yet (astra_provider_touch)
		bool g_touchSaid = false;
		double g_origin[3] = {};
		bool g_originSet = false;
		// the provider's frame epoch the last placement was sent in (astra_provider_rebase); unknown on a new connection
		uint64_t g_epochSent = 0;
		bool g_epochKnown = false;
		float g_turnSent[4] = {0, 0, 0, 1}; // the provider's frames' turn (Avatar::turn) as of that placement
		uint64_t g_cutsSent = 0; // the provider's cuts as of the last placement sent (astra_provider_cut)
		bool g_cutsKnown = false; // ...on this connection
		RecordFile g_gatherFile, g_sizeFile; // where a provider on the pipe reads her star's place, and her size
		float g_engineSize = 1.0f;  // her size as her engine told it on this connection (size_rules.h)
		size_rules::Hold g_sizeHold; // this connection's first picture of her waits for it
		hello_rules::Asked g_asked; // this connection's hellos: the ring asked for and the ring made
		int g_viewW = 1920, g_viewH = 1080;
		double g_viewField = 1.0; // her picture's field over the screen's (its room past the edges)
		std::atomic<double> g_room{ hello_rules::kEdgeRoom };
		unsigned long long g_camId = 0;
		uint64_t g_sentIndex = ~uint64_t(0); // the provider camera last sent (one picture per game camera)
		bool g_camSaid = false;              // this connection has sent a camera (her engine takes cues only after one)
		cue_rules::Gate g_cues;              // the provider's cues: when they go, and the state she plays said again
		ULONGLONG g_nextLight = 0;
		bool g_seenTold = false; // this connection's engine is told what the picture shows
		float g_seenOver = 0;    // how far the darkening is over to it (light_rules::handed_over), as of g_seenAt
		int64_t g_seenAt = 0;
		bool g_lightSaid = false; // this connection has had a light: what the picture shows is on her at once with the first
		int g_delay = camera_pace::kDefaultTargetAgeMs; // the MANUAL pin (ReShade.ini "CameraDelayMs"), used when auto is off
		bool g_delayAuto = true;                       // measure camera_delay instead of asking the user to guess it (ReShade.ini "CameraDelayAuto")
		camera_pace::PushPace g_pace;
		uint64_t g_lastPushIdx = ~uint64_t(0); // the provider camera ring index last seen, to detect a new push
		camera_pace::FrameLock g_frameLock;
		unsigned long long g_byFrame = 0, g_byAge = 0; // how the presented camera was chosen, since the last line about it
		ULONGLONG g_nextDelayLog = 0;           // throttled: the measured delay (ms) and the picked camera's age
		float g_size = 1.0f;
		bool g_enabled = true;
		bool g_engineLight = true;
		Stats g_stats{};
		std::mutex g_eventLock;
		std::string g_event;
		unsigned g_logged = 0;

		struct History
		{
			unsigned long long id = 0; // cam.id sent
			uint64_t index = 0;        // the provider camera's ring index
			view::Pose pose;           // absolute world
			float aspect = 1.0f;       // the projection's w/h
			carry::Seen her;           // where she was when it was sent
			double origin[3] = {};     // the floating origin then (the engine's world = absolute - origin)
			double at_s = 0;           // when the provider gave it (Camera::at_s)
			double game_s = 0;         // the game's own clock then (Camera::game_s)
		};
		constexpr unsigned kHistory = 64;
		History g_history[kHistory];
		carry::Seen g_shown;        // her in the picture of the camera being presented (or the newest sent)
		bool g_shownSet = false;
		double g_shownAt = 0;       // when the provider gave the camera being presented (Camera::at_s)
		double g_shownGame = 0;     // the game's own clock at it (Camera::game_s)
		carry::Track g_track;       // (under g_historyLock)
		ULONGLONG g_nextLeftLog = 0; // (under g_historyLock)
		std::mutex g_historyLock;

		void sendf(const char *fmt, ...)
		{
			char buffer[2048]; // her placement with 16 parameters and the ground under both feet: ~1300
			va_list args;
			va_start(args, fmt);
			const int n = std::vsnprintf(buffer, sizeof(buffer), fmt, args);
			va_end(args);
			if (n > 0 && n < int(sizeof(buffer)))
				g_outbox.push(std::string(buffer, size_t(n)), g_ws.generation());
		}

		/// The game's name when no provider gave one: the exe's, without Unreal's "-Win64-Shipping".
		std::string exe_name()
		{
			wchar_t path[MAX_PATH] = L"";
			GetModuleFileNameW(nullptr, path, MAX_PATH);
			const wchar_t *base = wcsrchr(path, L'\\');
			base = base ? base + 1 : path;
			char name[MAX_PATH];
			WideCharToMultiByte(CP_UTF8, 0, base, -1, name, sizeof(name), nullptr, nullptr);
			std::string s = name;
			for (const char *tail : {".exe", ".EXE", "-Win64-Shipping", "-WinGDK-Shipping", "-Win64-Test"})
				if (s.size() > std::strlen(tail) && s.compare(s.size() - std::strlen(tail), std::string::npos, tail) == 0)
					s.erase(s.size() - std::strlen(tail));
			return provider::clean_text(s.c_str());
		}

		/// `want`: the largest picture this connection will ask for (hello_rules::Asked), unknown before the first present.
		/// False: it could not be queued (the outbox is full: the connection stopped taking messages).
		bool say_hello(hello_rules::Size want)
		{
			std::string integration, game;
			provider::state().identity(integration, game);
			if (game.empty())
				game = exe_name();
			if (integration.empty())
				integration = "astra.reshade";
			const bool queued = g_outbox.push(hello_rules::hello(game, kFoundation, integration, g_token, want, provider::state().gathers), g_ws.generation());
			// at most one line every 10 s: a peer that closes every connection once made it ~22 a second
			const ULONGLONG now = GetTickCount64();
			if (now >= g_helloLogAt)
			{
				logf("link: hello %s (game \"%s\", integration %s, want %dx%d%s; %u more since the last line)", queued ? "sent" : "NOT queued",
					game.c_str(), integration.c_str(), want.w, want.h, g_token.empty() ? "" : ", with token", g_hellosUnlogged);
				g_helloLogAt = now + 10000;
				g_hellosUnlogged = 0;
			}
			else
				++g_hellosUnlogged;
			return queued;
		}

		/// A hello's reply is not coming (lost, or the engine answered with an error): the ring the last reply named is
		/// read again - the engine keeps it when it cannot make a larger one.
		void map_again(const char *why)
		{
			g_asked.unanswered();
			if (!g_lastShm.empty())
				layer::set_frames_at(g_lastShm.c_str());
			logf("link: %s: reading the engine's ring at %s again", why, g_lastShm.c_str());
		}

		/// Her picture outgrew the engine's ring: let go of it FIRST (on Windows a ring a reader still holds cannot grow -
		/// the engine would keep the old one), then ask for the larger one; the reply names it, mapped afresh. A hello
		/// that cannot be queued gives the old ring back at once.
		void hello_again(hello_rules::Size want, int64_t now)
		{
			layer::let_go_of_frames();
			if (say_hello(want))
				g_asked.sent(want, now);
			else
				map_again("the hello asking for a larger ring could not be queued");
		}

		/// The pipes \\.\pipe\astra-provider-rests and -player-back, there while her engine does the rests and takes the
		/// token `player_back`, and gone otherwise. Nothing is said over them and nobody serves them: a provider at the
		/// pipe can only write (a read would hold its game up), but it sees at once whether a name is there.
		void sign(HANDLE &up, const wchar_t *name, bool on)
		{
			if (on == (up != INVALID_HANDLE_VALUE))
				return;
			if (!on)
			{
				CloseHandle(up);
				up = INVALID_HANDLE_VALUE;
				return;
			}
			up = CreateNamedPipeW(name, PIPE_ACCESS_OUTBOUND, PIPE_TYPE_BYTE | PIPE_REJECT_REMOTE_CLIENTS, PIPE_UNLIMITED_INSTANCES, 0, 0, 0, nullptr);
			if (up == INVALID_HANDLE_VALUE)
				logf("link: the sign %ls cannot be put up (error %lu)", name, GetLastError());
		}
		void signs(bool rests, bool player_back)
		{
			static HANDLE rests_up = INVALID_HANDLE_VALUE, back_up = INVALID_HANDLE_VALUE;
			sign(rests_up, ASTRA_PROVIDER_PIPE L"-rests", rests);
			sign(back_up, ASTRA_PROVIDER_PIPE L"-player-back", player_back);
		}

		/// The engine refused this connection's hello (an `error` before any reply: its games paused after a crash, a
		/// wrong token). It closes the socket and the client would reconnect at once - so the socket is stopped and
		/// started again when the back-off ends (2 s, doubling to 30 s).
		void refused(const std::string &m)
		{
			g_helloUnanswered = false;
			g_backoff.refused(provider::now_ms());
			logf("link: the engine refused the hello (%.200s): asking again in %lld s", m.c_str(), (long long)(g_backoff.step_ms / 1000));
			if (g_stopper.joinable())
				g_stopper.join();
			g_parked = true;
			signs(false, false);
			g_stopper = std::thread([] { g_ws.stop(); });
		}

		/// The engine's hello reply: where its frames are (map them again at every hello: a restarted engine's ring
		/// is a new file), and what it accepts.
		void on_hello(const std::string &m)
		{
			g_answered = true;
			const size_t at = m.find("\"shm\":\"");
			if (at != std::string::npos)
			{
				const size_t from = at + 7, to = m.find('"', from);
				if (to != std::string::npos)
				{
					std::string where = m.substr(from, to - from);
					for (size_t i = where.find("\\\\"); i != std::string::npos; i = where.find("\\\\", i + 1))
						where.erase(i, 1); // JSON's "\\" -> "\"
					if (!where.empty())
					{
						layer::set_frames_at(where.c_str());
						g_lastShm = where;
					}
				}
			}
			const size_t caps = m.find("\"caps\":[");
			const std::string list = caps == std::string::npos ? std::string() : m.substr(caps, m.find(']', caps) - caps);
			g_capsLight = list.find("\"light\"") != std::string::npos;
			g_capsSeen = list.find("\"light.seen\"") != std::string::npos;
			g_capsCues = list.find("\"cues\"") != std::string::npos;
			g_capsTime = list.find("\"time\"") != std::string::npos;
			g_capsGround = list.find("\"ground\"") != std::string::npos;
			g_capsTouch = list.find("\"touch\"") != std::string::npos;
			g_capsRebase = list.find("\"rebase\"") != std::string::npos;
			g_capsStance = list.find("\"stance\"") != std::string::npos;
			g_capsCut = list.find("\"carrier\"") != std::string::npos; // `cut` came with it: an older engine refuses the word
			provider::state().touch_taken = g_capsTouch;
			const hello_rules::Reply reply = hello_rules::read_reply(m);
			g_bonesRev = reply.bones_rev;
			signs(reply.rests, reply.player_back);
			g_asked.answered(reply);
			g_backoff.answered();
			g_helloUnanswered = false;
			g_engineSize = size_rules::of_reply(m);
			provider::State &ps = provider::state();
			const bool changed = ps.set_size(g_engineSize, g_size);
			g_sizeHold.told(provider::now_ms(), ps.placed, changed, ps.sizes_her);
			if (changed)
				logf("link: she is %.0f%% of her size in this game", double(ps.size()) * 100.0);
			logf("link: the engine's ring is %dx%d (asked %dx%d%s)", reply.ring.w, reply.ring.h, g_asked.want.w, g_asked.want.h,
				reply.takes_want ? "" : "; this engine sizes no ring for a game");
		}

		/// Where her star is (gather_rules.h), told as the engine sees it: from the floating origin, in the coordinates of the
		/// last placement it was sent.
		void on_gather(const std::string &m)
		{
			double at[3];
			provider::State &ps = provider::state();
			const gather_rules::Said what = gather_rules::read(m, at);
			if (what == gather_rules::Said::over)
				ps.set_gather(nullptr, 0, 0);
			if (what != gather_rules::Said::at || !g_originSet || !g_epochKnown)
				return;
			for (int i = 0; i < 3; ++i)
				at[i] += g_origin[i];
			ps.set_gather(at, g_epochSent, provider::now_ms());
			static unsigned said = 0;
			if (said++ < 40)
				logf("link: she gathers where her star is: %.2f %.2f %.2f", at[0], at[1], at[2]);
		}

		void receive()
		{
			std::string m;
			while (g_ws.poll(m))
			{
				++g_stats.received;
				{
					std::lock_guard<std::mutex> lock(g_eventLock);
					g_event = m.substr(0, 200);
				}
				const bool hello = m.rfind("{\"t\":\"hello\"", 0) == 0;
				const bool error = m.rfind("{\"t\":\"error\"", 0) == 0;
				if (hello || (error && g_logged < 50) || g_logged < 10)
				{
					++g_logged;
					logf("engine: %.300s", m.c_str());
				}
				if (g_parked)
					continue; // the rest of a refused connection's messages
				if (hello)
					on_hello(m);
				else if (gather_rules::is(m))
					on_gather(m);
				else if (size_rules::is(m))
				{
					g_engineSize = size_rules::of_message(m);
					logf("link: her size in this game is set to %.0f%%", double(g_engineSize) * 100.0);
				}
				else if (error && !g_answered)
					refused(m);
				else if (error && g_asked.waiting)
					map_again("the engine answered the hello asking for a larger ring with an error");
			}
		}

		void basis_to_json(const view::Pose &p, float fwd[3], float up[3])
		{
			for (int i = 0; i < 3; ++i)
			{
				fwd[i] = -p.col[2][i];
				up[i] = p.col[1][i];
			}
		}
	}

	void start(int port, const std::string &token)
	{
		g_token = token;
		g_port = port;
		// the socket itself opens only once a provider camera has arrived (frame()'s g_opened gate): the engine
		// closes an unauthorised connection with "no authorised hello in time" if the hello (gated on have_cam
		// below) is not there in time, and that refusal would grow our OWN back-off for our own silence.
		g_outbox.start([](const std::string &m) { return g_ws.send(m); }, [] { return g_ws.generation(); });
		logf("link: engine bridge at 127.0.0.1:%d (the socket opens once a provider camera arrives)", port);
	}

	void stop()
	{
		g_outbox.stop(); // after the send in flight (its timeout bounds it)
		if (g_stopper.joinable())
			g_stopper.join();
		g_ws.stop();
		signs(false, false);
		g_opened = false; // the next start() re-arms the camera gate (passes at once if a camera already came)
	}

	bool connected()
	{
		return g_ws.connected();
	}

	void set_edge_room(double room)
	{
		g_room.store(room, std::memory_order_relaxed);
	}

	int &camera_delay()
	{
		return g_delay;
	}

	bool &camera_delay_auto()
	{
		return g_delayAuto;
	}

	int camera_delay_effective()
	{
		return g_delayAuto ? g_pace.target_age_ms() : std::clamp(g_delay, 0, camera_pace::kAgeCeilingMs);
	}

	float &size()
	{
		return g_size;
	}

	bool &enabled()
	{
		return g_enabled;
	}

	bool &engine_light()
	{
		return g_engineLight;
	}

	void frame(int bw, int bh)
	{
		provider::State &ps = provider::state();
		// a provider that reads the game's camera at presentation does it now: its camera is this frame's
		const uint64_t cams_before = ps.cameras.count();
		LARGE_INTEGER cb0, cb1, cbf;
		QueryPerformanceCounter(&cb0);
		const bool called = provider::run_present_callback();
		QueryPerformanceCounter(&cb1);
		QueryPerformanceFrequency(&cbf);
		g_stats.callback_ms = double(cb1.QuadPart - cb0.QuadPart) * 1000.0 / double(cbf.QuadPart);
		const bool presented_now = called && ps.cameras.count() > cams_before;
		g_stats.present_callback = called;
		receive();
		const int64_t now = provider::now_ms();
		if (const bool gone = !g_ws.connected(); gone)
			g_engineSize = 1.0f; // no engine has said it
		ps.set_size(g_engineSize, g_size);
		{
			std::string path, size;
			if (ps.gathers)
			{
				const unsigned rev = ps.gather_file(path);
				g_gatherFile.update(rev, path, gather_rules::record(ps.gather_now(now)), "her star's place");
			}
			const unsigned rev = ps.size_file(path, size);
			g_sizeFile.update(rev, path, size, "her size");
		}
		provider::Camera newest, shown;
		const bool have_cam = ps.cameras.get(0, newest);
		provider::Avatar av;
		const bool have_av = ps.avatar.read(av) && now - av.at_ms < kStaleMs;
		const bool fresh = have_cam && now - newest.at_ms < kStaleMs;
		g_stats.provider_fresh = fresh && have_av;
		g_stats.provider_visible = ps.visible;
		g_stats.camera_age_ms = have_cam ? now - newest.at_ms : -1;
		// how many presents pass between distinct provider cameras (camera_pace.h): ticked every presented
		// frame there is a provider at all, so a game that falls silent does not skew the average
		if (have_cam)
		{
			g_pace.tick(newest.index != g_lastPushIdx, now);
			g_lastPushIdx = newest.index;
			g_frameLock.tick(newest.frame);
		}

		if (!g_opened)
		{
			// never claim her (a hello's reply does: WGPU_GAME_SWITCH) for a game nothing can show a picture of,
			// and never open the socket before there is one to say hello over - an engine that accepted a
			// connection and got no hello in time closes it as unauthorised, and that refusal would grow
			// g_backoff for OUR OWN silence, not a real one. Once a camera has arrived, have_cam never goes
			// false again (the ring is never emptied), so this runs at most once.
			layer::set_active(false);
			if (!have_cam)
				return;
			g_opened = true;
			g_ws.start(g_host.c_str(), g_port);
		}
		if (g_parked)
		{
			layer::set_active(false);
			if (!g_backoff.due(now))
				return;
			if (g_stopper.joinable())
				g_stopper.join();
			g_parked = false;
			g_ws.start(g_host.c_str(), g_port); // a new connection: hello again
		}
		const bool live = g_ws.connected() && fresh && have_av && ps.visible && g_enabled;
		layer::set_active(live);
		if (!g_ws.connected())
		{
			g_answered = false;
			signs(false, false);
			ps.set_gather(nullptr, 0, now);
			return;
		}
		// no provider has EVER sent a camera (pipe or in-process: both push into ps.cameras) - this game's picture
		// is one the engine cannot show. A hello still claims her (WGPU_GAME_SWITCH takes her off the desktop on it),
		// so saying one here would flicker her off for nothing while a dead UE4SS or a game with no provider mod
		// never answers. have_cam, once true, stays true (the ring never empties): a provider that connected once
		// keeps today's behaviour even if it later falls silent.
		if (!have_cam)
			return;
		// her picture: the game's size (1:1 with its pixels) and room past its edges, within the largest ring the engine makes
		const hello_rules::Roomy roomy = hello_rules::roomy_for(bw, bh, g_room.load(std::memory_order_relaxed));
		const hello_rules::Size picture = roomy.size;
		if (picture.known())
		{
			g_viewField = roomy.field;
			g_viewW = picture.w;
			g_viewH = picture.h;
		}
		if (g_ws.generation() != g_generation && g_helloUnanswered)
		{
			// the last connection ended with its hello unanswered: a refusing engine closes the socket at once and its
			// `error` is usually lost with it (live: 1 of ~70 reached the add-on) - a refusal all the same
			refused("{\"t\":\"closed\",\"msg\":\"the connection ended before the hello was answered\"}");
			return;
		}
		if (g_ws.generation() != g_generation)
		{
			// a new connection: say who we are and how large her picture is; her pose follows with the next frame
			g_generation = g_ws.generation();
			g_answered = false;
			g_engineSize = 1.0f;
			g_sizeHold.connected(now);
			g_seenTold = g_lightSaid = false;
			g_seenOver = 0;
			g_seenAt = now;
			g_capsLight = g_capsSeen = g_capsCues = g_capsTime = g_capsGround = g_capsTouch = g_capsRebase = g_capsStance = g_capsCut = false;
			g_epochKnown = false;
			g_cutsKnown = false;
			provider::state().set_gather(nullptr, 0, now);
			provider::state().touch_taken = false;
			signs(false, false);
			g_bonesRev = 0;
			g_timeSaid = std::numeric_limits<float>::quiet_NaN();
			g_touchSaid = false;
			g_sentIndex = ~uint64_t(0);
			g_camSaid = false;
			g_cues.connected();
			if (say_hello(g_asked.first(picture, now)))
				g_helloUnanswered = true;
			else
				g_generation = -1; // not queued: again next frame
		}
		else if (g_answered && g_asked.lost(now))
			map_again("no reply in 2 s to the hello asking for a larger ring");
		else if (const hello_rules::Size more = g_asked.again(picture); more.known())
			hello_again(more, now); // the game's window grew past the ring
		if (!live || bw <= 0 || bh <= 0 || g_sizeHold.holds(now, ps.placed))
			return;

		// the coordinates changed and nobody moved - the provider's new frame, or the origin's step below: an engine that
		// takes `rebase` moves her whole state along instead of reading a jump (her hair, her particles)
		bool rebase = g_epochKnown && av.frame_epoch != g_epochSent;
		// and the turn of the axes since then (all of them, if more than one frame came between two placements)
		float turn[4] = {0, 0, 0, 1};
		if (rebase)
			provider::turn_since(av.turn, g_turnSent, turn);
		g_epochSent = av.frame_epoch;
		g_epochKnown = true;
		for (int i = 0; i < 4; ++i)
			g_turnSent[i] = av.turn[i];
		// the floating origin follows her in big steps
		if (!g_originSet || std::fabs(av.pos[0] - g_origin[0]) > kRebase || std::fabs(av.pos[1] - g_origin[1]) > kRebase ||
			std::fabs(av.pos[2] - g_origin[2]) > kRebase)
		{
			rebase = rebase || g_originSet;
			for (int i = 0; i < 3; ++i)
				g_origin[i] = std::floor(av.pos[i] / 1000.0) * 1000.0;
			g_originSet = true;
			++g_stats.rebases;
			logf("link: origin %.0f %.0f %.0f", g_origin[0], g_origin[1], g_origin[2]);
		}

		// her placement and her animator parameters - raw facts; what they mean is her animation set's call
		const double feet[3] = {av.pos[0] - g_origin[0], av.pos[1] - g_origin[1], av.pos[2] - g_origin[2]};
		char up[96] = "", vel[96] = "";
		if (av.has_up)
			std::snprintf(up, sizeof(up), ",\"up\":[%.5f,%.5f,%.5f]", av.up[0], av.up[1], av.up[2]);
		if (av.has_vel)
			std::snprintf(vel, sizeof(vel), ",\"vel\":[%.3f,%.3f,%.3f]", av.vel[0], av.vel[1], av.vel[2]);
		const float scale = size_rules::sent_scale(av.scale, av.sized, ps.size());
		// which point of her pos names (a seat: her hips), and the provider's own parameters beside speed/airborne
		char anchor[64] = "", extra[900] = "";
		if (const std::string point = ps.anchor(); point != "feet")
			std::snprintf(anchor, sizeof(anchor), ",\"anchor\":\"%s\"", point.c_str());
		// something carries her and the air with her (a car's seat): her springs feel none of its motion
		const char *carried = ps.carried() ? ",\"carried\":true" : "";
		size_t used = 0;
		for (const provider::Param &p : ps.take_params())
		{
			const int n = p.clear ? std::snprintf(extra + used, sizeof(extra) - used, ",\"%s\":null", p.name.c_str())
								  : std::snprintf(extra + used, sizeof(extra) - used, ",\"%s\":%.5g", p.name.c_str(), double(p.value));
			if (n <= 0 || used + size_t(n) >= sizeof(extra))
			{
				extra[used] = 0; // 16 names of 32 characters fit: never reached
				break;
			}
			used += size_t(n);
		}
		// the ground the provider found under her feet (a ray down at each), to an engine that takes it, while it is fresh and
		// she stands on her feet: her legs put her feet on it (stairs, a kerb, a slope)
		std::string ground;
		provider::Ground found;
		if (g_capsGround && !av.airborne && anchor[0] == 0 && ps.ground.read(found) && now - found.at_ms <= provider::kFeetStaleMs)
			ground = feet_rules::ground_json(found, g_origin, av.pos);
		char rebased[96] = "";
		if (rebase && g_capsRebase)
		{
			if (provider::turn_none(turn))
				std::snprintf(rebased, sizeof(rebased), ",\"rebase\":true");
			else
				std::snprintf(rebased, sizeof(rebased), ",\"rebase\":true,\"turn\":[%.7f,%.7f,%.7f,%.7f]", turn[0], turn[1], turn[2], turn[3]);
		}
		// the player's head, to an engine that looks at it (its caps list `stance`), in the same origin as her feet
		char look[112] = "";
		if (av.has_look && g_capsStance)
			std::snprintf(look, sizeof(look), ",\"look\":[%.4f,%.4f,%.4f]", av.look[0] - g_origin[0], av.look[1] - g_origin[1], av.look[2] - g_origin[2]);
		// she was put there (astra_provider_cut): no motion of hers. Before the engine's reply nobody knows whether it takes
		// the word, and it has no place of hers yet to start her over from: not said
		const bool cut = g_cutsKnown && av.cuts != g_cutsSent && g_capsCut;
		g_cutsSent = av.cuts;
		g_cutsKnown = true;
		if (cut)
			vel[0] = 0;
		sendf("{\"t\":\"avatar\",\"id\":0,\"pos\":[%.4f,%.4f,%.4f],\"fwd\":[%.5f,%.5f,%.5f]%s%s%s%s%s%s%s%s,\"scale\":%.3f,\"params\":{\"speed\":%.3f,\"airborne\":%s%s}}",
			feet[0], feet[1], feet[2], av.fwd[0], av.fwd[1], av.fwd[2], up, vel, anchor, carried, look, rebased, cut ? ",\"cut\":true" : "", ground.c_str(), scale, av.speed,
			av.airborne ? "true" : "false", extra);


		// the world's light, a few times a second (light_rules.h: with no sun said, too - what her engine was told last holds
		// until the next); and her shadow's strength on the game's ground
		provider::Light light;
		const bool have_light = ps.light.read(light) && now - light.at_ms < kLightStaleMs;
		if (g_capsLight && GetTickCount64() >= g_nextLight)
		{
			g_nextLight = GetTickCount64() + kLightEveryMs;
			light_rules::Seen shows;
			const bool tell = g_capsSeen && g_engineLight && seen::latest(shows);
			sendf("%s", light_rules::light_json(have_light ? &light : nullptr, tell ? &shows : nullptr).c_str());
			if (tell && !g_seenTold)
				logf("link: her engine darkens her by what the picture shows (%.2f around her, %.2f in all)", double(shows.near_her[1]), double(shows.all[1]));
			if (tell && !g_lightSaid)
				g_seenOver = 1;
			g_seenTold = tell;
			g_lightSaid = true;
		}
		g_seenOver = light_rules::handed_over(g_seenOver, g_seenTold, now - g_seenAt);
		g_seenAt = now;
		layer::set_engine_dark(g_seenOver);
		const float sun_up = have_light ? std::clamp(light.toward[1] * 5.0f, 0.0f, 1.0f) : 0.0f;
		layer::set_shadow(have_light ? sun_up * light.visible : 0.0f);

		// how fast the game's world runs (a Sandevistan slows it): said when it CHANGES, once this connection's engine
		// answered (its caps say whether it takes `time`) - her body slows with it, her voice does not
		if (g_answered && g_capsTime)
		{
			const float scale = ps.time();
			const bool own = scale != scale, was_own = g_timeSaid != g_timeSaid;
			if (own != was_own || (!own && std::fabs(scale - g_timeSaid) > 1e-3f))
			{
				if (own)
					sendf("{\"t\":\"time\"}");
				else
					sendf("{\"t\":\"time\",\"scale\":%.3f}", double(scale));
				g_timeSaid = scale;
				static unsigned said = 0;
				if (said++ < 60)
					logf(own ? "link: the world runs at its own rate again" : "link: the world runs at %.2f", double(scale));
			}
		}

		// what touches her (the player's hand on her head), every frame while it does, to an engine that takes it: her head
		// gives under it. Its end is said once - when the provider says so, or stops saying anything for a quarter second
		if (g_answered && g_capsTouch)
		{
			provider::Touch touch;
			const bool on = ps.touch.read(touch) && touch.on && now - touch.at_ms <= provider::kTouchStaleMs;
			if (on)
			{
				sendf("{\"t\":\"touch\",\"pos\":[%.4f,%.4f,%.4f],\"r\":%.3f}", touch.pos[0] - g_origin[0], touch.pos[1] - g_origin[1],
					touch.pos[2] - g_origin[2], double(touch.r));
				if (!g_touchSaid)
					logf("link: a touch on her (r %.2f)", double(touch.r));
				g_touchSaid = true;
			}
			else if (g_touchSaid)
			{
				sendf("{\"t\":\"touch\"}");
				logf("link: the touch is over");
				g_touchSaid = false;
			}
		}

		// the game's NEWEST camera goes last: the engine draws the moment it reads it (once per game camera: a
		// present without a new one asks for no new picture)
		const float bb_aspect = float(bw) / float(bh);
		const float tan_new = float(g_viewField) *
			view::tan_half_vertical(newest.fov_deg, newest.fov_horizontal != 0, newest.aspect > 0.0f ? newest.aspect : bb_aspect);
		view::Pose sent;
		if (newest.index != g_sentIndex && view::make_pose(newest.pos, newest.fwd, newest.up, tan_new, sent))
		{
			g_sentIndex = newest.index;
			const float fov_y = std::clamp(2.0f * std::atan(tan_new) * 57.29577951f, 1.0f, 179.0f);
			float f[3], u[3];
			basis_to_json(sent, f, u);
			const unsigned long long id = ++g_camId;
			sendf("{\"t\":\"cam\",\"id\":%llu,\"pos\":[%.4f,%.4f,%.4f],\"fwd\":[%.5f,%.5f,%.5f],\"up\":[%.5f,%.5f,%.5f],\"fovY\":%.4f,\"near\":%.3f,"
				  "\"far\":%.1f,\"w\":%d,\"h\":%d}",
				id, newest.pos[0] - g_origin[0], newest.pos[1] - g_origin[1], newest.pos[2] - g_origin[2], f[0], f[1], f[2], u[0], u[1], u[2], fov_y,
				std::max(newest.near_m, 0.05f), kFar, g_viewW, g_viewH);
			++g_stats.cams;
			g_camSaid = true;
			std::lock_guard<std::mutex> lock(g_historyLock);
			History &h = g_history[id % kHistory];
			h.id = id;
			h.index = newest.index;
			h.pose = sent;
			h.aspect = float(g_viewW) / float(g_viewH);
			h.her = carry::seen(av, newest.at_ms);
			g_track.next(h.her);
			std::copy(g_origin, g_origin + 3, h.origin);
			h.at_s = newest.at_s;
			h.game_s = newest.game_s;
		}

		// the provider's animation cues, AFTER this connection's first camera and once her engine has answered
		// (cue_rules.h: before that her engine drops them); the state she plays is said again on every connection
		if (g_camSaid && g_answered)
		{
			if (!g_capsCues)
				g_cues.follow(ps.take_cues());
			else
				for (const provider::Cue &c : g_cues.pass(ps.take_cues()))
				{
					if (c.kind == "play")
						sendf("{\"t\":\"play\",\"state\":\"%s\"}", c.name.c_str());
					else if (c.kind == "trigger")
						sendf("{\"t\":\"trigger\",\"name\":\"%s\"}", c.name.c_str());
					else
						sendf("{\"t\":\"resume\"}");
				}
		}

		// the camera being PRESENTED: the one the present callback just wrote, else the newest provider camera at
		// least `delay_ms` OLD - MEASURED in wall-clock time (camera_pace.h) unless the user pinned a value (also
		// ms) on the overlay's slider; never several pushes of lag just because the provider pushes rarely
		const int delay_ms = g_delayAuto ? g_pace.target_age_ms() : std::clamp(g_delay, 0, camera_pace::kAgeCeilingMs);
		uint64_t frame_shown = 0;
		const bool by_frame = !presented_now && g_delayAuto && g_frameLock.shown(frame_shown) && ps.cameras.get_by_frame(frame_shown, shown);
		if (!by_frame && (presented_now || !ps.cameras.get_by_age(now, delay_ms, shown)))
			shown = newest;
		if (!presented_now)
			++(by_frame ? g_byFrame : g_byAge);
		if (!presented_now && GetTickCount64() >= g_nextDelayLog)
		{
			g_nextDelayLog = GetTickCount64() + 10000;
			logf("link: camera delay %d ms (auto %s), the picture's camera is %lld ms old, %lld frames back; by its frame %llu times, by its age %llu",
				delay_ms, g_delayAuto ? "on" : "off", (long long)(now - shown.at_ms), (long long)(newest.index - shown.index), g_byFrame, g_byAge);
			g_byFrame = g_byAge = 0;
		}
		const float tan_shown = view::tan_half_vertical(shown.fov_deg, shown.fov_horizontal != 0, shown.aspect > 0.0f ? shown.aspect : bb_aspect);
		view::Pose host;
		if (view::make_pose(shown.pos, shown.fwd, shown.up, tan_shown, host))
			layer::set_host(host, shown.near_m, shown.far_m);
		// its picture, if it was sent, is waited for (briefly) instead of re-projecting an older one
		unsigned long long want = 0;
		{
			std::lock_guard<std::mutex> lock(g_historyLock);
			for (const History &h : g_history)
				if (h.id != 0 && h.index == shown.index && h.id > want)
					want = h.id;
			// where she is in the presented frame: an older picture of her is moved by how far she went since
			const History &at = g_history[(want != 0 ? want : g_camId) % kHistory];
			g_shownSet = at.id != 0;
			g_shown = at.her;
			g_shownAt = shown.at_s;
			g_shownGame = shown.game_s;
		}
		layer::expect_frame(want);
	}

	bool pose_of(unsigned long long cam_id, view::Pose &out, float &aspect, double origin[3])
	{
		std::lock_guard<std::mutex> lock(g_historyLock);
		const History &h = g_history[cam_id % kHistory];
		if (h.id != cam_id || cam_id == 0)
			return false;
		out = h.pose;
		aspect = h.aspect;
		std::copy(h.origin, h.origin + 3, origin);
		return true;
	}

	bool carried_since(unsigned long long cam_id, carry::Carry &out)
	{
		std::lock_guard<std::mutex> lock(g_historyLock);
		const History &h = g_history[cam_id % kHistory];
		if (h.id != cam_id || !g_shownSet)
			return false;
		out = carry::since(h.her, g_shown);
		if (h.her.epoch == g_shown.epoch && !carry::went(h.her, g_shown, carry::kStrideM) && GetTickCount64() >= g_nextLeftLog)
		{
			g_nextLeftLog = GetTickCount64() + 200;
			const double d[3] = {g_shown.feet[0] - h.her.feet[0], g_shown.feet[1] - h.her.feet[1], g_shown.feet[2] - h.her.feet[2]};
			logf("link: she was put elsewhere, her older picture stays where it was: %.1f m within %lld ms at %.0f m/s",
				std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), (long long)(g_shown.at_ms - h.her.at_ms),
				double(std::max(h.her.speed, g_shown.speed)));
		}
		return true;
	}

	bool flown_since(unsigned long long cam_id, const double pos[3], const float vel[3], carry::Carry &out)
	{
		std::lock_guard<std::mutex> lock(g_historyLock);
		const History &h = g_history[cam_id % kHistory];
		if (h.id != cam_id || !g_shownSet)
			return false;
		const double at[3] = {pos[0] + h.origin[0], pos[1] + h.origin[1], pos[2] + h.origin[2]};
		out = carry::flown(h.her, g_shown, at, vel, carry::between(h.at_s, g_shownAt, h.game_s, g_shownGame));
		return true;
	}

	bool shown_her(carry::Seen &out)
	{
		std::lock_guard<std::mutex> lock(g_historyLock);
		if (!g_shownSet)
			return false;
		out = g_shown;
		return true;
	}

	int bones_rev()
	{
		return g_bonesRev;
	}

	Stats stats()
	{
		Stats s = g_stats;
		s.sent = g_outbox.sent();
		s.answered = g_answered && g_ws.connected();
		return s;
	}

	std::string last_event()
	{
		std::lock_guard<std::mutex> lock(g_eventLock);
		return g_event;
	}
}
