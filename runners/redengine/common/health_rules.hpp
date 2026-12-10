// health_rules.hpp - V's health for her animation set, as RAW facts: the `health` parameter (a fraction of his max,
// a level, said when it moves by kSay) and the pack's own `hurt` token (an event: his health FELL by kDrop or more
// since the last read). What either means - a flinch, a worried look - is her pack's call, never the provider's.
// A burst of shots is one event: after a `hurt` the next one waits kGapMs. A rise (healing, a load) is no event, nor is
// the first read after kLoadMs without one (a load to a save where he is lower).
// Fed every provider read (Cyberpunk: StatPoolsSystem.GetStatPoolValue(V, Health, perc) / 100, every 250 ms).
// Portable C++ (tests/health_rules_tests.cpp).
#pragma once

#include <cmath>
#include <cstdint>

namespace astra::health_rules
{
class Health
{
public:
	static constexpr float kSay = 0.01f;      // the parameter is said again when it moved this much
	static constexpr float kDrop = 0.02f;     // a fall of this much since the last read is `hurt`
	static constexpr uint64_t kGapMs = 1500;  // one `hurt` per burst
	static constexpr uint64_t kLoadMs = 2000; // no read for longer (a load, a menu): the next read is a first one

	struct Step
	{
		bool say = false;   // send `health` = value
		bool hurt = false;  // raise `hurt`
		float value = 0.0f;
	};

	/// One read at `now_ms` of a health `h` (a fraction of the max; clamped to 0..1, a non-number is no read).
	Step read(uint64_t now_ms, float h)
	{
		Step s;
		if (!(h == h))
			return s;
		// a gap in the reads: whatever he was, the save says now - no `hurt` against the health before a load (the
		// stage B review: The Witcher 3 said player_hurt at the first read after loading a save at 40 %)
		if (m_read && now_ms > m_read_at && now_ms - m_read_at > kLoadMs)
			reset();
		m_read = true;
		m_read_at = now_ms;
		h = h < 0.0f ? 0.0f : (h > 1.0f ? 1.0f : h);
		s.value = h;
		if (m_last >= 0.0f && h <= m_last - kDrop && now_ms >= m_quiet_until)
		{
			s.hurt = true;
			m_quiet_until = now_ms + kGapMs;
		}
		m_last = h;
		if (m_said < 0.0f || std::fabs(h - m_said) >= kSay || (h == 0.0f && m_said != 0.0f) || (h == 1.0f && m_said != 1.0f))
		{
			s.say = true;
			m_said = h;
		}
		return s;
	}

	/// A new session (a load, a new connection): the next read is a first one - no `hurt` against an old value.
	void reset()
	{
		m_last = -1.0f;
		m_said = -1.0f;
		m_quiet_until = 0;
	}

private:
	float m_last = -1.0f, m_said = -1.0f;
	uint64_t m_quiet_until = 0;
	bool m_read = false;
	uint64_t m_read_at = 0;
};
} // namespace astra::health_rules
