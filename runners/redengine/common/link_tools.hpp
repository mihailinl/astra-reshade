// link_tools.hpp - the tools a REDengine provider runs for Astra's AI (the add-on's provider API 8; AstraPlugins
// spec/games/link-v1.md §4-5), as rules with no game in them: tests/link_tools_tests.cpp runs them natively. The
// provider reads the game and acts in it; these say which tool a call names, whether this moment of the game allows
// it, and what its result says.
//   Tool / tool_of()   a call's tool by its declared name (runners/redengine/cyberpunk/astra-gi.toml)
//   names()            the tools a provider runs, for link_tools: only those whose game functions it found
//   Moment / refusal() this moment of the game -> a refusal code of link-v1.md §5's closed list, or none
//   radio_do()         the radio call's `do`, from its args
//   sun_times()        the `time` tool's sun: up or not, game minutes to sunset and to sunrise (common/sun.hpp's path)
//   station_id()       a radio station's id: its name in the game's own station list, lower-cased (ERadioStationList)
//   result_*()         each tool's result, one flat object under its schema (astra/tools/*.result.json)
#pragma once

#include "link_facts.hpp"
#include "sun.hpp"

#include <cmath>
#include <cstring>
#include <string>

namespace astra::link_tools
{
enum class Tool
{
	none,
	money,
	time,
	objective,
	call_car,
	radio,
	stop,
};

struct Named
{
	Tool tool;
	const char *name;
	bool acts; // danger = "game": it changes V's world
};

// The order the manifest declares them in.
inline constexpr Named kTools[] = {
	{ Tool::money, "money", false },
	{ Tool::time, "time", false },
	{ Tool::objective, "objective", false },
	{ Tool::call_car, "call_car", true },
	{ Tool::radio, "radio", true },
	{ Tool::stop, "stop", false },
};

inline Tool tool_of(const char *name)
{
	for (const Named &t : kTools)
		if (name != nullptr && std::strcmp(name, t.name) == 0)
			return t.tool;
	return Tool::none;
}

inline const Named *named(Tool tool)
{
	for (const Named &t : kTools)
		if (t.tool == tool)
			return &t;
	return nullptr;
}

/// "money,time,..." - the tools `runs` says yes to, in the manifest's order; `stop` always (it changes nothing, and a
/// GI with a `game` tool must keep it answering), the others only where the provider found what they read or call.
template <class Runs>
std::string names(Runs runs)
{
	std::string s;
	for (const Named &t : kTools)
		if (t.tool == Tool::stop || runs(t.tool))
			s += (s.empty() ? "" : ",") + std::string(t.name);
	return s;
}

/// What the game is doing when a call is taken.
struct Moment
{
	bool in_world = false; // V is in the world (link_facts' Steady: not the main menu, a load)
	bool dead = false;     // V's health is 0
	bool busy = false;     // a cutscene, a menu, the photo mode, a loading screen: the game asked her to keep quiet
	bool alone = true;     // a single-player game: always
};

/// The refusal for `tool` now, or nullptr when it may run. `stop` is never refused (link-v1.md §5: stopping is always
/// possible). Every other tool needs V in the world. A tool that acts (`call_car`, `radio`) also needs V alive, the
/// game not busy, and V alone; one that only reads answers in a cutscene or on the death screen too.
inline const char *refusal(Tool tool, const Moment &m)
{
	const Named *t = named(tool);
	if (t == nullptr)
		return "unknown_tool";
	if (tool == Tool::stop)
		return nullptr;
	if (!m.in_world)
		return "not_in_world";
	if (!t->acts)
		return nullptr;
	if (m.dead)
		return "player_dead";
	if (!m.alone)
		return "not_alone";
	if (m.busy)
		return "busy";
	return nullptr;
}

enum class RadioDo
{
	bad,
	on,
	next,
	off,
};

/// The radio call's `do` out of its args (`{"do":"next"}`, as the daemon checked them against astra/tools/radio.json):
/// `bad` for anything else - the call is then answered `bad_args`.
inline RadioDo radio_do(const char *args)
{
	if (args == nullptr)
		return RadioDo::bad;
	const char *k = std::strstr(args, "\"do\"");
	if (k == nullptr)
		return RadioDo::bad;
	const char *p = k + 4;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
		++p;
	if (*p++ != ':')
		return RadioDo::bad;
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
		++p;
	const auto is = [&](const char *v) {
		const size_t n = std::strlen(v);
		return std::strncmp(p, v, n) == 0;
	};
	return is("\"on\"") ? RadioDo::on : is("\"next\"") ? RadioDo::next : is("\"off\"") ? RadioDo::off : RadioDo::bad;
}

struct SunTimes
{
	bool up = false;
	int to_sunset_min = -1, to_sunrise_min = -1; // -1: it does not set (rise) within a day
};

/// The sun at `hour` (0..24, the game's clock with its minutes) on `path`: above the horizon or not, and the game
/// minutes to the next sunset and sunrise (the first minute it is down, up), looked up a minute at a time over a day.
inline SunTimes sun_times(const sun::Path &path, double hour)
{
	const auto up_at = [&](double h) {
		double v[3];
		sun::toward(path, std::fmod(std::fmod(h, 24.0) + 24.0, 24.0), v);
		return v[2] > 0;
	};
	SunTimes t;
	t.up = up_at(hour);
	bool was = t.up;
	for (int m = 1; m <= 24 * 60 && (t.to_sunset_min < 0 || t.to_sunrise_min < 0); ++m)
	{
		const bool now = up_at(hour + m / 60.0);
		if (was && !now && t.to_sunset_min < 0)
			t.to_sunset_min = m;
		if (!was && now && t.to_sunrise_min < 0)
			t.to_sunrise_min = m;
		was = now;
	}
	return t;
}

/// `JAZZ` -> `jazz`: a value's name in Cyberpunk's ERadioStationList (AGGRO_INDUSTRIAL ... EDGE_RUNNERS, the stage C
/// recon) as astra/tools/radio.result.json's enum spells it; "" for no name, or one that would be no id.
inline std::string station_id(const char *name)
{
	std::string id;
	for (const char *c = name; c != nullptr && *c != 0; ++c)
		id += (*c >= 'A' && *c <= 'Z') ? char(*c - 'A' + 'a') : *c;
	return link_facts::is_id(id.c_str()) ? id : std::string();
}

inline std::string result_money(int eddies)
{
	return link_facts::Object().set("eddies", eddies < 0 ? 0 : eddies).json();
}

/// `minutes_of_day` 0..1439 (the game's clock).
inline std::string result_time(int minutes_of_day, const SunTimes &sun)
{
	const int m = ((minutes_of_day % 1440) + 1440) % 1440;
	link_facts::Object o;
	o.set("hour", m / 60).set("minute", m % 60).set("sun_up", sun.up);
	if (sun.to_sunset_min >= 0)
		o.set("to_sunset_min", sun.to_sunset_min);
	if (sun.to_sunrise_min >= 0)
		o.set("to_sunrise_min", sun.to_sunrise_min);
	return o.json();
}

/// `distance_m` < 0 (or not finite): the objective has no pin the game measures to.
inline std::string result_objective(bool tracked, double distance_m)
{
	link_facts::Object o;
	o.set("tracked", tracked);
	if (tracked && std::isfinite(distance_m) && distance_m >= 0)
		o.set("distance_m", distance_m > 2e9 ? 2000000000 : int(std::lround(distance_m)));
	return o.json();
}

inline std::string result_status(const char *status)
{
	return link_facts::Object().set_id("status", status).json();
}

/// `station` an id of astra/tools/radio.result.json's enum, or nullptr (off, or one the table does not know).
inline std::string result_radio(const char *status, bool playing, const char *station)
{
	link_facts::Object o;
	o.set_id("status", status).set("playing", playing);
	if (playing && station != nullptr)
		o.set_id("station", station);
	return o.json();
}
} // namespace astra::link_tools
