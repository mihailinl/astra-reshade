#pragma once
// What providers told the add-on, held for the present thread: the game's newest cameras (a short ring, so
// the camera of the frame being PRESENTED can be picked, which in a game with a render thread is not the
// newest), her placement, the sun, cues and who is providing. Writers (the game thread, the pipe thread)
// never block the reader and the reader never sees half a write: every value sits behind a seqlock (the rare,
// sticky ones - her anchor, extra animator parameters, the present callback - behind a mutex).
// Portable C++ (no Windows): tests/ builds it natively.
#include "gather_rules.h"
#include "size_rules.h"
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <limits>
#include <vector>

namespace provider
{
	struct Camera
	{
		uint64_t frame = 0;      // the provider's frame counter
		uint64_t index = 0;      // the add-on's: the how-many-th camera written (ring position)
		int64_t at_ms = 0;       // when it arrived (the add-on's clock)
		double at_s = 0;         // the same, seconds of a clock without at_ms's 16 ms steps (now_s): for a speed over a time
		double game_s = std::numeric_limits<double>::quiet_NaN(); // the game's own clock at this camera, real seconds (NaN: not told)
		double pos[3] = {};      // glTF world, metres
		float fwd[3] = {0, 0, -1}, up[3] = {0, 1, 0};
		float fov_deg = 60.0f;
		int fov_horizontal = 0;
		float aspect = 0.0f;     // 0: the back buffer's
		float near_m = 0.1f;
		float far_m = 0.0f;      // 0: no far plane (an infinite reversed-Z projection)
	};

	struct Avatar
	{
		double pos[3] = {};      // her feet, glTF world
		float fwd[3] = {0, 0, 1}, up[3] = {0, 1, 0}, vel[3] = {};
		bool has_up = false, has_vel = false;
		float speed = 0.0f;
		bool airborne = false;
		float scale = 1.0f;
		bool sized = false;       // the player's size for her is in `scale` already (astra_provider_sizes_her)
		int64_t at_ms = 0;
		uint64_t frame_epoch = 0; // how many times the provider's coordinates changed before this placement (astra_provider_rebase)
		float turn[4] = {0, 0, 0, 1}; // all those changes' turns in one (frame_turn): the link sends the one since its last
		bool has_look = false;
		double look[3] = {};     // the player's head (astra_provider_look), in this placement's own frame
		uint64_t cuts = 0;       // how many times she was put somewhere (astra_provider_cut), this placement's included
	};

	struct Light
	{
		float toward[3] = {0, 1, 0}, color[3] = {1, 1, 1};
		float intensity = 1.0f, visible = 1.0f;
		int64_t at_ms = 0;
	};

	/// Her feet (the bones leftFoot and rightFoot) as the picture the add-on composited last showed them: glTF world,
	/// absolute, moved along with her as the picture is. For a provider that finds the ground under each.
	struct Feet
	{
		double left[3] = {}, right[3] = {};
		int mask = 0; // 1: left known, 2: right
		int64_t at_ms = 0;
	};

	/// Her head (the bone `head`) as the picture the add-on composited last showed it: glTF world, absolute, moved along
	/// with her as the picture is. For a provider whose player touches it (the hand held on her crown).
	struct Head
	{
		double pos[3] = {};
		int64_t at_ms = 0;
	};

	/// The ground a provider found under her feet (astra_provider_ground): per foot a point of it (glTF world,
	/// absolute) and its up there (any length).
	struct Ground
	{
		double left[3] = {}, right[3] = {};
		float left_up[3] = {0, 1, 0}, right_up[3] = {0, 1, 0};
		int mask = 0; // 1: left given, 2: right; 0: none (she is in the air, nothing found)
		int64_t at_ms = 0;
	};
	/// Feet (and a head) older than this are not handed out, ground older than this is not sent: a picture of her or a ray
	/// that stopped.
	constexpr int64_t kFeetStaleMs = 250;

