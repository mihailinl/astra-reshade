#pragma once
// Where she comes back to a body: while the player runs she flies as a star, and when he slows her engine says where the
// star is ({"t":"gather","pos":[x,y,z]}, BRIDGE.md). The provider puts her body on the floor there at once
// (astra_provider_gather, astra_provider_cut), so she gathers where she flew and not behind him. A provider on the pipe
// only writes (a read would hold its game up), so it names a small file (the S line) and the add-on keeps one record in it.
// Portable: tests/core_tests.cpp runs it. link.cpp hears the engine and writes the file.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace gather_rules
{
	/// A point older than this is not acted on: her engine has stopped waiting for it (the star went to her body).
	constexpr int64_t kLateMs = 500;

	enum class Said
	{
		not_gather, // another message, or one that says nothing readable
		over,       // "pos":null - she has gathered, or he runs again
		at,         // a point
	};

	inline bool is(const std::string &m) { return m.rfind("{\"t\":\"gather\"", 0) == 0; }

	/// Reads the engine's message; `pos` as the engine gives it (its own origin).
	inline Said read(const std::string &m, double pos[3])
	{
		if (!is(m))
			return Said::not_gather;
		const char *key = "\"pos\":";
		const size_t at = m.find(key);
		if (at == std::string::npos)
			return Said::not_gather;
		const char *p = m.c_str() + at + std::strlen(key);
		if (std::strncmp(p, "null", 4) == 0)
			return Said::over;
		double v[3];
		for (int i = 0; i < 3; ++i)
		{
			if (*p != (i == 0 ? '[' : ','))
				return Said::not_gather;
			char *end = nullptr;
			v[i] = std::strtod(++p, &end);
			if (end == p || !std::isfinite(v[i]))
				return Said::not_gather;
			p = end;
		}
		if (*p != ']')
			return Said::not_gather;
		std::memcpy(pos, v, sizeof(v));
		return Said::at;
	}

	/// The gathering there is now.
	struct Point
	{
		unsigned n = 0;     // its number, one more for each; 0: she gathers nowhere
		double pos[3] = {}; // where her star was as the engine said it: the provider's own coordinates
		int64_t age_ms = 0; // since then
	};

	/// The file's one record, always kRecord bytes: "<n> <state> <x> <y> <z> <n>", spaces, "\n". Its number stands at both
	/// ends: a reader that finds two different ones caught it half written and looks again. Only kGo is acted on.
	constexpr size_t kRecord = 96;
	enum State : int
	{
		kNone = 0, // she gathers nowhere (n is 0)
		kGo = 1,   // put her there
		kLate = 2, // the same gathering, too old to act on: it only says that it lasts
	};
	inline State state_of(const Point &p)
	{
		return p.n == 0 ? kNone : p.age_ms < kLateMs ? kGo : kLate;
	}
	inline std::string record(const Point &p)
	{
		char text[kRecord + 1];
		int n = std::snprintf(text, sizeof(text), "%u %d %.3f %.3f %.3f %u", p.n, int(state_of(p)), p.pos[0], p.pos[1], p.pos[2], p.n);
		if (n < 0 || size_t(n) >= kRecord) // coordinates no world has
			n = std::snprintf(text, sizeof(text), "0 0 0 0 0 0");
		std::string s(text, size_t(n));
		s.append(kRecord - 1 - s.size(), ' ');
		return s + '\n';
	}

	/// A path's last name, for the log: the folders before it hold the player's user name.
	inline std::string name_of(const std::string &path)
	{
		const size_t slash = path.find_last_of("\\/");
		return slash == std::string::npos ? path : path.substr(slash + 1);
	}

	/// The file a provider may name: an absolute path whose name is "astra-gather...txt". The add-on writes into it, so
	/// it takes no other (and it opens the file the provider made, never makes one: link.cpp).
	inline bool file_ok(const std::string &path)
	{
		const size_t slash = path.find_last_of("\\/");
		if (slash == std::string::npos || path.size() < 3 || path[1] != ':')
			return false;
		const std::string name = name_of(path);
		return name.rfind("astra-gather", 0) == 0 && name.size() > 16 && name.compare(name.size() - 4, 4, ".txt") == 0 && name.find(':') == std::string::npos;
	}
}
