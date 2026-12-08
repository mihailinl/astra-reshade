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
} // namespace astra::link_facts