	/// What touches her (astra_provider_touch): a point of it (glTF world, absolute) and its size, a sphere of `r` metres - the
	/// player's hand on her head. `on` false: nothing touches her any more.
	struct Touch
	{
		double pos[3] = {};
		float r = 0.0f;
		bool on = false;
		int64_t at_ms = 0;
	};
	/// A touch older than this is not sent (the provider stopped calling: the touch is over). Her engine forgets one itself
	/// after the same quarter of a second.
	constexpr int64_t kTouchStaleMs = 250;
	/// Her engine's bound on a touch's radius (MAX_TOUCH_RADIUS), metres.
	constexpr float kMaxTouchRadius = 0.5f;
	/// How far around a touch's point what touches her hides her exactly, with no depth bias (metres; the effect's
	/// AstraTouch): its radius and kTouchReach past it - the point may be a wrist, the fingers lie ahead of it. Whole while
	/// the touch is told and kTouchHoldMs after, then down to 0 over as long: the hand is still close to her as it leaves,
	/// and her hair may not jump over it at once.
	constexpr float kTouchReach = 0.15f;
	constexpr int64_t kTouchHoldMs = 300;
	inline float touch_reach(float r, int64_t since_ms)
	{
		const float left = 1.0f - float(since_ms - kTouchHoldMs) / float(kTouchHoldMs);
		return (r + kTouchReach) * (left > 1.0f ? 1.0f : left < 0.0f ? 0.0f : left);
	}
	/// A touch the engine can take: a finite point and a radius from 0 to kMaxTouchRadius (an absent point is the end, always).
	inline bool touch_ok(const double *pos, float r)
	{
		if (pos == nullptr)
			return true;
		for (int i = 0; i < 3; ++i)
			if (!(pos[i] - pos[i] == 0.0))
				return false;
		return r >= 0.0f && r <= kMaxTouchRadius;
	}

