#pragma once
// The hello's rules, portable (no ReShade, no Windows): tests/core_tests.cpp runs them. link.cpp sends what they say.
//   picture_for()  her picture's size for the game's back buffer: the game's own (1:1, sharp), fit inside the largest ring
//                  the engine makes - never a fixed 1080p one the game scales up (blurry, a fringe where her outline and
//                  her depth stop matching the game's pixels: Scarlet Skips at 2560x1440, 2026-10-16)
//   hello()        the hello the link sends (BRIDGE.md), with `want`: the largest picture it will ask for
//   read_reply()   what the engine's hello reply says of its ring (maxW/maxH), and whether it takes `want`
//   Asked          the re-hello rule: her picture outgrew the ring the engine made -> one more hello, asking for it
//   Backoff        an engine that refuses the hello (its games paused after a crash, a wrong token) is asked again after
//                  2 s, then 4, 8, 16, 30 - not at every reconnect (it closes the socket: ~22 hellos a second)
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace hello_rules
{
	/// The largest ring the engine makes (its RingBounds::CAP, BRIDGE.md `want`): 4K, ~570 MiB of Windows commit. Her
	/// picture never asks for more; a bigger back buffer gets a picture scaled down to fit, aspect kept.
	constexpr int kMaxW = 3840, kMaxH = 2160;
	constexpr int kMinSide = 16;

	struct Size
	{
		int w = 0, h = 0;
		bool known() const { return w > 0 && h > 0; }
		bool operator==(const Size &o) const { return w == o.w && h == o.h; }
	};

	/// Her picture for a back buffer of bw x bh: its own size, scaled down only to fit kMaxW x kMaxH (aspect kept);
	/// unknown (0x0) while the back buffer is.
	inline Size picture_for(int bw, int bh)
	{
		if (bw <= 0 || bh <= 0)
			return {};
		const double scale = std::min({ 1.0, double(kMaxW) / bw, double(kMaxH) / bh });
		return { std::clamp(int(bw * scale + 0.5), kMinSide, kMaxW), std::clamp(int(bh * scale + 0.5), kMinSide, kMaxH) };
	}

	/// How much wider than the screen she is drawn. Her picture is a frame or two older than the camera shown (9 to 23 ms)
	/// and is moved to it: at a turn, or a step back, the screen looks past its edge, and there she ended in a straight line.
	constexpr double kEdgeRoom = 1.15;

	/// Her picture with room past the screen's edges: its size, and its field (the tangent of half its height's) over the
	/// screen's.
	struct Roomy
	{
		Size size;
		double field = 1.0;
	};

	/// Each side is an even number of pixels longer: under a still camera her picture's pixels are the screen's, one for
	/// one. Past the largest ring the whole of it is scaled down, the room kept.
	inline Roomy roomy_for(int bw, int bh, double room)
	{
		Roomy r;
		r.size = picture_for(bw, bh);
		room = std::clamp(room, 1.0, 1.5);
		if (!r.size.known() || room <= 1.0 || std::min(bw, bh) < kMinSide)
			return r;
		const int w = bw + 2 * int(bw * (room - 1.0) / 2 + 0.5), h = bh + 2 * int(bh * (room - 1.0) / 2 + 0.5);
		r.size = picture_for(w, h);
		r.field = double(h) / bh;
		return r;
	}

	/// The bones every hello asks the pose of (`bones`, flag 256 in the ring), by their place in this list: her feet, for
	/// a provider that finds the ground under each (astra_provider_feet); her head, for a provider whose player touches it
	/// (astra_provider_head). An engine before `bones` ignores the field.
	enum Bone : uint16_t
	{
		kLeftFoot = 0,
		kRightFoot = 1,
		kHead = 2,
	};

	/// The hello (BRIDGE.md, game -> engine). `want` (when known): the largest picture this connection will ask for, so
	/// the engine makes its ring that size; `token` only when one is set (already cleaned: config_rules::clean_token);
	/// `gathers`: the provider puts her where her star is (astra_provider_gather) - without it her engine asks nothing.
	/// `size` always: her size in this game is multiplied in on our side (size_rules.h); an engine before the word ignores it.
	inline std::string hello(const std::string &game, const std::string &foundation, const std::string &integration, const std::string &token,
		Size want, bool gathers = false)
	{
		std::string s = "{\"t\":\"hello\",\"v\":1,\"client\":\"astra-reshade/" + game + "\",\"game\":\"" + game + "\",\"foundation\":\"" + foundation +
			"\",\"integration\":\"" + integration + "\",\"crop\":true,\"bones\":[\"leftFoot\",\"rightFoot\",\"head\"]";
		if (want.known())
			s += ",\"want\":[" + std::to_string(want.w) + "," + std::to_string(want.h) + "]";
		s += gathers ? ",\"caps\":[\"gather\",\"size\"]" : ",\"caps\":[\"size\"]";
		if (!token.empty())
			s += ",\"token\":\"" + token + "\"";
		return s + "}";
	}

	/// The engine's hello reply, as far as the ring's size goes.
	struct Reply
	{
		Size ring;               // maxW x maxH: the ring it made (unknown: an engine that did not say)
		bool takes_want = false; // its caps lists `want`: an engine that ignores it would answer every hello the same
		bool rests = false;      // its caps lists `rest`: her set does the rests (rest_floor and the others)
		bool player_back = false; // its caps lists `player_back`: she waves to him who is back while she knocks
		int bones_rev = 0;       // the revision the ring's bone sections carry for this hello's list (0: none streamed)
	};

	inline Reply read_reply(const std::string &m)
	{
		const auto number = [&m](const char *key) {
			const size_t at = m.find(key);
			if (at == std::string::npos)
				return 0;
			const long v = std::strtol(m.c_str() + at + std::strlen(key), nullptr, 10);
			return v > 0 && v <= 65536 ? int(v) : 0;
		};
		Reply r;
		r.ring = { number("\"maxW\":"), number("\"maxH\":") };
		r.bones_rev = number("\"bones_rev\":");
		const size_t caps = m.find("\"caps\":[");
		if (caps != std::string::npos)
		{
			const size_t end = m.find(']', caps);
			const std::string list = m.substr(caps, end == std::string::npos ? std::string::npos : end - caps);
			r.takes_want = list.find("\"want\"") != std::string::npos;
			r.rests = list.find("\"rest\"") != std::string::npos;
			r.player_back = list.find("\"player_back\"") != std::string::npos;
		}
		return r;
	}

	/// One connection's hellos. Its first asks for her picture's size; when her picture later outgrows the ring the reply
	/// named (the game's window grew), one more hello asks for a larger size - only to an engine that takes `want`, only
	/// once the last hello was answered (one in flight), and only past what was already asked for: an engine pinned
	/// smaller answers the same size again, and is not asked again every frame. A growing side is asked for a quarter
	/// more at least (as the engine grows its ring), so a window dragged larger costs a few hellos, not one per frame -
	/// even against a pinned engine. What was asked never shrinks. A reply that does not come within kReplyMs is lost
	/// (`lost`): the link reads the ring it had again.
	struct Asked
	{
		static constexpr int64_t kReplyMs = 2000;
		Size want;            // the largest picture asked for on this connection
		Reply reply;          // the engine's last answer
		bool waiting = false; // a hello is in flight
		int64_t sent_ms = 0;  // when it was sent

		/// A new connection: its first hello's `want` (unknown: none, the engine's default size).
		Size first(Size picture, int64_t now = 0)
		{
			*this = Asked();
			want = picture;
			waiting = true;
			sent_ms = now;
			return want;
		}

		void answered(const Reply &r)
		{
			reply = r;
			waiting = false;
		}

		/// The `want` of a hello due now, or unknown when none is.
		Size again(Size picture) const
		{
			if (waiting || !reply.takes_want || !picture.known())
				return {};
			if (picture.w <= reply.ring.w && picture.h <= reply.ring.h)
				return {}; // it fits the ring there is
			if (picture.w <= want.w && picture.h <= want.h)
				return {}; // asked for already: the engine made what it could
			const auto side = [](int have, int need, int cap) {
				return need <= have ? have : std::min(cap, std::max(need, have + have / 4));
			};
			return { side(want.w, picture.w, kMaxW), side(want.h, picture.h, kMaxH) };
		}

		void sent(Size w, int64_t now = 0)
		{
			want = w;
			waiting = true;
			sent_ms = now;
		}

		/// The hello in flight has had no reply for kReplyMs (the outbox dropped it, the connection stalled).
		bool lost(int64_t now) const { return waiting && now - sent_ms >= kReplyMs; }

		/// Its reply is not coming (lost, or the engine answered with an error): the ring is still the last reply's.
		void unanswered() { waiting = false; }
	};

	/// When to say hello again to an engine that refused one (an `error` before any hello reply on the connection):
	/// the socket is stopped and started again after 2 s, doubling to 30 s; a hello reply starts over.
	struct Backoff
	{
		static constexpr int64_t kFirstMs = 2000, kMaxMs = 30000;
		int64_t step_ms = 0; // the wait after the last refusal (0: none)
		int64_t until = 0;   // no hello before then

		void refused(int64_t now)
		{
			step_ms = step_ms == 0 ? kFirstMs : std::min(step_ms * 2, kMaxMs);
			until = now + step_ms;
		}
		void answered() { *this = Backoff(); }
		bool due(int64_t now) const { return now >= until; }
	};
}
