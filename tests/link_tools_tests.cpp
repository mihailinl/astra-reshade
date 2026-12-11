// common/link_tools.hpp (the tools a REDengine provider runs for Astra's AI): a call's tool by its name, the refusal
// this moment of the game gives it, the radio's `do`, the sun's times, each result as one flat object - and the tools as
// Cyberpunk's astra-gi.toml declares them: the same names, `game` exactly for the ones that act, `stop` with
// stops = true, every schema there and naming every key a result writes (a set agreement no compiler sees: the daemon
// refuses a result its schema does not name, so a drift is a tool that always answers bad_result).
#include "../runners/redengine/common/link_tools.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace astra::link_tools;

static int fails = 0, checks = 0;
/// A refusal code as text: "(none)" for no refusal, so a check of one never reads a null pointer.
static std::string code(const char *c)
{
	return c != nullptr ? c : "(none)";
}
static void expect(bool ok, const char *what)
{
	++checks;
	if (!ok)
		++fails, std::printf("FAIL: %s\n", what);
}

static std::string read(const std::string &path)
{
	std::ifstream f(path, std::ios::binary);
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

static bool has(const std::string &s, const std::string &part)
{
	return s.find(part) != std::string::npos;
}

// The [[integration.link.tools]] entries of a manifest: each one's lines up to the next table.
struct Declared
{
	std::string name, danger, params, result;
	bool stops = false;
};

static std::string value_of(const std::string &line)
{
	const size_t a = line.find('"'), b = line.rfind('"');
	return a != std::string::npos && b > a ? line.substr(a + 1, b - a - 1) : std::string();
}

static std::vector<Declared> declared_tools(const std::string &toml)
{
	std::vector<Declared> out;
	std::istringstream in(toml);
	std::string line;
	bool in_tool = false;
	while (std::getline(in, line))
	{
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.rfind("[", 0) == 0)
		{
			in_tool = line == "[[integration.link.tools]]";
			if (in_tool)
				out.emplace_back();
			continue;
		}
		if (!in_tool)
			continue;
		if (line.rfind("name = ", 0) == 0)
			out.back().name = value_of(line);
		else if (line.rfind("danger = ", 0) == 0)
			out.back().danger = value_of(line);
		else if (line.rfind("params = ", 0) == 0)
			out.back().params = value_of(line);
		else if (line.rfind("result = ", 0) == 0)
			out.back().result = value_of(line);
		else if (line == "stops = true")
			out.back().stops = true;
	}
	return out;
}

// Every key of a flat result object is a property its schema names.
static bool keys_named(const std::string &json, const std::string &schema)
{
	for (size_t i = json.find('"'); i != std::string::npos; i = json.find('"', i + 1))
	{
		const size_t end = json.find('"', i + 1);
		if (end == std::string::npos)
			return false;
		const bool key = end + 1 < json.size() && json[end + 1] == ':';
		const std::string word = json.substr(i, end - i + 1);
		if (key ? !has(schema, word + ": {") : !has(schema, word))
			return false;
		i = end;
	}
	return true;
}

