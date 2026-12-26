// pet_prompt.hpp - when the game's own prompt «[F] Погладить» shows over her (stage D: the player starts the pet by it).
// It shows when all of these hold:
// - V stands near her and looks at her;
// - V is free to (on foot, no fight, no vehicle, no menu, no scene);
// - the game shows no choices of its own (its choices are never covered).
// A rule with two edges, so a step or a glance at its border does not flicker it:
// - it comes at kNear and kCone;
// - it stays out to kFar and kConeKeep.
// After a pet it waits kAfterMs: V leaving the workspot is not a new offer.
// Raw facts in, one bool out. The core reads the facts and draws the prompt; what a press does is the core's.
// Portable C++ (tests/pet_prompt_tests.cpp).
#pragma once

#include <cmath>
#include <cstdint>
#include <string_view>

namespace astra::pet_prompt
{
/// What one read sees. Ground-plane vectors are the game's horizontal axes (Cyberpunk: X, Y; Z is up).
struct Facts
{
	float to_her_x = 0.0f, to_her_y = 0.0f; // from V's feet to hers, metres
	float rise = 0.0f;                      // her feet's height minus V's, metres
	float look_x = 0.0f, look_y = 1.0f;     // where V looks, on the ground plane (any length; zero = nowhere)
	bool free = false;                      // on foot, not in a fight, a vehicle, a menu or a scene
	bool game_choices = false;              // the game shows choices of its own
	bool petting = false;                   // a pet is running
};

/// Her head is where a standing person's hand gets to: much smaller he would pet the air over her, much bigger her chest.
inline bool within_reach(double size)
{
	return size > 0.79 && size < 1.31;
}

class Prompt
{
public:
	static constexpr float kNear = 1.6f;       // it comes within this, metres (she never stands this near on her own: follow.hpp KEEP)
	static constexpr float kFar = 1.9f;        // and stays within this
	static constexpr float kCone = 35.0f;      // degrees off his look, to come
	static constexpr float kConeKeep = 50.0f;  // and to stay
	static constexpr float kRise = 0.8f;       // her feet this much above or below his: another floor, a stair
	static constexpr uint64_t kAfterMs = 1500; // after a pet, quiet this long

	/// One read at `now_ms`; returns whether the prompt shows now.
	bool step(uint64_t now_ms, const Facts &f)
	{
		if (f.petting)
		{
			m_shown = false;
			m_quiet_until = now_ms + kAfterMs;
			return false;
		}
		const bool may = f.free && !f.game_choices && now_ms >= m_quiet_until;
		m_shown = may && in_reach(f, m_shown ? kFar : kNear, m_shown ? kConeKeep : kCone);
		return m_shown;
	}

	bool shown() const { return m_shown; }

	/// A new session (a load, a new connection): nothing shown, no wait.
	void reset()
	{
		m_shown = false;
		m_quiet_until = 0;
	}

private:
	static bool in_reach(const Facts &f, float reach, float cone_deg)
	{
		const float d = std::sqrt(f.to_her_x * f.to_her_x + f.to_her_y * f.to_her_y);
		const float l = std::sqrt(f.look_x * f.look_x + f.look_y * f.look_y);
		if (!(d == d) || !(l == l) || !(f.rise == f.rise) || d > reach || std::fabs(f.rise) > kRise)
			return false;
		if (d < 1e-3f)
			return true; // she stands where he stands: no direction to miss
		if (l < 1e-6f)
			return false;
		const float cos_off = (f.to_her_x * f.look_x + f.to_her_y * f.look_y) / (d * l);
		return cos_off >= std::cos(cone_deg * 3.14159265f / 180.0f);
	}

	bool m_shown = false;
	uint64_t m_quiet_until = 0;
};

// ---- where it stands ----
// The game draws the prompt a little below the middle of the screen - where she is, when he looks at her from this near.
// She may be drawn over the game's interface (when the game upscales by itself, its picture comes to us finished), and
// words on her clothes read badly anyway, so the prompt stands beside her. Across the screen, in half-heights of it
// from its middle: the game's own place and its size on a screen of any width are the same numbers.
struct Span
{
	float left = 0.0f, right = 0.0f;
};
inline constexpr Span kOwnPlace{ -0.08f, 0.36f }; // the key and the longest word, at the game's own place
inline constexpr float kGap = 0.12f;              // left between her and the prompt, so that she may stir
inline constexpr float kEdge = 1.28f;             // no further out: the game's hints and quests stand there
inline constexpr float kHerHalf = 0.2f;           // half her width at the prompt's height, metres

/// Her span: `side` metres to the right of his look's line, `ahead` metres along it, `fov_v` the camera's height in degrees.
/// `size`: hers now.
inline Span span_of_her(float side, float ahead, float fov_v, float size = 1.0f)
{
	const float k = 1.0f / (std::fmax(ahead, 0.2f) * std::tan(fov_v * 0.5f * 3.14159265f / 180.0f));
	return { (side - kHerHalf * size) * k, (side + kHerHalf * size) * k };
}

/// How far the prompt is moved across from its own place. `now`: where it is; it stays there while she does not cover it.
inline float aside(Span her, float now)
{
	if (!(her.left == her.left) || !(her.right == her.right))
		return now;
	auto clear = [&](float s) { return s + kOwnPlace.right <= her.left || s + kOwnPlace.left >= her.right; };
	if (clear(now))
		return now;
	if (clear(0.0f))
		return 0.0f;
	const float right = her.right + kGap - kOwnPlace.left, left = her.left - kGap - kOwnPlace.right;
	if (right + kOwnPlace.right <= kEdge)
		return right;
	if (left + kOwnPlace.left >= -kEdge)
		return left;
	return kEdge - kOwnPlace.right; // she fills the screen: as far right as it may go
}

/// The prompt's one choice in the game's on-screen language (the game's own code: "ru-ru", "cz-cz", "jp-jp" ...), UTF-8.
/// The game has no line of its own for it: its cat is petted in a quest's dialogue. English for a code not here.
inline const char *choice(std::string_view lang)
{
	struct Row
	{
		std::string_view lang;
		const char *text;
	};
	static constexpr Row kRows[] = {
		{ "ru-ru", "Погладить" },
		{ "ua-ua", "Погладити" },
		{ "pl-pl", "Pogłaszcz" },
		{ "cz-cz", "Pohladit" },
		{ "de-de", "Streicheln" },
		{ "fr-fr", "Caresser" },
		{ "es-es", "Acariciar" },
		{ "es-mx", "Acariciar" },
		{ "it-it", "Accarezza" },
		{ "pt-br", "Fazer carinho" },
		{ "hu-hu", "Megsimogatás" },
		{ "tr-tr", "Okşa" },
		{ "jp-jp", "なでる" },
		{ "kr-kr", "쓰다듬기" },
		{ "zh-cn", "抚摸" },
		{ "zh-tw", "撫摸" },
	};
	for (const Row &r : kRows)
		if (r.lang == lang)
			return r.text;
	return "Pet";
}
} // namespace astra::pet_prompt
