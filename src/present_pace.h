#pragma once
// How evenly the game presents: the gaps between presents over a window of wall-clock time, for the log. An average
// frame rate hides a stutter - The Witcher 3 logged 144 fps a window while turning the camera felt like 30 to the
// owner (2026-12-07); the worst gaps and the 1% low show whether frames were late or the motion only looked so.
// Portable (no Windows): tests/core_tests.cpp drives it.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace present_pace
{
	struct Report
	{
		int frames = 0;
		double seconds = 0.0;
		double fps = 0.0;
		double low1_fps = 0.0; // the frame rate the slowest 1% of the window's frames ran at
		double worst_ms = 0.0;
		int over20 = 0, over33 = 0, over50 = 0; // gaps longer than 20, 33, 50 ms
	};

	/// Not thread-safe: the present calls it (one thread).
	class Window
	{
	  public:
		explicit Window(double seconds = 10.0) : m_seconds(seconds) {}

		/// A present at `t` seconds (any monotonic clock). True when a window closed: `out` holds it.
		bool present(double t, Report &out)
		{
			if (m_start < 0.0)
			{
				m_start = m_last = t;
				return false;
			}
			const double gap = t - m_last;
			m_last = t;
			// a gap of seconds is a pause (a loading screen, the game minimized), not a stutter: the window restarts
			if (gap > 1.0)
			{
				m_gaps.clear();
				m_start = t;
				return false;
			}
			m_gaps.push_back(gap * 1000.0);
			if (t - m_start < m_seconds)
				return false;
			out = Report();
			out.frames = int(m_gaps.size());
			out.seconds = t - m_start;
			out.fps = out.seconds > 0.0 ? out.frames / out.seconds : 0.0;
			for (const double g : m_gaps)
			{
				out.worst_ms = std::max(out.worst_ms, g);
				out.over20 += g > 20.0;
				out.over33 += g > 33.0;
				out.over50 += g > 50.0;
			}
			std::vector<double> s = m_gaps;
			const size_t k = std::max<size_t>(1, s.size() / 100);
			std::nth_element(s.begin(), s.begin() + (s.size() - k), s.end());
			double slow = 0.0;
			for (size_t i = s.size() - k; i < s.size(); ++i)
				slow += s[i];
			out.low1_fps = slow > 0.0 ? 1000.0 * double(k) / slow : 0.0;
			m_gaps.clear();
			m_start = t;
			return true;
		}

	  private:
		double m_seconds;
		double m_start = -1.0, m_last = 0.0;
		std::vector<double> m_gaps;
	};

	inline int format(const Report &r, char *buf, size_t n)
	{
		return std::snprintf(buf, n, "pace: %d frames in %.1f s, %.1f fps, 1%% low %.1f fps, worst %.1f ms; gaps over 20/33/50 ms: %d/%d/%d",
							 r.frames, r.seconds, r.fps, r.low1_fps, r.worst_ms, r.over20, r.over33, r.over50);
	}
}
