// common/pet_prompt.hpp («[F] Погладить» over her): it comes near and in his look, stays a little further and wider,
// never over the game's own choices, never while he is busy, and waits after a pet.
#include "../runners/redengine/common/pet_prompt.hpp"

#include <cmath>
#include <cstdio>

using astra::pet_prompt::Facts;
using astra::pet_prompt::Prompt;

static int fails = 0;
static void expect(bool ok, const char *what)
{
	if (!ok)
		++fails, std::printf("FAIL: %s\n", what);
}

/// Her at `dist` metres, `off` degrees off where he looks; he free, the game showing nothing.
static Facts at(float dist, float off_deg)
{
	Facts f;
	const float a = off_deg * 3.14159265f / 180.0f;
	f.to_her_x = dist * std::sin(a);
	f.to_her_y = dist * std::cos(a);
	f.look_x = 0.0f, f.look_y = 1.0f;
	f.free = true;
	return f;
}

int main()
{
	{
		Prompt p;
		expect(!p.step(0, at(2.2f, 0.0f)), "too far: no prompt");
		expect(p.step(100, at(1.0f, 10.0f)), "near and in his look: the prompt");
		expect(p.step(200, at(1.8f, 10.0f)), "a step back inside the far edge: it stays");
		expect(p.step(300, at(1.0f, 45.0f)), "a glance aside inside the wide cone: it stays");
		expect(!p.step(400, at(2.0f, 0.0f)), "past the far edge: gone");
		expect(!p.step(500, at(1.8f, 0.0f)), "back between the edges: it does not come again until near");
		expect(p.step(600, at(1.5f, 0.0f)), "near again: back");
		expect(!p.step(700, at(1.1f, 60.0f)), "looking away past the wide cone: gone");
		expect(!p.step(800, at(1.1f, 45.0f)), "inside the wide cone but not the narrow one: it does not come");
		expect(!p.step(900, at(1.0f, 180.0f)), "she is behind him: no prompt");
	}
	{
		Prompt p;
		Facts f = at(1.0f, 0.0f);
		f.free = false;
		expect(!p.step(0, f), "in a fight, a car, a menu or a scene: no prompt");
		f = at(1.0f, 0.0f);
		f.game_choices = true;
		expect(!p.step(100, f), "the game shows its own choices: ours never covers them");
		f.game_choices = false;
		expect(p.step(200, f), "and once they are gone, ours comes");
		f.rise = 1.5f;
		expect(!p.step(300, f), "she is a floor up: no prompt");
	}
	{
		Prompt p;
		expect(p.step(0, at(1.0f, 0.0f)), "offered");
		Facts f = at(0.5f, 0.0f);
		f.petting = true;
		expect(!p.step(100, f), "while he pets her: no prompt");
		expect(!p.step(100 + Prompt::kAfterMs - 1, at(1.0f, 0.0f)), "just after the pet: quiet");
		expect(p.step(100 + Prompt::kAfterMs, at(1.0f, 0.0f)), "after the quiet: offered again");
		p.reset();
		expect(!p.shown(), "a new session: nothing shown");
	}
	{
		Prompt p;
		Facts f = at(1.0f, 0.0f);
		f.look_x = 0.0f, f.look_y = 0.0f;
		expect(!p.step(0, f), "no look direction: no prompt");
		f = at(0.0f, 0.0f);
		expect(p.step(100, f), "she stands where he stands: offered");
		f = at(1.0f, 0.0f);
		f.to_her_x = NAN;
		expect(!p.step(200, f), "a non-number: no prompt");
		f = at(1.0f, 0.0f);
		f.look_x = 0.0f, f.look_y = 25.0f;
		expect(p.step(300, f), "his look's length does not matter");
	}
	{
		using namespace astra::pet_prompt;
		auto covered = [](Span her, float s) { return s + kOwnPlace.left < her.right && s + kOwnPlace.right > her.left; };
		const Span before_him = span_of_her(0.0f, 0.8f, 50.0f);
		expect(span_of_her(0.0f, 0.8f, 50.0f, 1.3f).right > before_him.right, "a big one is wider");
		expect(within_reach(1.0) && within_reach(0.8) && within_reach(1.3) && !within_reach(0.5) && !within_reach(2.0), "her head is where his hand gets to");
		const float to = aside(before_him, 0.0f);
		expect(to > 0.0f && !covered(before_him, to), "she stands before him: the prompt stands at her right");
		expect(to + kOwnPlace.right <= kEdge, "and off the game's own hints");
		expect(aside(span_of_her(0.02f, 0.8f, 50.0f), to + 0.05f) == to + 0.05f, "she stirs and does not cover it: it does not stir");
		const Span right = span_of_her(0.35f, 0.8f, 50.0f);
		expect(aside(right, 0.0f) <= 0.0f && !covered(right, aside(right, 0.0f)), "she stands to the right: it is not under her");
		expect(aside(span_of_her(-1.0f, 1.0f, 50.0f), 0.7f) == 0.7f && aside(span_of_her(-0.6f, 0.8f, 50.0f), -1.0f) == 0.0f,
			"its own place when that is clear, once it has to move");
		const float crowded = aside(span_of_her(0.0f, 0.05f, 50.0f), 0.0f);
		expect(crowded + kOwnPlace.right <= kEdge + 1e-4f, "she fills the screen: still on it");
		expect(aside({ NAN, NAN }, 0.3f) == 0.3f, "not known: where it is");
	}
	{
		using astra::pet_prompt::choice;
		expect(std::string_view(choice("ru-ru")) == "Погладить", "the choice in the game's Russian");
		expect(std::string_view(choice("ar-ar")) == choice("en-us") && *choice(""), "a language without a line: English, never nothing");
	}
	std::printf("pet_prompt: %s\n", fails ? "FAILED" : "ok");
	return fails ? 1 : 0;
}
