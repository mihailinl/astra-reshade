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

class Prompt
{
public:
	static constexpr float kNear = 1.2f;       // it comes within this, metres
	static constexpr float kFar = 1.5f;        // and stays within this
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
		m_shown = may && near(f, m_shown ? kFar : kNear, m_shown ? kConeKeep : kCone);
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
	static bool near(const Facts &f, float reach, float cone_deg)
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
} // namespace astra::pet_prompt
