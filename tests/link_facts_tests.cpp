// common/link_facts.hpp (what a REDengine provider tells Astra's AI): the context is one flat object of ids, numbers and
// booleans; session_started waits for a session to hear it; a hurt is one event, a death one, a revival only without a
// load between; nothing is said while no session is live (but the start).
#include "../runners/redengine/common/link_facts.hpp"

#include <cstdio>
#include <string>

using namespace astra::link_facts;

static int fails = 0;
static void expect(bool ok, const char *what)
{
	if (!ok)
		++fails, std::printf("FAIL: %s\n", what);
}

static std::string words(const std::vector<Lifecycle::Said> &v)
{
	std::string s;
	for (const auto &x : v)
		s += (s.empty() ? "" : " ") + std::string(x.word) + x.data;
	return s;
}

int main()
{
	// the context's object
	Object o;
	o.set("hour", 21).set("in_vehicle", true).set_id("combat", "sneaking").set("hour", 22);
	expect(o.json() == "{\"hour\":22,\"in_vehicle\":true,\"combat\":\"sneaking\"}", "keys in the order set, a key set again keeps its place");
	Object bad;
	bad.set_id("zone", "Public Safe").set("Health %", 3).set_id("zone2", "").set("ok", false);
	expect(bad.json() == "{\"ok\":false}", "a non-id key or enum value is left out (the schema would refuse it)");
	expect(is_id("a_1") && !is_id("1a") && !is_id("A") && !is_id("abcdefghijklmnopqrstuvwxyz0123456"), "ids: ^[a-z][a-z0-9_]{0,31}$");

	expect(pct(0.0f) == 0 && pct(1.0f) == 100 && pct(0.5f) == 50 && pct(0.33f) == 35, "whole percent in steps of 5");
	expect(pct(0.004f) == 1 && pct(0.998f) == 99, "almost dead is not dead, scratched is not unhurt");
	expect(pct(-2.0f) == 0 && pct(7.0f) == 100 && pct(std::nanf("")) == 0, "clamped, a non-number is 0");

	// the lifecycle
	Lifecycle l;
	expect(l.step(0, false, -1, false, true).empty(), "nothing while V is not in the world");
	expect(words(l.step(100, true, 1.0f, false, false)).empty(), "nothing while no session can hear it");
	expect(words(l.step(350, true, 1.0f, false, true)) == "session_started{}", "session_started once a session is live");
	expect(l.step(600, true, 1.0f, false, true).empty(), "...once");
	expect(words(l.step(850, true, 0.7f, true, true)) == "player_hurt{\"health_pct\":70}", "a hurt with the health left");
	expect(l.step(1100, true, 0.6f, false, true).empty(), "a fall health_rules did not call a hurt is nothing");
	expect(words(l.step(1350, true, 0.0f, true, true)) == "player_died{}", "health at 0 is a death, not a hurt");
	expect(l.step(1600, true, 0.0f, false, true).empty(), "...once");
	expect(words(l.step(1850, true, 0.5f, false, true)) == "player_revived{\"health_pct\":50}", "up again without a load: revived");
	expect(words(l.step(2100, true, 0.0f, true, true)) == "player_died{}", "and down again");
	// a load: a gap in the reads, then a full health from the save
	expect(l.step(2350, false, -1, false, true).empty(), "the load screen");
	expect(l.step(9000, true, 1.0f, false, true).empty(), "a loaded save after a death is no revival");
	expect(words(l.step(9250, true, 0.0f, false, false)).empty(), "a death no session hears is not said");
	expect(l.step(9500, true, 0.6f, false, true).empty(), "nor is its revival");
	expect(l.step(9750, true, -1.0f, true, true).empty(), "no read: nothing");

	std::printf("link_facts: %s\n", fails ? "FAILED" : "ok");
	return fails ? 1 : 0;
}
