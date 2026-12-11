// link_tools.hpp - the tools a REDengine provider runs for Astra's AI (the add-on's provider API 8; AstraPlugins
// spec/games/link-v1.md §4-5), as rules with no game in them: tests/link_tools_tests.cpp runs them natively. The
// provider reads the game and acts in it; these say which tool a call names, whether this moment of the game allows
// it, and what its result says.
//   Tool / tool_of()   a call's tool by its declared name (runners/redengine/cyberpunk/astra-gi.toml)
//   names()            the tools a provider runs, for link_tools: only those whose game functions it found
//   Moment / refusal() this moment of the game -> a refusal code of link-v1.md §5's closed list, or none
//   radio_do()         the radio call's `do`, from its args (read with src/link_json.h, the add-on's own JSON reader)
//   plan()             what a call gets: a refusal, an answer now, the tool's handler, or the radio's switch
//   radio_switch()     how to make V's car radio do what the call asked
//   radio_answer()     the radio call's answer, from what the car says 0.6 s after the switch
//   pins_not_finished() the `objective` tool's filter: which of the game's filter fields get a 1
//   sun_times()        the `time` tool's sun: up or not, game minutes to sunset and to sunrise (common/sun.hpp's path)
//   station_id()       a radio station's id: its name in the game's own station list, lower-cased (ERadioStationList)
//   result_*()         each tool's result, one flat object under its schema (astra/tools/*.result.json)
#pragma once

#include "../../../src/link_json.h"
#include "link_facts.hpp"
#include "sun.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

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

/// The radio call's `do` out of its args, as astra/tools/radio.json has them: one JSON object whose only member is
/// `do`, one of on / next / off. `bad` for anything else (a `do` nested deeper, another member beside it) - the call is
/// then answered `bad_args`, whatever the daemon let through.
inline RadioDo radio_do(const char *args)
{
	link_json::Json a;
	if (args == nullptr || !link_json::parse(args, a) || a.kind != link_json::Json::Object || a.members.size() != 1)
		return RadioDo::bad;
	const std::string *d = a.str("do");
	if (d == nullptr)
		return RadioDo::bad;
	return *d == "on" ? RadioDo::on : *d == "next" ? RadioDo::next : *d == "off" ? RadioDo::off : RadioDo::bad;
}

/// How to make the car's radio do `d` when it plays (`on`) or not: ToggleRadioReceiver(`want`) when that changes it -
/// and always for `off` - then NextRadioReceiverStation() for `next`.
struct RadioSwitch
{
	bool toggle = false, want = false, next = false;
};

inline RadioSwitch radio_switch(RadioDo d, bool on)
{
	RadioSwitch w;
	w.want = d != RadioDo::off;
	w.toggle = w.want != on || d == RadioDo::off;
	w.next = d == RadioDo::next;
	return w;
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

/// A call's answer: a refusal code, or the data.
struct Answer
{
	const char *refused = nullptr;
	std::string data;
};

/// The radio call's answer, from what the car says 0.6 s after the switch - never what the call asked for (#8's
/// review): V out of the car by then is `not_in_vehicle`; a radio that could not be read (`read` false) is refused
/// `failed`. `station` its id (station_id), "" for none.
inline Answer radio_answer(bool in_vehicle, bool read, bool on, const std::string &station)
{
	Answer a;
	if (!in_vehicle)
		a.data = result_radio("not_in_vehicle", false, nullptr);
	else if (!read)
		a.refused = "failed";
	else
		a.data = result_radio("done", on, station.empty() ? nullptr : station.c_str());
	return a;
}

/// A field of the game's gameJournalRequestStateFilter, as its RTTI gives it.
struct Field
{
	std::string name, type;
	size_t offset = 0;
};

/// The `objective` tool's filter (`size` bytes, zeroed by the caller): 1 in each `inactive` and `active` field that is
/// a Bool (one byte, so a 1 is true) and lies inside it - the objective's pins not finished yet (a tracked objective's
/// pins stay `inactive` in the journal, seen live 2026-12-11). Any other field, or one of another type, is left alone.
inline void pins_not_finished(const std::vector<Field> &fields, uint8_t *filter, size_t size)
{
	for (const Field &f : fields)
		if ((f.name == "inactive" || f.name == "active") && f.type == "Bool" && f.offset < size)
			filter[f.offset] = 1;
}
/// What the provider knows of the game when it takes a call, besides the Moment.
struct CallFacts
{
	bool found = false;         // it found what the tool reads or calls (names() named it)
	bool in_vehicle = false;    // V rides a car
	bool radio_waiting = false; // the last radio call's answer is still to come
};

/// What a call gets - decided here, with no game in it; the provider then does it.
struct Plan
{
	const char *refused = nullptr; // a refusal code to answer, or
	std::string data;              // data to answer now, or
	bool run = false;              // the tool's own handler to run (money, time, objective, call_car), or
	RadioDo radio = RadioDo::bad;  // the radio's switch to make (radio_switch), its answer read 0.6 s later
};

/// The refusal() of the moment first; then `stop` answers at once, the radio is `bad_args` for args it cannot read,
/// `not_in_vehicle` off a car and `busy` while its last call is still being answered; every other tool runs.
inline Plan plan(Tool tool, const Moment &m, const char *args, const CallFacts &f)
{
	Plan p;
	p.refused = f.found ? refusal(tool, m) : "unknown_tool";
	if (p.refused != nullptr)
		return p;
	switch (tool)
	{
	case Tool::stop:
		p.data = result_status("stopped");
		break;
	case Tool::radio:
	{
		const RadioDo d = radio_do(args);
		if (d == RadioDo::bad)
			p.refused = "bad_args";
		else if (!f.in_vehicle)
			p.data = result_radio("not_in_vehicle", false, nullptr);
		else if (f.radio_waiting)
			p.refused = "busy";
		else
			p.radio = d;
		break;
	}
	case Tool::none:
		p.refused = "unknown_tool";
		break;
	case Tool::money:
	case Tool::time:
	case Tool::objective:
	case Tool::call_car:
		p.run = true;
		break;
	}
	return p;
}
} // namespace astra::link_tools
