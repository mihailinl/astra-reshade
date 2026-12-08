#pragma once
// What of the provider's animation cues goes to her engine, and when (link.cpp). A "play" is a LEVEL - the state she
// is in until a "resume" - and the provider says it once, on its own edge (Cyberpunk: V got into a car, "play seat").
// Her engine drops a cue that comes before the first camera of a connection, an engine that has not answered the
// hello cannot be told one, and a game reconnects several times while it loads: a seat said in that window was lost
// for good. Her hips were then put on the seat (the anchor and "carried" ARE sent with every placement) while she
// played her standing idle - her legs down through the seat, she "stuck out of it" (the owner, 2026-12-08). So the
// cues wait in the provider's queue until this connection has sent a camera to an engine that takes cues, and the
// level is said again at the start of every connection. A "trigger" is a moment: passed once, never repeated.
// Portable (no Windows): tests/core_tests.cpp drives it.
#include "provider_core.h"
#include <string>
#include <vector>

namespace cue_rules
{
	class Gate
	{
	  public:
		/// A new connection to her engine: nothing has been said on it yet.
		void connected()
		{
			m_said = false;
		}

		/// The cues to send now, the queue's `taken` in order, once this connection has sent a camera to an engine that
		/// answered taking cues; the level first if this connection has not heard it.
		std::vector<provider::Cue> pass(const std::vector<provider::Cue> &taken)
		{
			std::vector<provider::Cue> out;
			if (!m_said && !m_play.empty())
				out.push_back({"play", m_play});
			m_said = true;
			for (const provider::Cue &c : taken)
			{
				keep(c);
				out.push_back(c);
			}
			return out;
		}

		/// An engine that takes no cues: none goes out, the level is still followed (for a later engine that does).
		void follow(const std::vector<provider::Cue> &taken)
		{
			for (const provider::Cue &c : taken)
				keep(c);
		}

		/// The state the provider last played ("" after a resume, or none yet).
		const std::string &playing() const
		{
			return m_play;
		}

	  private:
		void keep(const provider::Cue &c)
		{
			if (c.kind == "play")
				m_play = c.name;
			else if (c.kind == "resume")
				m_play.clear();
		}

		std::string m_play;
		bool m_said = false;
	};
}
