#pragma once
// Astra Link, the game's side (AstraPlugins spec/games/link-v1.md): its rules, portable (no Windows, no ReShade, no
// socket) - tests/gamelink_tests.cpp runs them, gamelink.cpp puts what they say on a WebSocket. NOT the link to her
// engine (link.cpp, which draws her): this one talks to Astra's DAEMON, which tells her AI what happens in the game.
// A port of the Unity foundation's LinkClient (astra-bepinex src/Astra.Bridge.Core/LinkClient.cs, its rules and its
// margins under the daemon's limits). Its tools are the provider's: a call waits until the provider takes it on the
// game's thread, and is answered for it when it does not answer in time.
//   Json, parse()      a small JSON reader for the daemon's messages and the link file (size and depth bounded)
//   quote(), dump()    a JSON string; a value written back as JSON (a call's args, for the provider)
//   local_tool_name()  a tool's declared name, from the one Astra's AI calls it by (game_<hash8>_<name>)
//   LinkFile           astra-link.json: where the daemon listens, a one-time token, for which integration (§2)
//   Grants             what the person switched on for the game (`welcome`, `grants`)
//   Bucket             a token bucket: the rates, kept a little under the daemon's (§4)
//   flat_object()      what a provider hands over as an event's data or the context: one JSON object of plain values
//   Session            hello, welcome, resume, end, refusals; the context, events and quiet a provider hands over, the
//                      tool calls it takes and answers, and whether the player is alone in the world (`world`)
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace gamelink_rules
{
	constexpr const char *kSubprotocol = "astra-link.1";
	constexpr int kProtocolVersion = 1;
	constexpr size_t kMaxMessageBytes = 64 * 1024, kMaxEventBytes = 4 * 1024, kMaxContextBytes = 2 * 1024;
	/// A `result`, the whole message (link-v1.md §4): over it, the daemon hands the model `bad_result` whatever it says.
	constexpr size_t kMaxResultBytes = 16 * 1024;
	/// A link file is a few hundred bytes: anything larger is not one.
	constexpr size_t kMaxFileBytes = 4096;
	/// The closed list of event words in v1 (link-v1.md §5, the launcher's `link_limits::EVENT_WORDS`): an event is
	/// sent once, at the change; a state that lasts is the context, never an event.
	constexpr const char *kEventWords[] = {"session_started", "session_ended", "player_hurt", "player_fell", "player_died",
		"player_revived", "goal_reached", "work_ended"};

	inline bool is_event_word(const std::string &w)
	{
		for (const char *e : kEventWords)
			if (w == e)
				return true;
		return false;
	}

	/// The closed lists of an `end`'s reason and an `error`'s code (link-v1.md §4's table).
	constexpr const char *kEndReasons[] = {"withdrawn", "stopped", "replaced", "game_exited", "catalogue_stale"};
	constexpr const char *kErrorCodes[] = {"not_granted", "rate_limited", "too_large", "bad_schema", "unknown_event", "withdrawn"};
	/// The codes a game refuses a tool call with (link-v1.md §5 "Refusal codes"; the list is closed): a provider's
	/// other code goes as `failed`, as the daemon would hand any other to the model as `bad_result`.
	constexpr const char *kRefusalCodes[] = {"not_holding", "not_in_world", "player_dead", "busy", "not_alone", "no_tool",
		"tool_too_weak", "bag_full", "too_far", "limit_reached", "failed", "unknown_tool", "too_large", "unknown_target", "bad_args"};

	/// `w` when it is one of `list`, else "unknown": a word from the other end reaches the log (and say_once's keys)
	/// only from a closed list - never a line break into the log, nor a new key for every word a stranger on the
	/// port could make up (the stage B security review).
	template <size_t N>
	std::string known_word(const std::string *w, const char *const (&list)[N])
	{
		if (w != nullptr)
			for (const char *e : list)
				if (*w == e)
					return *w;
		return "unknown";
	}

	// ---- JSON ----------------------------------------------------------------------------------------------------

	struct Json
	{
		enum Kind
		{
			Null,
			Bool,
			Number,
			String,
			Array,
			Object
		} kind = Null;
		bool b = false;
		double n = 0;
		std::string s;
		std::vector<Json> items;
		std::vector<std::pair<std::string, Json>> members;

		const Json *get(const char *key) const
		{
			if (kind != Object)
				return nullptr;
			for (const auto &m : members)
				if (m.first == key)
					return &m.second;
			return nullptr;
		}
		/// The member `key` when it is a string; nullptr otherwise.
		const std::string *str(const char *key) const
		{
			const Json *v = get(key);
			return v != nullptr && v->kind == String ? &v->s : nullptr;
		}
		/// The member `key` when it is a number.
		bool num(const char *key, double &out) const
		{
			const Json *v = get(key);
			if (v == nullptr || v->kind != Number)
				return false;
			out = v->n;
			return true;
		}
		/// The member `key` is `true` (absent, or anything else, is false).
		bool flag(const char *key) const
		{
			const Json *v = get(key);
			return v != nullptr && v->kind == Bool && v->b;
		}
	};

	class JsonReader
	{
	public:
		JsonReader(const char *p, const char *end) : m_p(p), m_end(end) {}

		bool document(Json &out)
		{
			if (!value(out, 0))
				return false;
			space();
			return m_p == m_end;
		}

	private:
		static constexpr int kMaxDepth = 16;
		const char *m_p, *m_end;

		void space()
		{
			while (m_p < m_end && (*m_p == ' ' || *m_p == '\t' || *m_p == '\n' || *m_p == '\r'))
				++m_p;
		}
		bool literal(const char *word)
		{
			for (const char *w = word; *w != 0; ++w, ++m_p)
				if (m_p >= m_end || *m_p != *w)
					return false;
			return true;
		}
		static void utf8(std::string &s, uint32_t c)
		{
			if (c < 0x80)
				s += char(c);
			else if (c < 0x800)
			{
				s += char(0xC0 | (c >> 6));
				s += char(0x80 | (c & 0x3F));
			}
			else if (c < 0x10000)
			{
				s += char(0xE0 | (c >> 12));
				s += char(0x80 | ((c >> 6) & 0x3F));
				s += char(0x80 | (c & 0x3F));
			}
			else
			{
				s += char(0xF0 | (c >> 18));
				s += char(0x80 | ((c >> 12) & 0x3F));
				s += char(0x80 | ((c >> 6) & 0x3F));
				s += char(0x80 | (c & 0x3F));
			}
		}
		bool hex4(uint32_t &out)
		{
			out = 0;
			for (int i = 0; i < 4; ++i, ++m_p)
			{
				if (m_p >= m_end)
					return false;
				const char c = *m_p;
				out <<= 4;
				if (c >= '0' && c <= '9')
					out |= uint32_t(c - '0');
				else if (c >= 'a' && c <= 'f')
					out |= uint32_t(c - 'a' + 10);
				else if (c >= 'A' && c <= 'F')
					out |= uint32_t(c - 'A' + 10);
				else
					return false;
			}
			return true;
		}
		bool string(std::string &out)
		{
			if (m_p >= m_end || *m_p != '"')
				return false;
			++m_p;
			while (m_p < m_end)
			{
				const unsigned char c = static_cast<unsigned char>(*m_p++);
				if (c == '"')
					return true;
				if (c < 0x20)
					return false;
				if (c != '\\')
				{
					out += char(c);
					continue;
				}
				if (m_p >= m_end)
					return false;
				const char e = *m_p++;
				switch (e)
				{
				case '"': out += '"'; break;
				case '\\': out += '\\'; break;
				case '/': out += '/'; break;
				case 'b': out += '\b'; break;
				case 'f': out += '\f'; break;
				case 'n': out += '\n'; break;
				case 'r': out += '\r'; break;
				case 't': out += '\t'; break;
				case 'u':
				{
					uint32_t u;
					if (!hex4(u))
						return false;
					if (u >= 0xD800 && u <= 0xDBFF)
					{
						uint32_t lo;
						if (m_end - m_p < 6 || m_p[0] != '\\' || m_p[1] != 'u')
							return false;
						m_p += 2;
						if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF)
							return false;
						u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
					}
					else if (u >= 0xDC00 && u <= 0xDFFF)
						return false;
					utf8(out, u);
					break;
				}
				default: return false;
				}
			}
			return false;
		}
		bool number(double &out)
		{
			const char *start = m_p;
			if (m_p < m_end && *m_p == '-')
				++m_p;
			if (m_p >= m_end || *m_p < '0' || *m_p > '9')
				return false;
			while (m_p < m_end && ((*m_p >= '0' && *m_p <= '9') || *m_p == '.' || *m_p == 'e' || *m_p == 'E' || *m_p == '+' || *m_p == '-'))
				++m_p;
			// from_chars, never strtod: a game may have set a locale whose decimal mark is a comma
			const auto r = std::from_chars(start, m_p, out);
			return r.ec == std::errc() && r.ptr == m_p && std::isfinite(out);
		}
		bool value(Json &out, int depth)
		{
			if (depth > kMaxDepth)
				return false;
			space();
			if (m_p >= m_end)
				return false;
			switch (*m_p)
			{
			case 'n': out.kind = Json::Null; return literal("null");
			case 't': out.kind = Json::Bool; out.b = true; return literal("true");
			case 'f': out.kind = Json::Bool; out.b = false; return literal("false");
			case '"': out.kind = Json::String; return string(out.s);
			case '[':
			{
				out.kind = Json::Array;
				++m_p;
				space();
				if (m_p < m_end && *m_p == ']')
				{
					++m_p;
					return true;
				}
				for (;;)
				{
					out.items.emplace_back();
					if (!value(out.items.back(), depth + 1))
						return false;
					space();
					if (m_p >= m_end)
						return false;
					if (*m_p == ']')
					{
						++m_p;
						return true;
					}
					if (*m_p++ != ',')
						return false;
				}
			}
			case '{':
			{
				out.kind = Json::Object;
				++m_p;
				space();
				if (m_p < m_end && *m_p == '}')
				{
					++m_p;
					return true;
				}
				for (;;)
				{
					space();
					std::string key;
					if (!string(key))
						return false;
					space();
					if (m_p >= m_end || *m_p++ != ':')
						return false;
					out.members.emplace_back(std::move(key), Json());
					if (!value(out.members.back().second, depth + 1))
						return false;
					space();
					if (m_p >= m_end)
						return false;
					if (*m_p == '}')
					{
						++m_p;
						return true;
					}
					if (*m_p++ != ',')
						return false;
				}
			}
			default: out.kind = Json::Number; return number(out.n);
			}
		}
	};

	/// `text` as one JSON value (nothing after it but white space). False: not JSON, or nested deeper than 16.
	inline bool parse(const std::string &text, Json &out)
	{
		out = Json();
		JsonReader r(text.data(), text.data() + text.size());
		return r.document(out);
	}

	/// `s` as a JSON string, quotes included.
	inline std::string quote(const std::string &s)
	{
		std::string out = "\"";
		for (const char ch : s)
		{
			const unsigned char c = static_cast<unsigned char>(ch);
			if (c == '"' || c == '\\')
			{
				out += '\\';
				out += char(c);
			}
			else if (c < 0x20)
			{
				char u[8];
				std::snprintf(u, sizeof u, "\\u%04x", c);
				out += u;
			}
			else
				out += char(c);
		}
		return out + "\"";
	}

	/// `v` written back as JSON: what was read, in its order (a key twice stays twice); a number in its shortest form
	/// that reads back the same, and one that is not finite (read from 1e999) as null, never a word JSON has not.
	inline void dump(const Json &v, std::string &out)
	{
		switch (v.kind)
		{
		case Json::Null:
			out += "null";
			break;
		case Json::Bool:
			out += v.b ? "true" : "false";
			break;
		case Json::Number:
		{
			char b[40];
			const auto r = std::to_chars(b, b + sizeof b, v.n);
			out += std::isfinite(v.n) && r.ec == std::errc() ? std::string(b, r.ptr) : std::string("null");
			break;
		}
		case Json::String:
			out += quote(v.s);
			break;
		case Json::Array:
			out += '[';
			for (size_t i = 0; i < v.items.size(); ++i)
			{
				if (i > 0)
					out += ',';
				dump(v.items[i], out);
			}
			out += ']';
			break;
		case Json::Object:
			out += '{';
			for (size_t i = 0; i < v.members.size(); ++i)
			{
				if (i > 0)
					out += ',';
				out += quote(v.members[i].first) + ':';
				dump(v.members[i].second, out);
			}
			out += '}';
			break;
		}
	}
	inline std::string dump(const Json &v)
	{
		std::string out;
		dump(v, out);
		return out;
	}

	/// The name a tool was declared with (`manifest.md` §2.6), from the one Astra's AI calls it by: the daemon sends
	/// `game_<hash8>_<name>` (link-v1.md §5 "Tools"); any other name as it is (LinkClient.LocalToolName).
	inline std::string local_tool_name(const std::string &exposed)
	{
		if (exposed.size() <= 14 || exposed.compare(0, 5, "game_") != 0 || exposed[13] != '_')
			return exposed;
		for (size_t i = 5; i < 13; ++i)
			if (!((exposed[i] >= '0' && exposed[i] <= '9') || (exposed[i] >= 'a' && exposed[i] <= 'f')))
				return exposed;
		return exposed.substr(14);
	}

	/// A tool's declared name: 1 to 32 characters of [a-z0-9_] (`manifest.md` §2.6).
	inline bool tool_name(const std::string &n)
	{
		if (n.empty() || n.size() > 32)
			return false;
		for (const char c : n)
			if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
				return false;
		return true;
	}

	/// What a provider hands over as the context or an event's data: one JSON object whose values are plain - a
	/// string, a number, true or false (the restricted schema profile, link-v1.md §6, admits no nested object or
	/// array, and no null). Its schema is the integration's; the daemon checks it against that, this only keeps what
	/// cannot be one off the wire. "" is taken as {}.
	inline bool flat_object(const std::string &json)
	{
		if (json.empty())
			return true;
		Json v;
		if (!parse(json, v) || v.kind != Json::Object)
			return false;
		std::set<std::string> keys;
		for (const auto &m : v.members)
		{
			const Json::Kind k = m.second.kind;
			if (k != Json::String && k != Json::Number && k != Json::Bool)
				return false;
			if (!keys.insert(m.first).second)
				return false; // a key twice: which one the daemon reads is its parser's choice, never ours
		}
		return true;
	}

	// ---- the link file -------------------------------------------------------------------------------------------

	/// astra-link.json (link-v1.md §2): the launcher writes it at every Play through Astra, for a game integration
	/// from the signed catalogue only. No file: no Link at all, the integration runs presentation-only.
	struct LinkFile
	{
		std::string host = "127.0.0.1", path = "/", token, integration, game;
		int port = 0;
		int64_t issued_unix_ms = 0, expires_unix_ms = 0;
	};

	/// `text` read as a link file for `integration` at `now_unix_ms`. False, with `why` for the log, when it is not
	/// one, names another host or integration, carries no usable token, or expired. The url is
	/// `ws://127.0.0.1:<port>/<path>` and nothing else: the path goes into the request line as it is.
	inline bool read_link_file(const std::string &text, const std::string &integration, int64_t now_unix_ms, LinkFile &out, std::string &why)
	{
		out = LinkFile();
		if (text.size() > kMaxFileBytes)
		{
			why = "it is larger than a link file ever is";
			return false;
		}
		Json m;
		if (!parse(text, m) || m.kind != Json::Object)
		{
			why = "it is not a JSON object";
			return false;
		}
		double schema = 0;
		if (!m.num("schema", schema) || schema != 1)
		{
			why = "its schema is not 1";
			return false;
		}
		const std::string *url = m.str("url");
		const std::string prefix = "ws://127.0.0.1:";
		if (url == nullptr || url->compare(0, prefix.size(), prefix) != 0)
		{
			why = "its url is not ws://127.0.0.1:<port>/<path>";
			return false;
		}
		const size_t slash = url->find('/', prefix.size());
		const std::string port = url->substr(prefix.size(), slash == std::string::npos ? std::string::npos : slash - prefix.size());
		int p = 0;
		const auto r = std::from_chars(port.data(), port.data() + port.size(), p);
		if (port.empty() || port.size() > 5 || r.ec != std::errc() || r.ptr != port.data() + port.size() || p < 1 || p > 65535)
		{
			why = "its url has no port 1-65535";
			return false;
		}
		const std::string path = slash == std::string::npos ? "/" : url->substr(slash);
		for (const char c : path)
			if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-' || c == '_' || c == '.' || c == '~'))
			{
				why = "its url has a path this client does not send";
				return false;
			}
		const std::string *token = m.str("token");
		bool printable = token != nullptr && !token->empty() && token->size() <= 512;
		if (printable)
			for (const char c : *token)
				if (c < 0x21 || c > 0x7E)
					printable = false;
		if (!printable)
		{
			why = "it holds no usable token";
			return false;
		}
		const std::string *id = m.str("integration");
		if (id == nullptr || id->empty() || (!integration.empty() && *id != integration))
		{
			why = "it is for the integration '" + (id != nullptr ? id->substr(0, 80) : std::string("(none)")) + "', not '" + integration + "'";
			return false;
		}
		double expires = 0, issued = 0;
		if (!m.num("expires_unix_ms", expires) || expires <= 0)
		{
			why = "it does not say when it expires";
			return false;
		}
		if (double(now_unix_ms) >= expires)
		{
			why = "it expired " + std::to_string(int64_t((double(now_unix_ms) - expires) / 1000)) + " s ago (left from an earlier Play?)";
			return false;
		}
		m.num("issued_unix_ms", issued);
		out.port = p;
		out.path = path;
		out.token = *token;
		out.integration = *id;
		if (const std::string *game = m.str("game"))
			out.game = *game;
		out.issued_unix_ms = int64_t(issued);
		out.expires_unix_ms = int64_t(expires);
		why.clear();
		return true;
	}

	// ---- grants and rates ----------------------------------------------------------------------------------------

	/// What a live session is granted (`welcome.granted`, `grants`): what the person switched on for the game, within
	/// what the signed catalogue entry declares.
	struct Grants
	{
		std::vector<std::string> tools, triggers, events;
		bool context = false, skill = false, speaks = false, talk = false, acts = false;

		bool has_event(const std::string &w) const { return std::find(events.begin(), events.end(), w) != events.end(); }
		std::string describe() const
		{
			auto list = [](const std::vector<std::string> &v) {
				std::string s;
				for (const auto &x : v)
					s += (s.empty() ? "" : ", ") + x;
				return "[" + s + "]";
			};
			return "events " + list(events) + ", context " + (context ? "yes" : "no") + ", speaks " + (speaks ? "yes" : "no") +
				", tools " + list(tools) + ", triggers " + list(triggers);
		}
	};

	inline Grants grants_of(const Json *g)
	{
		Grants out;
		if (g == nullptr || g->kind != Json::Object)
			return out;
		auto strings = [g](const char *key, std::vector<std::string> &to) {
			const Json *a = g->get(key);
			if (a == nullptr || a->kind != Json::Array)
				return;
			for (const Json &i : a->items)
				if (i.kind == Json::String && to.size() < 64)
					to.push_back(i.s);
		};
		strings("tools", out.tools);
		strings("triggers", out.triggers);
		strings("events", out.events);
		out.context = g->flag("context");
		out.skill = g->flag("skill");
		out.speaks = g->flag("speaks");
		out.talk = g->flag("talk");
		out.acts = g->flag("acts");
		return out;
	}

	/// A token bucket: `capacity` messages at once, refilled at `per_second`. Seconds are the caller's clock.
	struct Bucket
	{
		double capacity = 1, per_second = 1, tokens = 1, at = NAN;

		Bucket(double c, double r) { reset(c, r); }
		void reset(double c, double r)
		{
			capacity = c;
			per_second = r;
			tokens = c;
			at = NAN;
		}
		void refill(double now)
		{
			if (!std::isnan(at) && now > at)
				tokens = std::min(capacity, tokens + (now - at) * per_second);
			at = now;
		}
		bool ready(double now)
		{
			refill(now);
			return tokens >= 1;
		}
		void take(double now)
		{
			refill(now);
			tokens -= 1;
		}
		/// A message that goes whatever the rate (a result): the debt it leaves, at most a second's worth, holds back
		/// what the game itself sends.
		void force(double now)
		{
			refill(now);
			tokens = std::max(tokens - 1, -per_second);
		}
	};

	// ---- the session ---------------------------------------------------------------------------------------------

	/// A tool call from Astra's AI, as the provider takes it: the daemon's id, the tool's declared name, its args (one
	/// JSON object, the daemon held it to the tool's `params` schema).
	struct Call
	{
		std::string id, tool, args;
	};

	/// One integration's Link, across its connections: the file's token is spent by the first `hello`, a dropped
	/// connection resumes with the `resume` the last `welcome` gave (link-v1.md §3), `end` stops it for good. Every
	/// method may be called from any thread (one lock). Times: `now_ms`, a monotonic clock in milliseconds.
	class Session
	{
	public:
		/// A connection with no `welcome` this long after its `hello` is dropped (the daemon closes it at 5 s too).
		static constexpr int64_t kWelcomeWithinMs = 5000;
		/// Refused resumes in a row before the link file is read again for a new token (a restarted daemon).
		static constexpr int kResumeTries = 3;
		/// A call not answered this long after it arrived is answered for the provider: `busy` while untaken (a
		/// loading screen, a game thread that does not come round), `failed` once taken. The daemon waits 10 s; the
		/// second left is for the way back (LinkClient's CallTimeoutSeconds - 1).
		static constexpr int64_t kCallWithinMs = 9000;
		/// Calls waiting at once; one more is answered `busy` (the daemon makes at most 4 game calls a turn).
		static constexpr size_t kMaxWaitingCalls = 16;

		/// `log` takes one line at a time (under the session's lock: it must not call back into the session).
		Session(std::string integration, std::string client, std::function<void(const std::string &)> log)
			: m_integration(std::move(integration)), m_client(std::move(client)), m_log(std::move(log))
		{
		}

		const std::string &integration() const { return m_integration; }

		/// A link file read for this integration (the first, or one read again for a new token).
		void set_file(const LinkFile &f)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_file = f;
			m_hasFile = true;
		}
		LinkFile file() const
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_file;
		}
		/// The next connection cannot say hello with what is held (no resume, and the file's token is spent): read
		/// the file again for a new one (a new Play writes it, and may name a new port).
		bool needs_new_file() const
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return !m_over && m_resume.empty() && (!m_hasFile || m_file.token == m_spent);
		}

		/// A connection opened: its `hello` (the resume while one is held, else the file's token), or "" when there is
		/// nothing to say it with - the session is then over (until the next Play's game start).
		std::string on_open(int64_t now_ms, int64_t now_unix_ms)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_live = false;
			m_welcomed = false;
			m_helloAt = now_ms;
			m_tokenUsed.clear();
			m_resumeUsed.clear();
			if (m_over)
				return std::string();
			std::string h = "{\"t\":\"hello\",";
			if (!m_resume.empty())
			{
				m_resumeUsed = m_resume;
				h += "\"resume\":" + quote(m_resume);
			}
			else if (m_hasFile && m_file.token != m_spent)
			{
				if (now_unix_ms >= m_file.expires_unix_ms)
				{
					stop_locked("the link file expired before Astra answered; Link is off until the next Play");
					return std::string();
				}
				m_tokenUsed = m_file.token;
				h += "\"token\":" + quote(m_file.token);
			}
			else
			{
				stop_locked(m_spent.empty() ? "no usable link file; Link is off"
											: "the session cannot be resumed and the link file holds no new token; Link is off until the next Play");
				return std::string();
			}
			m_connected = true;
			say_state(std::string("connected, ") + (m_tokenUsed.empty() ? "resuming" : "hello"));
			return h + ",\"integration\":" + quote(m_integration) + ",\"v\":" + std::to_string(kProtocolVersion) + ",\"client\":" + quote(m_client) + "}";
		}

		/// One message from the daemon. Unknown kinds and fields are ignored (link-v1.md §4).
		void on_text(const std::string &text, int64_t now_ms)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			// the socket drops a connection whose message is over this before it gets here (gamelink.cpp gives
			// WsClient the same cap): a second line, for a client started without it
			if (text.size() > kMaxMessageBytes)
			{
				say_once("big", "a message larger than 64 KiB from Astra, ignored");
				return;
			}
			Json m;
			if (!parse(text, m) || m.kind != Json::Object)
			{
				say_once("unreadable", "an unreadable message from Astra, ignored");
				return;
			}
			const std::string *t = m.str("t");
			if (t == nullptr)
				return;
			if (*t == "welcome")
			{
				const std::string *resume = m.str("resume");
				if (m_over || m_live || resume == nullptr || resume->empty())
					return;
				if (!m_tokenUsed.empty())
					m_spent = m_tokenUsed;
				m_resume = *resume;
				m_grants = grants_of(m.get("granted"));
				adopt_limits(m.get("limits"));
				m_live = true;
				m_welcomed = true;
				++m_sessions;
				m_aloneHeard = false; // after every welcome, a resume's too, Astra takes the player as not alone until told
				say_states_again(false);
				say_state("session live (" + m_grants.describe() + ")");
			}
			else if (*t == "grants")
			{
				if (!m_live)
					return;
				m_grants = grants_of(m.get("granted"));
				say_states_again(false); // a switch turned on again knows nothing yet
				say("granted now: " + m_grants.describe());
			}
			else if (*t == "end")
			{
				m_endReason = known_word(m.str("reason"), kEndReasons);
				stop_locked("Astra ended the session (" + m_endReason + "); Link is off until the next Play");
			}
			else if (*t == "error")
			{
				const std::string c = known_word(m.str("code"), kErrorCodes);
				say_once("error:" + c, "Astra refused a message (" + c + ")");
				if (c == "rate_limited")
				{
					// a dropped `alone` leaves Astra taking the player as not alone (it never drops "not alone")
					m_aloneHeard = false;
					say_states_again(true);
				}
				if (c == "not_granted" && !m_live)
				{
					// its hello refused: a token it will never take again, or a resume it does not know
					if (!m_tokenUsed.empty())
						m_spent = m_tokenUsed;
					if (!m_resumeUsed.empty() && m_resume == m_resumeUsed)
						m_resume.clear();
				}
			}
			else if (*t == "call")
			{
				// a tool the provider runs waits for it to take the call on the game's thread; any other is answered
				// at once, so the daemon never waits out its 10 s for nothing
				const std::string *id = m.str("id");
				if (!m_live || id == nullptr || id->empty() || id->size() > 128)
					return;
				for (const Waiting &w : m_calls)
					if (w.call.id == *id)
						return; // the same call twice: it is answered once
				const std::string *exposed = m.str("tool");
				const std::string name = exposed != nullptr ? local_tool_name(*exposed) : std::string();
				const Json *args = m.get("args");
				if (std::find(m_tools.begin(), m_tools.end(), name) == m_tools.end())
					reply_locked(*id, false, "unknown_tool", now_ms);
				else if (args != nullptr && args->kind != Json::Object)
					reply_locked(*id, false, "bad_args", now_ms); // the daemon sends an object (its params schema's)
				else if (m_calls.size() >= kMaxWaitingCalls)
					reply_locked(*id, false, "busy", now_ms);
				else
					m_calls.push_back(Waiting{Call{*id, name, args != nullptr ? dump(*args) : std::string("{}")}, now_ms, false});
			}
		}

		/// The connection closed (the daemon, the network, or this side dropping it).
		void on_close()
		{
			std::lock_guard<std::mutex> lock(m_lock);
			if (!m_connected)
				return;
			m_connected = false;
			const bool was_live = m_live;
			m_live = false;
			m_replies.clear();
			m_events.clear();
			m_calls.clear(); // nobody waits for their answers: the daemon's pending calls went with the connection
			if (m_over)
				return;
			if (!m_welcomed && !m_resumeUsed.empty() && m_resume == m_resumeUsed && ++m_resumeRefusals >= kResumeTries)
			{
				m_resume.clear(); // the daemon does not know it (restarted?): back to the file
				m_resumeRefusals = 0;
			}
			if (m_welcomed)
				m_resumeRefusals = 0;
			say_state(was_live ? "the session dropped; resuming" : "Astra closed the connection before answering hello");
		}

		/// The connection should be dropped: no `welcome` within kWelcomeWithinMs of its `hello`.
		bool should_drop(int64_t now_ms) const
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_connected && !m_welcomed && !m_over && now_ms - m_helloAt > kWelcomeWithinMs;
		}

		/// What to send now, in order: "not alone" (it takes the game tools away: it never waits), answers to calls
		/// (a call the provider did not answer in time is answered for it here), the events handed over, then the
		/// context, quiet and "alone" when due and their rates allow (the newest value waits for its rate, never
		/// dropped for it).
		std::vector<std::string> take_outgoing(int64_t now_ms)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			std::vector<std::string> out;
			if (!m_live)
				return out;
			const double now = seconds(now_ms);
			if (m_aloneDue && m_grants.acts && !m_aloneOn)
			{
				if (m_aloneHeard)
				{
					m_overall.force(now);
					out.push_back("{\"t\":\"world\",\"alone\":false}");
					m_aloneSaid = true;
					m_aloneHeard = false;
				}
				m_aloneDue = false; // not heard: Astra already takes the player as not alone, nothing to say
			}
			expire_calls_locked(now_ms);
			for (auto &r : m_replies)
				out.push_back(std::move(r));
			m_replies.clear();
			for (auto &e : m_events)
				out.push_back(std::move(e));
			m_events.clear();
			if (m_contextDue && m_grants.context && !m_context.empty() && take_both(m_contextRate, now))
			{
				out.push_back("{\"t\":\"context\",\"data\":" + m_context + "}");
				m_contextDue = false;
			}
			if (m_quietDue && m_grants.speaks && take_both(m_quietRate, now))
			{
				out.push_back(std::string("{\"t\":\"quiet\",\"on\":") + (m_quietOn ? "true" : "false") + "}");
				m_quietDue = false;
				m_quietSaid = true;
			}
			if (m_aloneDue && m_grants.acts && m_aloneOn && take_both(m_worldRate, now))
			{
				out.push_back("{\"t\":\"world\",\"alone\":true}");
				m_aloneDue = false;
				m_aloneSaid = true;
				m_aloneHeard = true;
			}
			return out;
		}

		// ---- what the provider hands over ----

		/// What the game is like now: one JSON object under the integration's declared context schema; it replaces the
		/// last value, and goes again at the start of every session. The same value again is nothing new. False: not a
		/// flat object, or larger than 2 KiB as a message.
		bool context(const std::string &json)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			const std::string data = json.empty() ? "{}" : json;
			if (!flat_object(data))
			{
				say_once("context-shape", "the provider's context is not one JSON object of plain values: not sent");
				return false;
			}
			if (data.size() + 24 > kMaxContextBytes)
			{
				say_once("context-big", "the provider's context is larger than 2 KiB: not sent");
				return false;
			}
			if (data == m_context)
				return true;
			m_context = data;
			m_contextDue = true;
			return true;
		}

		/// `word` just happened (one of kEventWords, once, at the change). False - and nothing sent - when no session
		/// is live, the person has not granted that event, the word is not a v1 word, the data is not a flat object or
		/// larger than 4 KiB, or the rate is spent (under 2 a second, bursts of 5).
		bool event(const std::string &word, const std::string &json, int64_t now_ms)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			if (!is_event_word(word))
			{
				// one key for them all; the word shown only in its [a-z0-9_] letters
				std::string shown;
				for (const char ch : word.substr(0, 32))
					if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_')
						shown += ch;
				say_once("word", "'" + shown + "' is not an Astra Link v1 event word: not sent (said once for any such word)");
				return false;
			}
			if (!m_live || !m_grants.has_event(word))
				return false;
			const std::string data = json.empty() ? "{}" : json;
			if (!flat_object(data))
			{
				say_once("event-shape:" + word, "the event '" + word + "' data is not one JSON object of plain values: not sent");
				return false;
			}
			std::string msg = "{\"t\":\"event\",\"name\":" + quote(word) + ",\"data\":" + data + "}";
			if (msg.size() > kMaxEventBytes || msg.size() > m_maxMessageBytes)
			{
				say_once("event-big:" + word, "the event '" + word + "' is larger than 4 KiB: not sent");
				return false;
			}
			if (m_events.size() >= 16 || !take_both(m_eventRate, seconds(now_ms)))
			{
				say_once("event-rate", "events over the rate, dropped (said once)");
				return false;
			}
			m_events.push_back(std::move(msg));
			return true;
		}

		/// The game is in a menu, a cutscene or paused (`on`), or play resumed: Astra does not speak on her own
		/// meanwhile. Goes when it changes (under twice a second, the newest wins) and again at every session while on.
		void quiet(bool on)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			if (m_quietOn == on && !m_quietDue)
				return;
			m_quietOn = on;
			m_quietDue = true;
		}

		/// The tools the provider runs, by their declared names (tool_name(); others are skipped, said once): a call
		/// for any other is answered `unknown_tool` at once, and so is every call until the provider names one. Each
		/// call replaces the list.
		void tools(const std::vector<std::string> &names)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			std::vector<std::string> kept;
			for (const std::string &n : names)
			{
				if (!tool_name(n))
				{
					say_once("tool-name", "a tool name the provider gave is not 1-32 characters of [a-z0-9_]: skipped (said once)");
					continue;
				}
				if (std::find(kept.begin(), kept.end(), n) == kept.end() && kept.size() < 64)
					kept.push_back(n);
			}
			if (kept == m_tools)
				return;
			m_tools = kept;
			std::string list;
			for (const std::string &n : m_tools)
				list += (list.empty() ? "" : ", ") + n;
			say("the provider runs the tools [" + list + "]");
		}

		/// The oldest call waiting for the provider (false: none). Taken, it is the provider's to answer with
		/// result() within kCallWithinMs of its arrival; past that it is answered `failed` for it.
		bool take_call(Call &out, int64_t now_ms)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			expire_calls_locked(now_ms);
			for (Waiting &w : m_calls)
				if (!w.taken)
				{
					w.taken = true;
					out = w.call;
					return true;
				}
			return false;
		}

		/// The provider's answer to a call it took: `ok` with `json` the result's data - one JSON object under the
		/// tool's `result` schema ("" = {}) - or a refusal with `json` its code (kRefusalCodes; any other goes as
		/// `failed`). Data that is not one object goes as `failed`, and a result over 16 KiB as `too_large`; each said
		/// once in the log. False: that call is not waiting for an answer (its session is gone, it was answered, or
		/// answered for its time).
		bool result(const std::string &id, bool ok, const std::string &json, int64_t now_ms)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			auto it = std::find_if(m_calls.begin(), m_calls.end(), [&](const Waiting &w) { return w.taken && w.call.id == id; });
			if (it == m_calls.end())
			{
				say_once("late", "an answer to a call that no longer waits (late, or its session gone): dropped (said once)");
				return false;
			}
			const std::string tool = it->call.tool;
			m_calls.erase(it);
			if (ok)
			{
				const std::string data = json.empty() ? "{}" : json;
				Json v;
				if (!parse(data, v) || v.kind != Json::Object)
				{
					say_once("result-shape:" + tool, "the tool '" + tool + "' answered with data that is not one JSON object: sent as failed");
					reply_locked(id, false, "failed", now_ms);
				}
				else
					reply_locked(id, true, data, now_ms);
			}
			else
			{
				const std::string code = known_word(&json, kRefusalCodes);
				if (code == "unknown")
					say_once("result-code:" + tool, "the tool '" + tool + "' refused with a code not on link-v1's list: sent as failed");
				reply_locked(id, false, code == "unknown" ? "failed" : code, now_ms);
			}
			return true;
		}

		/// Whether the player is alone in the world (link-v1.md §4 `world`): the game hosts it and no other player is
		/// in it. Astra offers the `danger = "game"` tools only while the last `world` said so, and takes the player as
		/// not alone at every new session: this goes while "She may act in the game" is granted, when it changes and
		/// again at every session. "Alone" waits for its rate (once a second); "not alone" never waits.
		void world(bool alone)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			if (m_aloneOn == alone && !m_aloneDue)
				return;
			m_aloneOn = alone;
			m_aloneDue = true;
		}

		// ---- what is known ----

		bool live() const
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_live;
		}
		bool over() const
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_over;
		}
		Grants grants() const
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_live ? m_grants : Grants();
		}
		/// How many sessions were welcomed (a resume's too).
		int sessions() const
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_sessions;
		}
		/// The last state line (for the overlay).
		std::string state() const
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_state;
		}
		/// Stop for good (the add-on unloads, or the file is unusable), with a line for the log.
		void stop(const std::string &why)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			stop_locked(why);
		}

	private:
		static double seconds(int64_t ms) { return double(ms) / 1000.0; }

		bool take_both(Bucket &own, double now)
		{
			if (!m_overall.ready(now) || !own.ready(now))
				return false;
			m_overall.take(now);
			own.take(now);
			return true;
		}
		/// A new session, a switch turned on again, or a refusal for the rate: the context and a standing quiet are
		/// said again (a new session takes quiet as off; after a refusal a quiet said either way may have been lost).
		void say_states_again(bool refused)
		{
			if (!m_context.empty())
				m_contextDue = true;
			m_quietDue = m_quietDue || m_quietOn || (refused && m_quietSaid);
			// "alone" as quiet: a new session takes the player as not alone; a dropped "not alone" would leave the game
			// tools on
			m_aloneDue = m_aloneDue || m_aloneOn || (refused && m_aloneSaid);
		}
		/// A `result` for call `id`: `ok` with `body` its data (one JSON object), or a refusal with `body` its code. It
		/// goes whatever the rate (the daemon waits for it); one over 16 KiB goes as `too_large`.
		void reply_locked(const std::string &id, bool ok, const std::string &body, int64_t now_ms)
		{
			std::string msg = "{\"t\":\"result\",\"id\":" + quote(id) + ",\"ok\":" + (ok ? "true,\"data\":" + body : "false,\"error\":" + quote(body)) + "}";
			if (msg.size() > std::min(kMaxResultBytes, m_maxMessageBytes))
			{
				say_once("result-big", "a tool's result is larger than 16 KiB: sent as too_large (said once)");
				msg = "{\"t\":\"result\",\"id\":" + quote(id) + ",\"ok\":false,\"error\":\"too_large\"}";
			}
			m_overall.force(seconds(now_ms));
			m_replies.push_back(std::move(msg));
		}
		/// Calls that waited kCallWithinMs are answered for the provider and forgotten.
		void expire_calls_locked(int64_t now_ms)
		{
			for (auto it = m_calls.begin(); it != m_calls.end();)
			{
				if (now_ms - it->at <= kCallWithinMs)
				{
					++it;
					continue;
				}
				if (it->taken)
					say_once("slow:" + it->call.tool, "the tool '" + it->call.tool + "' was not answered within 9 s: answered failed (said once)");
				else
					say_once("untaken", "a call waited 9 s for the game to take it: answered busy (said once)");
				reply_locked(it->call.id, false, it->taken ? "failed" : "busy", now_ms);
				it = m_calls.erase(it);
			}
		}
		void adopt_limits(const Json *l)
		{
			if (l == nullptr)
				return;
			double bytes = 0, rate = 0;
			if (l->num("max_message_bytes", bytes) && bytes >= 1024)
				m_maxMessageBytes = size_t(std::min<double>(double(kMaxMessageBytes), bytes));
			// a daemon slower than 50 a second: the same margin under its rate
			if (l->num("max_messages_per_second", rate) && rate >= 1 && rate < 50)
				m_overall.reset(std::max(1.0, std::floor(rate / 5)), rate * 0.76);
		}
		void stop_locked(const std::string &why)
		{
			if (m_over)
				return;
			m_over = true;
			m_live = false;
			m_calls.clear();
			say_state(why);
		}
		void say(const std::string &line)
		{
			if (m_log)
				m_log("Astra Link: " + line);
		}
		void say_state(const std::string &s)
		{
			if (s == m_state)
				return;
			m_state = s;
			say(s);
		}
		void say_once(const std::string &key, const std::string &line)
		{
			if (m_said.insert(key).second)
				say(line);
		}

		mutable std::mutex m_lock;
		const std::string m_integration, m_client;
		std::function<void(const std::string &)> m_log;

		LinkFile m_file;
		bool m_hasFile = false;
		std::string m_spent, m_resume, m_tokenUsed, m_resumeUsed, m_endReason, m_state;
		bool m_connected = false, m_live = false, m_welcomed = false, m_over = false;
		int64_t m_helloAt = 0;
		int m_resumeRefusals = 0, m_sessions = 0;
		Grants m_grants;
		size_t m_maxMessageBytes = kMaxMessageBytes;
		std::set<std::string> m_said;

		// the rates: a little under the daemon's 50 a second overall, events ≤2/s, context ≤1/s (LinkClient.cs)
		Bucket m_overall{10, 38}, m_eventRate{5, 1.8}, m_contextRate{1, 0.8}, m_quietRate{1, 1.8}, m_worldRate{1, 0.9};
		std::vector<std::string> m_replies, m_events;
		std::string m_context;
		bool m_contextDue = false;
		bool m_quietOn = false, m_quietDue = false, m_quietSaid = false;
		// `world`: what the provider said (on), owed (due), said at all (said), and Astra last heard "alone" (heard)
		bool m_aloneOn = false, m_aloneDue = false, m_aloneSaid = false, m_aloneHeard = false;

		// the tool calls: the provider's tools, and the calls waiting for it (taken: it is running one)
		struct Waiting
		{
			Call call;
			int64_t at = 0;
			bool taken = false;
		};
		std::vector<std::string> m_tools;
		std::vector<Waiting> m_calls;
	};
}
