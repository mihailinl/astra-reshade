// link_facts.hpp - what a REDengine provider tells Astra's AI through Astra Link (the add-on's provider API 7), as
// rules with no game in them: tests/link_facts_tests.cpp runs them natively. The provider reads the game; these say
// what of it is a context and when something is an event.
//   Object      one flat JSON object, keys in the order set: the context, or an event's data (link-v1.md §6: plain
//               values, no string but an enum's id)
//   pct()       a fraction 0..1 as a whole percent in steps (the AI needs "about a third", not every point of damage)
//   Lifecycle   the events of a play session, ONCE at the change: session_started (V is in the world and a session
//               can hear it), player_hurt (one per burst: health_rules' hurt), player_died (health at 0),
//               player_revived (up again without a load: a Second Heart). A gap in the reads (a load, a menu) clears a
//               death silently: a loaded save is no revival. No session_ended: the daemon ends the session itself when
//               the game exits (`end{game_exited}`), and a quit to the main menu is not told apart from a load yet.
//   Steady      "in the world" only after it has held 2 s (a world's start and end flicker: the main menu's world)
//   district_id()  Cyberpunk's gamedataDistrict value (by its name) as the context's `district`: the part of the city
//               it lies in (132 values: a bar, a flat, a tower floor -> 26 ids; the AI profile allows 64 in an enum)
//   wanted()    NCPD's heat stage (PreventionSystem.GetHeatStageAsInt: 0..5; Size and Invalid above) as `wanted`
//   Goals       goal_reached: an objective V tracked (or had tracked a moment before) went from Active to Succeeded
//   Tally       goal_reached from a count the game side keeps itself (The Witcher 3's script counts the objectives
//               Geralt tracked that it saw done): a rise is an event per step, a fall or a gap only starts it again
//   witcher3_region()  the script's area code (its journal area: GetCurrentJournalAreaByPosition) as `region`
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace astra::link_facts
{
// A key or an enum's id: ^[a-z][a-z0-9_]{0,31}$ (the daemon's AI profile refuses anything else).
inline bool is_id(const char *s)
{
	if (s == nullptr || !(*s >= 'a' && *s <= 'z'))
		return false;
	int n = 0;
	for (const char *p = s; *p != 0; ++p, ++n)
		if (n >= 32 || !((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_'))
			return false;
	return true;
}

class Object
{
public:
	Object &set(const char *key, int v) { return put(key, std::to_string(v)); }
	Object &set(const char *key, bool v) { return put(key, v ? "true" : "false"); }
	/// An enum's id: written as a string; anything not an id is left out (it would fail the schema).
	Object &set_id(const char *key, const char *id) { return is_id(id) ? put(key, std::string("\"") + id + "\"") : *this; }
	std::string json() const
	{
		std::string s = "{";
		for (const auto &kv : m_kv)
			s += (s.size() > 1 ? "," : "") + std::string("\"") + kv.first + "\":" + kv.second;
		return s + "}";
	}
	bool empty() const { return m_kv.empty(); }

private:
	Object &put(const char *key, std::string v)
	{
		if (!is_id(key))
			return *this;
		for (auto &kv : m_kv)
			if (kv.first == key)
			{
				kv.second = std::move(v);
				return *this;
			}
		m_kv.emplace_back(key, std::move(v));
		return *this;
	}
	std::vector<std::pair<std::string, std::string>> m_kv;
};

/// `fraction` (0..1, clamped) as a whole percent rounded to `step` (5: 0, 5, ... 100). Above 0 is never 0, below 1 never
/// 100: "almost dead" and "dead", "scratched" and "unhurt" stay apart.
inline int pct(float fraction, int step = 5)
{
	if (!std::isfinite(fraction))
		return 0;
	const float f = fraction < 0 ? 0 : fraction > 1 ? 1 : fraction;
	int p = int(std::lround(f * 100.0f / float(step))) * step;
	if (f > 0 && p == 0)
		p = 1;
	if (f < 1 && p == 100)
		p = 99;
	return p;
}

class Lifecycle
{
public:
	struct Said
	{
		const char *word;
		std::string data;
	};

	/// One look, at most every few hundred ms. `shown`: V is in the world (not a menu, a load, the main menu's world);
	/// `health`: his health 0..1 (< 0: not read this time); `hurt`: health_rules said a hurt this read; `live`: a Link
	/// session can hear it now (astra_provider_link_state() == 2). What is said while no session is live is not said
	/// later, except session_started, which waits for one.
	std::vector<Said> step(uint64_t now_ms, bool shown, float health, bool hurt, bool live)
	{
		std::vector<Said> out;
		if (!shown)
			return out;
		if (live && !m_started)
		{
			m_started = true;
			out.push_back({"session_started", "{}"});
		}
		if (health < 0 || !std::isfinite(health))
			return out;
		const bool gap = m_readAt != 0 && now_ms - m_readAt > kGapMs;
		m_readAt = now_ms;
		if (gap)
			m_down = false; // a load: whatever he was, the save says now - no revival, no death
		if (!m_down && health <= kDeadAt)
		{
			m_down = true;
			m_downSaid = live;
			if (live)
				out.push_back({"player_died", "{}"});
			return out;
		}
		if (m_down && health >= kUpAt)
		{
			m_down = false;
			if (live && m_downSaid) // a death nobody heard has no revival either
				out.push_back({"player_revived", Object().set("health_pct", pct(health)).json()});
			return out;
		}
		if (hurt && !m_down && live)
			out.push_back({"player_hurt", Object().set("health_pct", pct(health)).json()});
		return out;
	}

	bool started() const { return m_started; }

private:
	static constexpr uint64_t kGapMs = 2000;
	static constexpr float kDeadAt = 0.001f, kUpAt = 0.05f;
	bool m_started = false, m_down = false, m_downSaid = false;
	uint64_t m_readAt = 0;
};

/// "V is in the world" for her AI only once it has held a moment: a world's start and end flicker. Seen 2026-12-10 in
/// Cyberpunk (the Link run k2 with tools/link-mock.py): the main menu's world ran 0.5 s before the game called it a
/// menu, so the AI heard session_started and that world's context in the main menu; a load's first 0.6 s had no
/// menu, no pause and no still clock yet, so the quiet lifted for it. The world is said after kHoldMs of it; its end
/// at once.
class Steady
{
public:
	static constexpr uint64_t kHoldMs = 2000;

	bool step(uint64_t now_ms, bool in_world)
	{
		if (!in_world)
			return m_seen = false;
		if (!m_seen)
			m_seen = true, m_since = now_ms;
		return now_ms - m_since >= kHoldMs;
	}

private:
	bool m_seen = false;
	uint64_t m_since = 0;
};

/// Cyberpunk's gamedataDistrict by its enum name (CP 2.x: the RTTI dump recon2-s2, 132 values) as the id of the part
/// of the city it lies in: a place inside a district ("LittleChina_Afterlife") is its district; any cyberspace is
/// `cyberspace`. nullptr: a value no part of the city names (a new one, the space station) - the context leaves
/// `district` out rather than guess. The ids are context.json's enum, in the same order.
inline const char *district_id(const char *name)
{
	if (name == nullptr || *name == 0)
		return nullptr;
	const std::string n(name);
	auto lower = [](std::string s) {
		for (auto &c : s)
			c = char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
		return s;
	};
	if (lower(n).find("cyberspace") != std::string::npos)
		return "cyberspace";
	if (lower(n).find("spacestation") != std::string::npos)
		return nullptr; // SouthBadlands_q201SpaceStation is not in the Badlands

	// the enum name's head (before the first '_', or the whole name), as written, then lower-cased for the few the game
	// spells two ways (Vista_del_Rey_Delamain, Vista_del_rey_ElCoyoteCojo, VistaDelRey)
	static const struct
	{
		const char *head, *id;
	} kHeads[] = {
		{ "watson", "watson" }, { "littlechina", "little_china" }, { "kabuki", "kabuki" }, { "northside", "northside" },
		{ "arasakawaterfront", "arasaka_waterfront" }, { "westbrook", "westbrook" }, { "japantown", "japantown" },
		{ "charterhill", "charter_hill" }, { "northoaks", "north_oak" }, { "citycenter", "city_center" },
		{ "corpoplaza", "corpo_plaza" }, { "downtown", "downtown" }, { "heywood", "heywood" }, { "glen", "the_glen" },
		{ "wellsprings", "wellsprings" }, { "vistadelrey", "vista_del_rey" }, { "vista", "vista_del_rey" },
		{ "santodomingo", "santo_domingo" }, { "arroyo", "arroyo" }, { "ranchocoronado", "rancho_coronado" },
		{ "pacifica", "pacifica" }, { "coastview", "coastview" }, { "westwindestate", "west_wind_estate" },
		{ "dogtown", "dogtown" }, { "badlands", "badlands" }, { "northbadlands", "badlands" },
		{ "southbadlands", "badlands" }, { "lagunabend", "badlands" }, { "morrorock", "morro_rock" },
	};
	const std::string head = lower(n.substr(0, n.find('_')));
	for (const auto &h : kHeads)
		if (head == h.head)
			return h.id;
	return nullptr;
}

/// NCPD's heat stage as the context's `wanted`, 0..5; -1: no stage to tell (Size, Invalid, a read that failed).
inline int wanted(int64_t heat_stage) { return heat_stage >= 0 && heat_stage <= 5 ? int(heat_stage) : -1; }

/// goal_reached from the game's journal: the provider names the entry V tracks now (its hash; 0: none) and reads, for
/// each hash `step` asks about, that entry's gameJournalEntryState (Inactive 1, Active 2, Succeeded 3, Failed 4; < 0:
/// not read). An entry is watched while tracked and kKeepMs after - the game marks an objective done and tracks the
/// next one in either order. One goal_reached per entry, only from Active (an entry first seen done was done before),
/// and only to a live session. A gap in the looks (a load, a menu) forgets every state: a loaded save is no progress.
class Goals
{
public:
	static constexpr int kActive = 2, kSucceeded = 3;

	template <class ReadState>
	bool step(uint64_t now_ms, bool shown, uint32_t tracked, bool live, ReadState &&read)
	{
		if (!shown)
			return false;
		if (m_lookAt != 0 && now_ms - m_lookAt > kGapMs)
			m_watch.clear();
		m_lookAt = now_ms;
		if (tracked != 0)
		{
			bool known = false;
			for (auto &w : m_watch)
				if (w.hash == tracked)
					w.seen = now_ms, known = true;
			if (!known)
			{
				if (m_watch.size() >= kMax)
					m_watch.erase(m_watch.begin());
				m_watch.push_back({ tracked, -1, now_ms, false });
			}
		}
		bool reached = false;
		for (auto &w : m_watch)
		{
			const int s = read(w.hash);
			if (s < 0)
				continue;
			if (!w.said && w.state == kActive && s == kSucceeded)
			{
				w.said = true;
				reached = reached || live;
			}
			w.state = s;
		}
		for (size_t i = 0; i < m_watch.size();)
			if (m_watch[i].hash != tracked && now_ms - m_watch[i].seen > kKeepMs)
				m_watch.erase(m_watch.begin() + long(i));
			else
				++i;
		return reached;
	}

private:
	struct Watched
	{
		uint32_t hash;
		int state;
		uint64_t seen;
		bool said;
	};
	static constexpr uint64_t kGapMs = 2000, kKeepMs = 15000;
	static constexpr size_t kMax = 4;
	std::vector<Watched> m_watch;
	uint64_t m_lookAt = 0;
};

/// goal_reached from a count the game keeps (< 0: not read): how many it rose by since the last look, said only to a
/// live session. The first look, a fall (a load makes the script's count anew) and a gap in the looks (kGapMs: a load,
/// a menu) take the count as it is: a loaded save is no progress.
class Tally
{
public:
	int step(uint64_t now_ms, bool shown, double count, bool live)
	{
		if (!shown || !(count >= 0) || !std::isfinite(count))
			return 0;
		const bool gap = m_lookAt != 0 && now_ms - m_lookAt > kGapMs;
		m_lookAt = now_ms;
		const long long c = static_cast<long long>(count);
		const long long rose = m_known && !gap && c > m_count ? c - m_count : 0;
		m_count = c, m_known = true;
		return live ? static_cast<int>(rose > 8 ? 8 : rose) : 0;
	}

private:
	static constexpr uint64_t kGapMs = 2000;
	long long m_count = 0;
	bool m_known = false;
	uint64_t m_lookAt = 0;
};

/// The Witcher 3 script's area code as the context's `region` (astra.ws AstraAreaCode: the game's journal area, where
/// Velen is told apart from Novigrad's No Man's Land by Geralt's position); nullptr: none (0, the main menu's, a test
/// level). The ids are witcher3/astra/context.json's enum, in the same order.
inline const char *witcher3_region(int code)
{
	static const char *const kRegions[] = { nullptr, "white_orchard", "velen", "novigrad", "skellige", "kaer_morhen",
		"vizima", "isle_of_mists", "the_spiral", "toussaint" };
	return code >= 0 && code < int(sizeof kRegions / sizeof *kRegions) ? kRegions[code] : nullptr;
}
} // namespace astra::link_facts