	/// Quaternions x, y, z, w; quat_mul(a, b) is a * b: turned by b, then by a. A rebase's turns are kept as one, from the provider's first frame to its
	/// frame now; the link sends the turn since the frame it last sent in, now * conj(then).
	inline void quat_mul(const float a[4], const float b[4], float out[4])
	{
		const float r[4] = {
			a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
			a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
			a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
			a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2],
		};
		const float len = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2] + r[3] * r[3]);
		const float sign = r[3] < 0.0f ? -1.0f : 1.0f; // q and -q are one turn: w >= 0 keeps the numbers comparable
		for (int i = 0; i < 4; ++i)
			out[i] = len > 0.0f ? sign * r[i] / len : (i == 3 ? 1.0f : 0.0f);
	}
	/// The turn from the frame `then` to the frame `now` (both as kept in Avatar::turn).
	inline void turn_since(const float now[4], const float then[4], float out[4])
	{
		const float back[4] = {-then[0], -then[1], -then[2], then[3]};
		quat_mul(now, back, out);
	}
	/// A turn too small to tell (about a hundredth of a degree): nothing to send.
	inline bool turn_none(const float q[4])
	{
		return q[3] > 0.9999999f;
	}

	/// One value behind a seqlock: any number of writer threads (serialised by a spin flag, writes are a
	/// copy), one or more readers that retry while a write is in flight.
	template <class T>
	class SeqLocked
	{
	public:
		void write(const T &v)
		{
			while (m_writer.test_and_set(std::memory_order_acquire))
			{
			}
			const uint32_t s = m_seq.load(std::memory_order_relaxed);
			m_seq.store(s + 1, std::memory_order_relaxed);
			std::atomic_thread_fence(std::memory_order_release);
			std::memcpy(static_cast<void *>(&m_value), &v, sizeof(T));
			std::atomic_thread_fence(std::memory_order_release);
			m_seq.store(s + 2, std::memory_order_release);
			m_writer.clear(std::memory_order_release);
		}
		/// False when nothing was ever written (or a writer kept it busy for every try).
		bool read(T &out) const
		{
			for (int tries = 0; tries < 1000; ++tries)
			{
				const uint32_t s1 = m_seq.load(std::memory_order_acquire);
				if (s1 & 1)
					continue;
				std::memcpy(static_cast<void *>(&out), &m_value, sizeof(T));
				std::atomic_thread_fence(std::memory_order_acquire);
				if (m_seq.load(std::memory_order_relaxed) == s1)
					return s1 != 0;
			}
			return false;
		}

	private:
		std::atomic<uint32_t> m_seq{0};
		std::atomic_flag m_writer = ATOMIC_FLAG_INIT;
		T m_value{};
	};

	/// The newest cameras, oldest overwritten.
	class CameraRing
	{
	public:
		static constexpr uint64_t kSlots = 16;
		void push(Camera c)
		{
			std::lock_guard<std::mutex> lock(m_push); // writers in order (index), readers never take it
			const uint64_t i = m_count.load(std::memory_order_relaxed);
			c.index = i;
			m_slots[i % kSlots].write(c);
			m_count.store(i + 1, std::memory_order_release);
		}
		uint64_t count() const { return m_count.load(std::memory_order_acquire); }
		/// The camera `back` writes before the newest (0 = the newest); clamped to the oldest still held.
		bool get(uint64_t back, Camera &out) const
		{
			for (int tries = 0; tries < 8; ++tries)
			{
				const uint64_t n = count();
				if (n == 0)
					return false;
				const uint64_t newest = n - 1;
				const uint64_t oldest = n > kSlots - 2 ? n - (kSlots - 2) : 0; // two slots of slack for writers
				const uint64_t want = newest >= back && newest - back >= oldest ? newest - back : oldest;
				if (m_slots[want % kSlots].read(out) && out.index == want)
					return true;
			}
			return false;
		}

		/// The NEWEST camera whose age (now_ms - at_ms) is at least age_ms - never more than one push
		/// staler than that bar requires, so a provider that pushes rarely is never walked back several
		/// pushes' worth (camera_pace.h's own fix). age_ms <= 0: the newest. When every held camera is
		/// still fresher than age_ms (a transient: the ring holds ~14 pushes and the asked age is about one
		/// push gap), the OLDEST held one - the nearest to the asked age.
		bool get_by_age(int64_t now_ms, int64_t age_ms, Camera &out) const
		{
			for (int tries = 0; tries < 8; ++tries)
			{
				const uint64_t n = count();
				if (n == 0)
					return false;
				const uint64_t newest = n - 1;
				const uint64_t oldest = n > kSlots - 2 ? n - (kSlots - 2) : 0; // two slots of slack for writers
				Camera c;
				bool ok = m_slots[newest % kSlots].read(c) && c.index == newest;
				if (!ok)
					continue; // a writer mid-push: retry the whole lookup
				if (age_ms > 0)
				{
					uint64_t idx = newest;
					while (idx > oldest && now_ms - c.at_ms < age_ms)
					{
						Camera older;
						if (!m_slots[(idx - 1) % kSlots].read(older) || older.index != idx - 1)
						{
							ok = false;
							break; // a writer mid-push on the way back: retry the whole lookup
						}
						--idx;
						c = older;
					}
				}
				if (!ok)
					continue;
				out = c;
				return true;
			}
			return false;
		}

		/// The camera of the provider's frame `frame`, or the newest one before it (a frame it sent none for). False: that
		/// frame is over, or older than every camera held.
		bool get_by_frame(uint64_t frame, Camera &out) const
		{
			for (uint64_t back = 0; back < kSlots - 2; ++back)
			{
				Camera c;
				if (!get(back, c))
					return false;
				if (c.frame <= frame)
				{
					out = c;
					return frame - c.frame < kSlots;
				}
			}
			return false;
		}

	private:
		std::mutex m_push;
		std::atomic<uint64_t> m_count{0};
		SeqLocked<Camera> m_slots[kSlots];
	};

	/// A cue name the engine may get: letters, digits, '_', '.', '-'; 1..64 (it is put into JSON verbatim).
	inline bool valid_name(const char *s)
	{
		if (s == nullptr || *s == 0)
			return false;
		size_t n = 0;
		for (; s[n] != 0; ++n)
		{
			const char c = s[n];
			const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
			if (!ok || n >= 64)
				return false;
		}
		return true;
	}

	/// An identifier for the engine: a letter or '_', then letters, digits, '_'; 1..32 (an animator parameter's
	/// name, a bone's). Put into JSON verbatim.
	inline bool valid_ident(const char *s)
	{
		if (s == nullptr || !((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || *s == '_'))
			return false;
		size_t n = 0;
		for (; s[n] != 0; ++n)
		{
			const char c = s[n];
			const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
			if (!ok || n >= 32)
				return false;
		}
		return true;
	}

	/// Shown text (integration id, game name): printable ASCII, no quotes or backslashes, <= 64.
	inline std::string clean_text(const char *s)
	{
		std::string out;
		for (; s != nullptr && *s != 0 && out.size() < 64; ++s)
		{
			const unsigned char c = static_cast<unsigned char>(*s);
			if (c >= 0x20 && c < 0x7F && c != '"' && c != '\\')
				out.push_back(char(c));
		}
		while (!out.empty() && out.back() == ' ')
			out.pop_back();
		return out;
	}

	struct Cue
	{
		std::string kind, name; // "play" / "trigger" / "resume"
	};

	/// An extra animator parameter (astra_provider_param). `clear`: send null once (back to the set's default).
	struct Param
	{
		std::string name;
		float value = 0.0f;
		bool clear = false;
	};
	constexpr size_t kMaxParams = 16;

	/// The provider's present callback (astra_provider_on_present).
	struct PresentCallback
	{
		void (*fn)(void *) = nullptr;
		void *context = nullptr;
	};

	/// Everything providers said, for the present thread.
	struct State
	{
		CameraRing cameras;
		SeqLocked<Avatar> avatar;
		SeqLocked<Light> light;
		SeqLocked<Feet> feet;     // written by the present thread (layer.cpp), read by the provider
		SeqLocked<Head> head;     // written by the present thread (layer.cpp), read by the provider
		SeqLocked<Ground> ground; // written by the provider, read by the link
		SeqLocked<Touch> touch;   // written by the provider, read by the link
		std::atomic<bool> touch_taken{false}; // the link's engine reads touches (its caps list `touch`)
		std::atomic<bool> visible{true};
		std::atomic<uint64_t> calls{0}, refused{0};
		std::atomic<uint64_t> frame_epoch{0}; // astra_provider_rebase: the next placement is in a new frame
		std::atomic<uint64_t> cuts{0};        // astra_provider_cut: the next placement puts her somewhere
		std::atomic<bool> gathers{false};     // the provider puts her where her star is (it asked, or named a file): said in the hello
		std::atomic<bool> sizes_her{false};   // the provider multiplies her size in itself, from its next placement on
		std::atomic<uint64_t> placed{0};      // placements so far

		void push_cue(const char *kind, const char *name)
		{
			Cue c;
			c.kind = kind ? kind : "";
			if (c.kind == "resume")
				c.name.clear();
			else if ((c.kind == "play" || c.kind == "trigger") && valid_name(name))
				c.name = name;
			else
			{
				++refused;
				return;
			}
			std::lock_guard<std::mutex> lock(m_lock);
			if (m_cues.size() < 32)
				m_cues.push_back(std::move(c));
		}
		std::vector<Cue> take_cues()
		{
			std::lock_guard<std::mutex> lock(m_lock);
			std::vector<Cue> out;
			out.swap(m_cues);
			return out;
		}
		void set_identity(const char *integration, const char *game)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_integration = clean_text(integration);
			m_game = clean_text(game);
		}
		void identity(std::string &integration, std::string &game)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			integration = m_integration;
			game = m_game;
		}

		/// The game's engine as the provider declares it ("unreal"; "" none). False (kept as it was): not a name.
		bool set_engine(const char *engine)
		{
			const bool reset = engine == nullptr || *engine == 0;
			if (!reset && !valid_name(engine))
			{
				++refused;
				return false;
			}
			std::lock_guard<std::mutex> lock(m_lock);
			m_engine = reset ? "" : engine;
			return true;
		}
		std::string engine()
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_engine;
		}

		/// The point of her that her placement names: "feet" or a bone. False (kept as it was): not an identifier.
		bool set_anchor(const char *point)
		{
			const bool reset = point == nullptr || *point == 0;
			if (!reset && !valid_ident(point))
			{
				++refused;
				return false;
			}
			std::lock_guard<std::mutex> lock(m_lock);
			m_anchor = reset ? "feet" : point;
			return true;
		}
		std::string anchor()
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_anchor;
		}

		/// Something carries her and the air with her (a car's seat): kept until changed, sent with every placement.
		void set_carried(bool on)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_carried = on;
		}
		bool carried()
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_carried;
		}

		/// Sets (a number) or hands back (NaN) an extra parameter. Refused: a bad name, speed/airborne (they come
		/// with the placement), an infinity, or a 17th name.
		bool set_param(const char *name, float value)
		{
			const bool clear = value != value;
			if (!valid_ident(name) || std::strcmp(name, "speed") == 0 || std::strcmp(name, "airborne") == 0 || (!clear && value - value != 0.0f))
			{
				++refused;
				return false;
			}
			std::lock_guard<std::mutex> lock(m_lock);
			for (Param &p : m_params)
				if (p.name == name)
				{
					p.value = clear ? 0.0f : value;
					p.clear = clear;
					return true;
				}
			if (clear)
				return true; // never set: nothing to hand back
			if (m_params.size() >= kMaxParams)
			{
				++refused;
				return false;
			}
			m_params.push_back(Param{name, value, false});
			return true;
		}
		/// The parameters to send with this placement; one handed back is in it once (clear), then forgotten.
		std::vector<Param> take_params()
		{
			std::lock_guard<std::mutex> lock(m_lock);
			std::vector<Param> out = m_params;
			for (size_t i = m_params.size(); i-- > 0;)
				if (m_params[i].clear)
					m_params.erase(m_params.begin() + std::ptrdiff_t(i));
			return out;
		}

		/// How fast the game's world runs (astra_provider_time): a scale from 0, at most kMaxTime, or NaN - its own rate.
		/// False (kept as it was): negative or infinite.
		bool set_time(float scale)
		{
			const bool own = scale != scale;
			if (!own && !(scale >= 0.0f && scale - scale == 0.0f))
			{
				++refused;
				return false;
			}
			std::lock_guard<std::mutex> lock(m_lock);
			m_time = own ? scale : (scale > kMaxTime ? kMaxTime : scale);
			return true;
		}
		/// The scale the provider said last (NaN: the world's own rate, or nothing said).
		float time()
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_time;
		}
		/// Her engine's bound on the `time` message's scale (MAX_WORLD_TIME): a faster world is said as this.
		static constexpr float kMaxTime = 4.0f;

		void set_present_callback(void (*fn)(void *), void *context)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_present = PresentCallback{fn, fn != nullptr ? context : nullptr};
		}
		PresentCallback present_callback()
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_present;
		}

		/// astra_provider_rebase: one more frame (turn nullptr: the same axes); its epoch and the frames' turn in one. The
		/// head given before is in the old frame: forgotten.
		void rebase(const float *turn)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			if (turn != nullptr)
				quat_mul(turn, m_turn, m_turn); // this frame's turn after all the ones before
			++frame_epoch;
			m_has_look = false;
		}
		/// The frame a placement is in: its epoch and the frames' turn, read together.
		void frame_now(uint64_t &epoch, float turn[4])
		{
			std::lock_guard<std::mutex> lock(m_lock);
			epoch = frame_epoch.load();
			for (int i = 0; i < 4; ++i)
				turn[i] = m_turn[i];
		}

		/// astra_provider_look: the player's head for the placements from now on; nullptr: none.
		void set_look(const double *pos)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_has_look = pos != nullptr;
			for (int i = 0; pos != nullptr && i < 3; ++i)
				m_look[i] = pos[i];
		}
		/// What a placement carries of it: false, none.
		bool look_now(double out[3])
		{
			std::lock_guard<std::mutex> lock(m_lock);
			for (int i = 0; m_has_look && i < 3; ++i)
				out[i] = m_look[i];
			return m_has_look;
		}

		/// Her engine said where her star is (the provider's coordinates, as of the placement with `epoch`), or - nullptr -
		/// that she gathers no more.
		void set_gather(const double *pos, uint64_t epoch, int64_t now)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_gathering = pos != nullptr;
			if (pos == nullptr)
				return;
			m_gather_n = m_gather_n == ~0u ? 1 : m_gather_n + 1;
			m_gather_epoch = epoch;
			m_gather_at = now;
			for (int i = 0; i < 3; ++i)
				m_gather[i] = pos[i];
		}
		/// Where she gathers now (n 0: nowhere). A point said before the provider's coordinates changed names no place in
		/// the new ones: nowhere.
		gather_rules::Point gather_now(int64_t now)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			gather_rules::Point p;
			if (!m_gathering || m_gather_epoch != frame_epoch.load())
				return p;
			p.n = m_gather_n;
			p.age_ms = now - m_gather_at;
			for (int i = 0; i < 3; ++i)
				p.pos[i] = m_gather[i];
			return p;
		}
		/// The file a provider on the pipe reads her star's place from; its revision goes up at every S line (a new game
		/// session makes the file anew). False: not such a file.
		bool set_gather_file(const char *path)
		{
			if (path == nullptr || !gather_rules::file_ok(path))
			{
				++refused;
				return false;
			}
			std::lock_guard<std::mutex> lock(m_lock);
			m_gather_file = path;
			++m_gather_file_rev;
			gathers = true;
			return true;
		}
		unsigned gather_file(std::string &path)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			path = m_gather_file;
			return m_gather_file_rev;
		}

		/// Her size as the player set it: her engine's number and the add-on's own `Size` (the link says both). True: it
		/// is another than it was.
		bool set_size(float engine, float own)
		{
			const float k = size_rules::sane(size_rules::sane(engine) * size_rules::sane(own));
			std::lock_guard<std::mutex> lock(m_lock);
			if (k == m_size)
				return false;
			m_size = k;
			m_size_n = m_size_n == ~0u ? 1 : m_size_n + 1;
			return true;
		}
		float size()
		{
			std::lock_guard<std::mutex> lock(m_lock);
			return m_size;
		}
		/// The file a provider on the pipe reads it from (the Z line); nullptr: none any more. False: not such a file.
		bool set_size_file(const char *path)
		{
			if (path != nullptr && !size_rules::file_ok(path))
			{
				++refused;
				return false;
			}
			std::lock_guard<std::mutex> lock(m_lock);
			m_size_file = path != nullptr ? path : "";
			++m_size_file_rev;
			return true;
		}
		unsigned size_file(std::string &path, std::string &record)
		{
			std::lock_guard<std::mutex> lock(m_lock);
			path = m_size_file;
			record = size_rules::record(m_size_n, m_size);
			return m_size_file_rev;
		}

	private:
		std::mutex m_lock;
		std::vector<Cue> m_cues;
		std::string m_integration, m_game, m_engine;
		std::string m_anchor = "feet";
		bool m_carried = false;
		std::vector<Param> m_params;
		float m_time = std::numeric_limits<float>::quiet_NaN();
		PresentCallback m_present;
		float m_turn[4] = {0, 0, 0, 1};
		bool m_has_look = false;
		double m_look[3] = {};
		bool m_gathering = false;
		unsigned m_gather_n = 0, m_gather_file_rev = 0;
		uint64_t m_gather_epoch = 0;
		int64_t m_gather_at = 0;
		double m_gather[3] = {};
		std::string m_gather_file;
		float m_size = 1.0f;
		unsigned m_size_n = 1, m_size_file_rev = 0;
		std::string m_size_file;
	};

	/// No NaN, no infinity (x - x is 0 only for a finite x).
	inline bool finite3(const double v[3])
	{
		return v != nullptr && v[0] == v[0] && v[1] == v[1] && v[2] == v[2] && v[0] - v[0] == 0 && v[1] - v[1] == 0 && v[2] - v[2] == 0;
	}
	inline bool finite3(const float v[3])
	{
		return v != nullptr && v[0] - v[0] == 0 && v[1] - v[1] == 0 && v[2] - v[2] == 0;
	}

	/// Is `up` a tilt worth sending? The engine reads ANY "up" it is given as one (a vehicle's lean, a ladder): she then
	/// faces exactly as the game asks, every frame, and her stepped turns and planted feet are off - a figure on a
	/// turntable. AstraUE writes 0 1 0 in every A line, so in every Unreal game she spun on the spot. Within 1 degree of
	/// +Y (glTF up) she stands upright: no "up" at all. Zero length: none either.
	inline bool tilted(const float up[3])
	{
		if (up == nullptr || !finite3(up))
			return false;
		const float len = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
		return len > 1e-6f && up[1] / len < 0.99985f; // cos 1 degree
	}
}