int main()
{
	// a call's tool by its declared name
	expect(tool_of("money") == Tool::money && tool_of("radio") == Tool::radio && tool_of("stop") == Tool::stop, "names");
	expect(tool_of("Money") == Tool::none && tool_of("") == Tool::none && tool_of(nullptr) == Tool::none, "no other name");
	expect(names([](Tool) { return true; }) == "money,time,objective,call_car,radio,stop", "all, in order");
	expect(names([](Tool t) { return t == Tool::money; }) == "money,stop", "stop always, the rest only when found");
	expect(names([](Tool) { return false; }) == "stop", "nothing found: stop alone");

	// the moment's refusal
	Moment play;
	play.in_world = true;
	expect(refusal(Tool::money, play) == nullptr && refusal(Tool::call_car, play) == nullptr, "in play: all run");
	Moment menu;
	expect(std::string(refusal(Tool::money, menu)) == "not_in_world" && std::string(refusal(Tool::radio, menu)) == "not_in_world",
		"the main menu: not_in_world");
	expect(refusal(Tool::stop, menu) == nullptr, "stop is never refused");
	Moment dead = play;
	dead.dead = true;
	expect(std::string(refusal(Tool::call_car, dead)) == "player_dead" && refusal(Tool::money, dead) == nullptr,
		"dead: an action refused, a read answered");
	Moment scene = play;
	scene.busy = true;
	expect(std::string(refusal(Tool::radio, scene)) == "busy" && refusal(Tool::time, scene) == nullptr && refusal(Tool::stop, scene) == nullptr,
		"a cutscene: an action busy, a read answered");
	Moment others = play;
	others.alone = false;
	expect(std::string(refusal(Tool::call_car, others)) == "not_alone" && refusal(Tool::objective, others) == nullptr,
		"not alone: an action refused");
	expect(std::string(refusal(Tool::none, play)) == "unknown_tool", "no such tool");

	// the radio's do
	expect(radio_do("{\"do\":\"next\"}") == RadioDo::next && radio_do("{ \"do\" : \"off\" }") == RadioDo::off &&
			radio_do("{\"do\":\"on\"}") == RadioDo::on,
		"do");
	expect(radio_do("{\"do\":\"loud\"}") == RadioDo::bad && radio_do("{}") == RadioDo::bad && radio_do("") == RadioDo::bad &&
			radio_do(nullptr) == RadioDo::bad && radio_do("{\"do\":next}") == RadioDo::bad,
		"anything else is bad_args");
	// #8's review: only the top level's `do`, alone (radio.json: one member, no other)
	expect(radio_do("{\"a\":{\"do\":\"off\"}}") == RadioDo::bad && radio_do("{\"x\":\"\\\"do\\\":\\\"off\\\"\"}") == RadioDo::bad &&
			radio_do("[{\"do\":\"off\"}]") == RadioDo::bad && radio_do("{\"do\":\"off\",\"n\":1}") == RadioDo::bad &&
			radio_do("{\"do\":\"off\"} x") == RadioDo::bad && radio_do("{\"do\":[\"off\"]}") == RadioDo::bad,
		"a `do` nested, inside a string, in an array, beside another member, or not a string: bad_args");

	// what a call gets (serve_tools' decision)
	CallFacts here;
	here.found = true;
	here.in_vehicle = true;
	expect(plan(Tool::money, play, "{}", here).run && plan(Tool::call_car, play, "{}", here).run, "a read or a car call: its handler");
	expect(plan(Tool::stop, menu, "{}", here).data == "{\"status\":\"stopped\"}", "stop answers at once, even in the menu");
	expect(code(plan(Tool::money, menu, "{}", here).refused) == "not_in_world", "the moment's refusal comes first");
	CallFacts missing = here;
	missing.found = false;
	expect(code(plan(Tool::money, play, "{}", missing).refused) == "unknown_tool" &&
			code(plan(Tool::none, play, "{}", here).refused) == "unknown_tool",
		"a tool not found, or none: unknown_tool");
	const Plan next = plan(Tool::radio, play, "{\"do\":\"next\"}", here);
	expect(next.radio == RadioDo::next && !next.run && next.refused == nullptr && next.data.empty(), "the radio in the car: its switch");
	expect(code(plan(Tool::radio, play, "{\"a\":{\"do\":\"off\"}}", here).refused) == "bad_args", "unreadable args: bad_args");
	CallFacts walking = here;
	walking.in_vehicle = false;
	expect(plan(Tool::radio, play, "{\"do\":\"on\"}", walking).data == "{\"status\":\"not_in_vehicle\",\"playing\":false}",
		"on foot: not_in_vehicle, at once");
	CallFacts waiting = here;
	waiting.radio_waiting = true;
	expect(code(plan(Tool::radio, play, "{\"do\":\"off\"}", waiting).refused) == "busy", "its last call still answering: busy");
	expect(code(plan(Tool::radio, scene, "{\"do\":\"off\"}", here).refused) == "busy" &&
			code(plan(Tool::radio, dead, "{\"do\":\"off\"}", walking).refused) == "player_dead",
		"an action in a cutscene or dead: the moment's refusal, before the car is asked");

	// the radio's answer, 0.6 s after the switch: what the car says then (#9's review: core.cpp's radio_now)
	expect(radio_answer(true, true, true, "jazz").data == "{\"status\":\"done\",\"playing\":true,\"station\":\"jazz\"}" &&
			radio_answer(true, true, false, "").data == "{\"status\":\"done\",\"playing\":false}",
		"the car read: playing or not, as it says");
	expect(radio_answer(false, false, true, "jazz").data == "{\"status\":\"not_in_vehicle\",\"playing\":false}",
		"V out of the car by then: not_in_vehicle, never the playing that was asked for");
	expect(code(radio_answer(true, false, true, "").refused) == "failed" && radio_answer(true, false, true, "").data.empty(),
		"the car's radio not read: failed, never the state that was asked for");

	// the objective's filter (#9's review: only a Bool field gets a 1)
	uint8_t filter[8] = {};
	pins_not_finished({ { "inactive", "Bool", 0 }, { "active", "Bool", 1 }, { "succeeded", "Bool", 2 }, { "failed", "Bool", 3 } },
		filter, sizeof filter);
	expect(filter[0] == 1 && filter[1] == 1 && filter[2] == 0 && filter[3] == 0, "inactive and active: 1; succeeded, failed: 0");
	uint8_t odd[8] = {};
	pins_not_finished({ { "inactive", "Int32", 0 }, { "active", "Float", 4 }, { "active", "Bool", 8 } }, odd, sizeof odd);
	bool untouched = true;
	for (uint8_t b : odd)
		untouched = untouched && b == 0;
	expect(untouched, "a field of another type, or past the buffer: left alone");

	// how the switch is made
	const RadioSwitch on_off = radio_switch(RadioDo::on, false), on_on = radio_switch(RadioDo::on, true);
	expect(on_off.toggle && on_off.want && !on_off.next && !on_on.toggle, "on: toggled only when it was off");
	const RadioSwitch off_on = radio_switch(RadioDo::off, true), off_off = radio_switch(RadioDo::off, false);
	expect(off_on.toggle && !off_on.want && off_off.toggle && !off_off.want, "off: always told off");
	const RadioSwitch next_off = radio_switch(RadioDo::next, false), next_on = radio_switch(RadioDo::next, true);
	expect(next_off.toggle && next_off.want && next_off.next && !next_on.toggle && next_on.next, "next: on first if off, then the next station");

	// the sun (Cyberpunk's path: latitude 42, declination 24, noon at 12)
	const astra::sun::Path cp{ 42, 24, 0, 12 };
	const SunTimes noon = sun_times(cp, 12.0), midnight = sun_times(cp, 0.0);
	expect(noon.up && !midnight.up, "up at noon, down at midnight");
	expect(noon.to_sunset_min > 6 * 60 && noon.to_sunset_min < 9 * 60, "noon: sunset in 6 to 9 hours");
	expect(midnight.to_sunrise_min > 3 * 60 && midnight.to_sunrise_min < 6 * 60, "midnight: sunrise in 3 to 6 hours");
	expect(noon.to_sunrise_min > noon.to_sunset_min && midnight.to_sunset_min > midnight.to_sunrise_min, "the other one after");
	const SunTimes just = sun_times(cp, 12.0 + (noon.to_sunset_min - 1) / 60.0);
	expect(just.up && just.to_sunset_min == 1, "a minute before: sunset in 1");
	const astra::sun::Path polar{ 89, 24, 0, 12 };
	expect(sun_times(polar, 0.0).up && sun_times(polar, 0.0).to_sunset_min == -1, "a sun that never sets: no sunset");

	// results
	expect(result_money(1234) == "{\"eddies\":1234}" && result_money(-5) == "{\"eddies\":0}", "money");
	expect(result_time(21 * 60 + 7, midnight) == "{\"hour\":21,\"minute\":7,\"sun_up\":false,\"to_sunset_min\":" +
			std::to_string(midnight.to_sunset_min) + ",\"to_sunrise_min\":" + std::to_string(midnight.to_sunrise_min) + "}",
		"time");
	expect(result_time(1440 + 5, SunTimes{}) == "{\"hour\":0,\"minute\":5,\"sun_up\":false}", "time: wraps, no sun times");
	expect(result_objective(true, 412.6) == "{\"tracked\":true,\"distance_m\":413}", "objective");
	expect(result_objective(true, -1) == "{\"tracked\":true}" && result_objective(false, 50) == "{\"tracked\":false}",
		"objective: no pin, none tracked");
	expect(result_radio("done", true, "night_fm") == "{\"status\":\"done\",\"playing\":true,\"station\":\"night_fm\"}",
		"radio");
	expect(result_radio("done", false, "night_fm") == "{\"status\":\"done\",\"playing\":false}", "radio off: no station");
	expect(result_status("Called!") == "{}", "a status that is no id is left out");
	expect(station_id("IMPULSE_FM") == "impulse_fm" && station_id("JAZZ") == "jazz", "a station's id");
	expect(station_id("") == "" && station_id(nullptr) == "" && station_id("Radio 89.3") == "", "no id: no station");

	// the manifest
	std::string root = __FILE__;
	root = root.substr(0, root.find_last_of("\\/") + 1) + "../runners/redengine/cyberpunk/";
	const std::string toml = read(root + "astra-gi.toml");
	expect(!toml.empty(), "Cyberpunk's astra-gi.toml read");
	const std::vector<Declared> decl = declared_tools(toml);
	expect(decl.size() == std::size(kTools), "as many tools declared as link_tools.hpp runs");
	for (size_t i = 0; i < decl.size() && i < std::size(kTools); ++i)
	{
		const Declared &d = decl[i];
		const std::string what = "the manifest's tool " + d.name;
		expect(d.name == kTools[i].name, (what + ": the same name, in the same place").c_str());
		expect((d.danger == "game") == kTools[i].acts && (d.danger == "low" || d.danger == "game"),
			(what + ": game exactly when it acts, else low").c_str());
		expect(d.stops == (kTools[i].tool == Tool::stop) && (!d.stops || d.danger == "low"), (what + ": stops").c_str());
		expect(!read(root + d.params).empty() && !read(root + d.result).empty(), (what + ": its schemas are there").c_str());
	}
	const auto schema = [&](const char *name) { return read(root + "astra/tools/" + name + ".result.json"); };
	expect(keys_named(result_money(7), schema("money")), "money's keys in its schema");
	expect(keys_named(result_time(600, noon), schema("time")), "time's keys in its schema");
	expect(keys_named(result_objective(true, 10), schema("objective")), "objective's keys in its schema");
	for (const char *s : { "called", "in_vehicle", "not_allowed_here" })
		expect(keys_named(result_status(s), schema("call_car")), "call_car's statuses in its schema");
	for (const char *s : { "done", "not_in_vehicle" })
		expect(keys_named(result_radio(s, true, "jazz"), schema("radio")), "radio's statuses in its schema");
	expect(keys_named(result_status("stopped"), schema("stop")), "stop's status in its schema");
	// every station of the game's list (ERadioStationList, recon3-c) is one the schema names
	for (const char *g : { "AGGRO_INDUSTRIAL", "ELECTRO_INDUSTRIAL", "HIP_HOP", "AGGRO_TECHNO", "DOWNTEMPO", "ATTITUDE_ROCK", "POP",
			 "LATINO", "METAL", "MINIMAL_TECHNO", "JAZZ", "GROWL", "DARK_STAR", "IMPULSE_FM", "EDGE_RUNNERS" })
		expect(keys_named(result_radio("done", true, station_id(g).c_str()), schema("radio")), "every station in radio's schema");
	expect(!keys_named("{\"eddies\":1,\"bank\":2}", schema("money")), "a key its schema lacks is seen");

	std::printf("link_tools: %d checks, %s\n", checks, fails ? "FAILED" : "ok");
	return fails ? 1 : 0;
}
