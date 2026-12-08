#pragma once
// Whether to wait at this run for her picture of the camera being presented (layer.cpp wait_for_frame). Waiting puts
// her exactly on the frame when her engine answers within the budget; when it does not - an engine slower than the
// game - every wait came to nothing and cost the game the whole budget at every frame: The Witcher 3 ran at 66 fps
// with her out, where it made 144 without her, 1953 of 1984 waits in vain (2026-12-07). So after kMisses waits in a
// row in vain the runs stop waiting (the newest picture there is is re-projected, as after a wait in vain), and one
// run in kProbeEvery waits again, to notice an engine that caught up - kResume of those in a row arriving, not one: an
// engine just past the budget answers in it now and then, and one lucky probe turned the waits back on every second.
// And a picture that came, but late (past kCheapMs), counts as one that did not: an engine that answered in 3-6 ms kept
// the waits on and cost the game nearly the whole budget a frame (92-106 fps there with her in view).
// Portable (no Windows): tests/core_tests.cpp drives it.
#include <cstdint>

namespace wait_rules
{
	class Gate
	{
	  public:
		static constexpr int kMisses = 8;
		static constexpr int kProbeEvery = 60;
		static constexpr int kResume = 3;
		static constexpr double kCheapMs = 2.0;

		/// Wait at this run?
		bool wait()
		{
			if (m_misses < kMisses)
				return true;
			return ++m_skipped % kProbeEvery == 0;
		}

		/// What a wait came to: her picture arrived in the budget after `ms`, or not.
		void waited(bool arrived, double ms)
		{
			if (!arrived || ms > kCheapMs)
			{
				m_hits = 0;
				if (m_misses < kMisses)
					++m_misses;
				return;
			}
			if (skipping() && ++m_hits < kResume)
				return; // a probe that arrived: more of them before the waits come back
			m_misses = 0;
			m_hits = 0;
			m_skipped = 0;
		}

		bool skipping() const { return m_misses >= kMisses; }

	  private:
		int m_misses = 0, m_hits = 0;
		uint64_t m_skipped = 0;
	};
}
