#pragma once
// The pipe's text protocol (include/astra_provider.h, PIPE PROTOCOL): one line -> one provider call.
// Portable: tests/ runs it natively.
#include <cstddef>

namespace lines
{
	/// What the parsed line asks the provider to do (calls the astra_provider_* functions).
	struct Sink
	{
		virtual ~Sink() = default;
		/// far_m 0: the line had none (an infinite projection)
		virtual void camera(unsigned long long frame, const double pos[3], const float fwd[3], const float up[3], float fov_deg, int fov_horizontal,
			float aspect, float near_m, float far_m) = 0;
		/// The game's own clock (real seconds) at the camera of the call that follows; not called: the line had none
		virtual void clock(double) {}
		virtual void avatar(const double pos[3], const float fwd[3], const float up[3], const float vel[3], float speed, int airborne, float scale) = 0;
		virtual void anchor(const char *point) = 0;
		virtual void carried(int on) = 0;
		/// turn nullptr: "F" alone (the axes stayed); else the unit quaternion x, y, z, w the line gave
		virtual void rebase(const float *turn) = 0;
		/// pos nullptr: "G" alone (no head to look at: the camera)
		virtual void look(const double *pos) = 0;
		/// the next placement is a cut: she is put there, she did not walk
		virtual void cut() = 0;
		/// the file the star's place is written into (gather_rules.h)
		virtual void gather_file(const char *path) = 0;
		/// the file her size is written into (size_rules.h)
		virtual void size_file(const char *path) = 0;
		/// the provider multiplies that size into the scale of the placements from now on, or no more
		virtual void sizes_her(int on) = 0;
		/// value NaN: "null" (hand it back to her set's default)
		virtual void param(const char *name, float value) = 0;
		/// scale NaN: "null" (the world runs at its own rate again)
		virtual void time(float scale) = 0;
		/// pos NULL: "H" alone (nothing touches her any more)
		virtual void touch(const double *pos, float r) = 0;
		virtual void visible(int on) = 0;
		virtual void light(const float toward[3], const float color[3], float intensity, float visible) = 0;
		virtual void cue(const char *kind, const char *name) = 0;
		virtual void identity(const char *integration, const char *game) = 0;
		virtual void engine(const char *engine) = 0;
		virtual void message(const char *text) = 0;
	};

	/// One line (no '\n'; a trailing '\r' is ignored). False: malformed (nothing was called).
	bool parse(const char *line, size_t length, Sink &sink);

	/// Splits a byte stream into lines across reads; lines over 1 KiB are dropped whole.
	class Splitter
	{
	public:
		/// Feeds bytes; calls parse for each complete line. Returns how many lines were malformed.
		int feed(const char *data, size_t n, Sink &sink);

	private:
		char m_line[1024];
		size_t m_len = 0;
		bool m_overflow = false;
	};
}
