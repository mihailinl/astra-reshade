// common/health_rules.hpp (V's health as raw facts for her pack): a fall is `hurt`, a burst of shots is one; a rise is
// no event; the parameter is said on a change of a percent, and always at the ends (0 and 1).
#include "../runners/redengine/common/health_rules.hpp"

#include <cmath>
#include <cstdio>

using astra::health_rules::Health;

static int fails = 0;
static void expect(bool ok, const char *what)
{
	if (!ok)
		++fails, std::printf("FAIL: %s\n", what);
}

int main()
{
	Health h;
	auto first = h.read(0, 1.0f);
	expect(first.say && !first.hurt && first.value == 1.0f, "the first read is said, never a hurt");
	expect(!h.read(250, 1.0f).say, "an unchanged health is not said again");
	// a shot: 1.0 -> 0.9
	auto shot = h.read(500, 0.9f);
	expect(shot.hurt && shot.say, "a fall is a hurt and is said");
	// a burst: more falls inside the gap are one event
	expect(!h.read(750, 0.8f).hurt, "a burst is one hurt (750 ms)");
	expect(!h.read(1000, 0.7f).hurt, "a burst is one hurt (1000 ms)");
	expect(h.read(2000, 0.6f).hurt, "after the gap a fall is a hurt again");
	// healing: no event, said as it rises
	auto heal = h.read(2250, 0.65f);
	expect(!heal.hurt && heal.say, "a rise is said, never a hurt");
	// a slow drain under the drop threshold per read: no hurt, but said once it moved a percent
	int hurts = 0, says = 0;
	float v = 0.65f;
	for (int i = 0; i < 20; ++i)
	{
		v -= 0.005f;
		auto s = h.read(5000 + uint64_t(i) * 250, v);
		hurts += s.hurt, says += s.say;
	}
	expect(hurts == 0, "a slow drain is no hurt");
	expect(says >= 4 && says <= 11, "a slow drain is said every percent or so");
	// the ends are always said; out of range is clamped; a non-number is no read
	auto dead = h.read(9000, -3.0f);
	expect(dead.value == 0.0f && dead.say, "zero is said (clamped)");
	expect(!h.read(9250, std::nanf("")).say, "a non-number is no read");
	// a reset (a load): the next read is a first one
	h.reset();
	auto loaded = h.read(10000, 0.5f);
	expect(!loaded.hurt && loaded.say, "after a reset no hurt against the old value");
	// a load between two reads, no reset called (no read for over kLoadMs): the save's health is no hurt (the stage B
	// review: The Witcher 3 said player_hurt after loading a save at 40 %); a fall within kLoadMs still is one
	{
		Health g;
		g.read(0, 1.0f);
		g.read(250, 1.0f);
		const auto after = g.read(250 + Health::kLoadMs + 1, 0.4f);
		expect(!after.hurt && after.say, "the first read after a gap in the reads is no hurt");
		expect(g.read(250 + Health::kLoadMs + 251, 0.3f).hurt, "and a fall after it is one again");
		Health k;
		k.read(0, 1.0f);
		expect(k.read(Health::kLoadMs, 0.4f).hurt, "a fall within kLoadMs is a hurt");
	}
	std::printf("health_rules: %s\n", fails ? "FAILED" : "ok");
	return fails ? 1 : 0;
}
