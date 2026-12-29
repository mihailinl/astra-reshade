#pragma once
// The game's upscaler's sub-pixel jitter for the frame being presented: what upscaler.cpp's hooks saw, kept and picked
// here. A game with temporal antialiasing (DLSS/DLAA, FSR, XeSS) draws each frame - its depth too - with the camera
// moved by a new fraction of a pixel and shows the average of many; her depth test against one frame's depth
// flickered where thin things stand (grass at her feet under DLAA in The Witcher 3, 2026-12-07). The jitter tells the
// effect where in each pixel the game sampled its depth this frame, so it tests her there (AstraPassthrough.fx).
//   Streamline (DLSS, DLAA): sl::Constants (jitterOffset) arrive by slSetConstants for a (viewport, frame) before
//     slEvaluateFeature evaluates that (viewport, frame) - several frames may be in flight, so the jitter is the one
//     set for the frame evaluated, never simply the newest set.
//   FidelityFX (FSR) and XeSS: the jitter arrives with the evaluation itself (ffxDispatch, xessD3D12Execute).
// The frame's camera matrices beside the jitter (Motion): her motion vectors into the upscaler's (frame_meta kMotion).
// Portable (no Windows): tests/core_tests.cpp drives it.
#include <cmath>
#include <cstdint>

namespace upscaler_rules
{
	enum Api : int
	{
		kNone = 0,
		kStreamline = 1,
		kFidelityFx = 2,
		kXess = 3,
	};

	inline const char *api_name(int api)
	{
		return api == kStreamline ? "Streamline (DLSS/DLAA)" : api == kFidelityFx ? "FidelityFX (FSR)" : api == kXess ? "XeSS" : "none";
	}

	/// The jitter in the game's render pixels, as the game handed it to its upscaler (its sign convention is the SDK's;
	/// the effect's JitterSign turns it into where the sample was). api kNone: no upscaler evaluated lately.
	struct Jitter
	{
		float x = 0.0f, y = 0.0f;
		int api = kNone;
	};

	constexpr uint32_t kAnyViewport = 0xFFFFFFFFu;

	/// What her motion vectors into the game's upscaler need of the frame's constants (Streamline's sl::Constants;
	/// FidelityFX and XeSS hand theirs in forms not read yet): the game's matrix from this frame's clip space - its
	/// depth buffer's values for z - to the frame before's, as four ROWS r with prev[i] = dot(r[i], clip) however the game
	/// stored it (as_rows); the scale that takes its stored vectors to uv (mvecScale); sl::Boolean flags (0 no, 1 yes,
	/// 2 not given). known: the matrix's order could be told (matrix_order) - otherwise her vectors are not written.
	struct Motion
	{
		float prev_clip[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
		float mvec_scale[2] = {0.0f, 0.0f};
		uint8_t camera_motion = 2, jittered = 2;
		bool known = false;
	};

	/// How a game means an sl::float4x4 (four float4 in memory), told from its view-to-clip projection, whose w is the
	/// view depth: +1 a row vector times the matrix (DirectXMath's v * M: that 1 sits at [2][3]), -1 the matrix times a
	/// column vector (at [3][2]), 0 neither or both (orthographic, a near plane at exactly 1, not a projection at all).
	inline int matrix_order(const float view_to_clip[4][4])
	{
		auto one = [](float v) { return std::fabs(std::fabs(v) - 1.0f) < 1e-4f; };
		if (!(std::fabs(view_to_clip[3][3]) < 1e-4f))
			return 0; // w = 1 always: orthographic
		const bool row = one(view_to_clip[2][3]), column = one(view_to_clip[3][2]);
		return row == column ? 0 : row ? 1 : -1;
	}

	/// m (the game's, in memory order) as rows of "the matrix times a column vector", by matrix_order's `order` (+1, -1).
	inline void as_rows(const float m[4][4], int order, float out[4][4])
	{
		for (int i = 0; i < 4; ++i)
			for (int j = 0; j < 4; ++j)
				out[i][j] = order > 0 ? m[j][i] : m[i][j];
	}

	/// A Motion from the game's sl::Constants fields; known when the order is told and nothing is NaN or infinite.
	inline Motion motion_from(const float view_to_clip[4][4], const float clip_to_prev[4][4], const float mvec_scale[2], uint8_t camera_motion,
		uint8_t jittered)
	{
		Motion m;
		const int order = matrix_order(view_to_clip);
		bool finite = std::isfinite(mvec_scale[0]) && std::isfinite(mvec_scale[1]) && mvec_scale[0] != 0.0f && mvec_scale[1] != 0.0f;
		for (int i = 0; i < 4; ++i)
			for (int j = 0; j < 4; ++j)
				finite = finite && std::isfinite(clip_to_prev[i][j]);
		if (order == 0 || !finite)
			return m;
		as_rows(clip_to_prev, order, m.prev_clip);
		m.mvec_scale[0] = mvec_scale[0];
		m.mvec_scale[1] = mvec_scale[1];
		m.camera_motion = camera_motion;
		m.jittered = jittered;
		m.known = true;
		return m;
	}

	/// Not thread-safe: the hooks and the present each call it under one lock (upscaler.cpp).
	class Keeper
	{
	public:
		static constexpr int kSlots = 16;
		/// Presents in a row with no evaluation before the jitter counts as gone (the player turned the upscaler off,
		/// a menu draws without it): the effect then tests her as with no upscaler at all.
		static constexpr int kStale = 3;

		/// Streamline: the constants of (viewport, frame) - the jitter, and the matrices her motion vectors need.
		void constants(uint32_t viewport, uint32_t frame, float x, float y, const Motion &motion = Motion())
		{
			Slot *s = find(viewport, frame);
			if (s == nullptr)
			{
				s = &m_slots[m_next];
				m_next = (m_next + 1) % kSlots;
			}
			*s = Slot{true, viewport, frame, x, y, motion};
			m_unclaimed = static_cast<int>(s - m_slots);
			++m_setSincePresent;
		}

		/// Streamline: (viewport, frame) evaluated - its constants' jitter is the frame's. kAnyViewport: the inputs named
		/// none (the newest constants of that frame on any viewport). False: no constants were set for it.
		bool evaluated(uint32_t viewport, uint32_t frame)
		{
			const Slot *s = find(viewport, frame);
			if (s == nullptr)
				return false;
			m_unclaimed = -1;
			take(Jitter{s->x, s->y, kStreamline}, s->motion);
			return true;
		}

		/// FidelityFX, XeSS: an evaluation carrying its own jitter. Its matrices are those of the newest Streamline
		/// constants set since the last evaluation, when their jitter is this one up to each axis' sign (the APIs' signs
		/// may differ): Cyberpunk with XeSS keeps setting Streamline's constants every frame (2026-12-08), and her motion
		/// vectors need them. Else none (her motion vectors are not written). True: the matrices were taken.
		bool evaluated_with(int api, float x, float y)
		{
			Motion motion;
			if (m_unclaimed >= 0)
			{
				const Slot &s = m_slots[m_unclaimed];
				if (same_jitter(s.x, x) && same_jitter(s.y, y))
					motion = s.motion;
			}
			m_unclaimed = -1;
			take(Jitter{x, y, api}, motion);
			return motion.known;
		}

		/// Once per present: the jitter of the newest evaluation, or none when no evaluation came for kStale presents.
		/// `previous`: the newest as of the present before this one - for checking which frame the presented depth
		/// belongs to (a game whose render thread evaluates the next frame before presenting this one).
		Jitter present(Jitter *previous = nullptr)
		{
			const bool live = m_sinceEval < kStale;
			if (m_sinceEval < kStale)
				++m_sinceEval;
			if (previous != nullptr)
				*previous = m_lastPresented;
			m_lastPresented = live ? m_newest : Jitter{};
			m_motionPresented = live ? m_newestMotion : Motion();
			m_setSincePresent = 0;
			return m_lastPresented;
		}

		/// The matrices of the evaluation the last present() returned the jitter of (not known: none lately, or not
		/// Streamline's).
		const Motion &motion() const
		{
			return m_motionPresented;
		}

		/// The matrices of the newest evaluation, when no present() came after it (else not known: they are a picture old).
		Motion motion_now() const
		{
			return m_sinceEval == 0 ? m_newestMotion : Motion();
		}

		/// At a present, before present() is called for it: the matrices of the picture being presented, where no hooked
		/// upscaler evaluated it but the game sets Streamline's constants all the same (The Witcher 3 with FidelityFX, which is
		/// compiled into it, or with none). Known only when they were set exactly once since the present before: more would be
		/// two pictures' or two views', none an old picture's.
		Motion motion_shown() const
		{
			return m_sinceEval > 0 && m_unclaimed >= 0 && m_setSincePresent == 1 ? m_slots[m_unclaimed].motion : Motion();
		}

	private:
		struct Slot
		{
			bool used = false;
			uint32_t viewport = 0, frame = 0;
			float x = 0.0f, y = 0.0f;
			Motion motion;
		};

		Slot *find(uint32_t viewport, uint32_t frame)
		{
			// the newest first: walk back from the last slot written
			for (int i = 1; i <= kSlots; ++i)
			{
				Slot &s = m_slots[(m_next - i + kSlots) % kSlots];
				if (s.used && s.frame == frame && (viewport == kAnyViewport || s.viewport == viewport))
					return &s;
			}
			return nullptr;
		}

		void take(const Jitter &j, const Motion &m)
		{
			m_newest = j;
			m_newestMotion = m;
			m_sinceEval = 0;
		}

		static bool same_jitter(float a, float b)
		{
			return std::fabs(std::fabs(a) - std::fabs(b)) < 1e-3f;
		}

		Slot m_slots[kSlots] = {};
		int m_next = 0;
		/// The slot the newest constants were written to, until an evaluation claims it (-1: none since).
		int m_unclaimed = -1;
		Jitter m_newest, m_lastPresented;
		Motion m_newestMotion, m_motionPresented;
		int m_sinceEval = kStale;
		int m_setSincePresent = 0; // constants set, by any viewport
	};

	/// Streamline's buffer types (sl_core_types.h) that matter for drawing her into the frame before the upscaler.
	inline const char *buffer_name(uint32_t type)
	{
		switch (type)
		{
		case 0: return "depth";
		case 1: return "motion vectors";
		case 2: return "HUD-less colour";
		case 3: return "input colour";
		case 4: return "output colour";
		case 13: return "exposure";
		case 23: return "UI colour+alpha";
		case 34: return "alpha";
		case 35: return "opaque colour";
		case 36: return "reactive mask";
		case 37: return "transparency+composition mask";
		case 39: return "colour before particles";
		default: return "other";
		}
	}

	/// What a game tags for its upscaler (Streamline's slSetTag / slSetTagForFrame, or a tag among slEvaluateFeature's
	/// inputs), read to see what drawing her into the frame BEFORE the upscaler takes (PRE-TAA-PLAN.md in the lane): the
	/// input colour's format (HDR before the tonemapper, or already toned), its size (the render resolution), the depth
	/// and motion vectors. Tags come every frame and a game may alternate two resources per type (a history pair), so a
	/// line is logged only when a type shows a description not seen for it before - and kLines at most a session.
	struct Tag
	{
		uint32_t type = 0;
		uint64_t native = 0;
		uint32_t format = 0, width = 0, height = 0, state = 0, lifecycle = 0;
		uint32_t ex = 0, ey = 0, ew = 0, eh = 0; // the extent used (0 x 0: all of it)
	};

	/// Not thread-safe: the hooks call it under one lock (upscaler.cpp).
	class TagBook
	{
	public:
		static constexpr uint32_t kTypes = 40;
		static constexpr int kKinds = 4;   // descriptions remembered per type
		static constexpr int kNatives = 8; // resources counted per type
		static constexpr int kLines = 48;

		/// A tag seen. True: log it (a description new for its type, lines left); `resources`: how many distinct
		/// resources this type has been given so far (up to kNatives).
		bool seen(const Tag &t, int *resources = nullptr)
		{
			if (t.type >= kTypes)
				return false;
			PerType &p = m_types[t.type];
			if (!knows(t.type, t.native) && p.natives < kNatives)
				p.native[p.natives++] = t.native;
			if (resources != nullptr)
				*resources = p.natives;
			for (int i = 0; i < p.kinds; ++i)
				if (same(p.kind[i], t))
					return false;
			p.kind[p.next] = t;
			p.next = (p.next + 1) % kKinds;
			if (p.kinds < kKinds)
				++p.kinds;
			if (m_lines >= kLines)
				return false;
			++m_lines;
			return true;
		}

		/// Has `native` been tagged as `type`? (Its description was read already: no need to ask the resource again.)
		bool knows(uint32_t type, uint64_t native) const
		{
			if (type >= kTypes)
				return false;
			const PerType &p = m_types[type];
			for (int i = 0; i < p.natives; ++i)
				if (p.native[i] == native)
					return true;
			return false;
		}

	private:
		static bool same(const Tag &a, const Tag &b)
		{
			return a.format == b.format && a.width == b.width && a.height == b.height && a.state == b.state && a.lifecycle == b.lifecycle &&
				   a.ex == b.ex && a.ey == b.ey && a.ew == b.ew && a.eh == b.eh;
		}

		struct PerType
		{
			Tag kind[kKinds];
			int kinds = 0, next = 0;
			uint64_t native[kNatives] = {};
			int natives = 0;
		};

		PerType m_types[kTypes];
		int m_lines = 0;
	};

	/// A state a texture is in where an upscaler reads it (D3D12_RESOURCE_STATES - the values of ReShade's
	/// resource_usage): a shader resource and nothing that writes. XeSS's params do not say the state of its inputs, so
	/// upscaler.cpp takes it from the game's barriers, and only one of these counts: a barrier that puts the texture back
	/// to being drawn into for the next frame, recorded on another thread before XeSS's call, must not.
	inline bool read_state(uint32_t s)
	{
		constexpr uint32_t shader_resource = 0x40 | 0x80;
		// render target, unordered access, depth write, stream out, copy dest, resolve dest; ReShade's `general`
		constexpr uint32_t writes = 0x4 | 0x8 | 0x10 | 0x100 | 0x400 | 0x1000 | 0x80000000u;
		return (s & shader_resource) != 0 && (s & writes) == 0;
	}

	/// A FidelityFX resource state (FfxApiResourceState, ffx_api_types.h) as the D3D12 state it stands for (its DX12
	/// backend's mapping) - only the states an upscaler's input is read in; 0 for any other (her pass is then not drawn).
	inline uint32_t d3d12_state_of_ffx(uint32_t s)
	{
		constexpr uint32_t compute_read = 1u << 2, pixel_read = 1u << 3, copy_src = 1u << 4;
		if (s == compute_read)
			return 0x40; // NON_PIXEL_SHADER_RESOURCE
		if (s == pixel_read)
			return 0x80; // PIXEL_SHADER_RESOURCE
		if (s == (pixel_read | compute_read))
			return 0xc0;
		if (s == (copy_src | compute_read))
			return 0xac3; // GENERIC_READ
		return 0;
	}

	/// What her pass before an upscaler called with its inputs (XeSS's execute params, FidelityFX's dispatch description)
	/// reads of the call: the input size (the render resolution), where the colour, motion vectors and depth sit in their
	/// textures (FidelityFX: at the corner), those textures' own sizes (their D3D12 descriptions; 0 x 0: none given) and
	/// the output's.
	struct Inputs
	{
		uint32_t in_w = 0, in_h = 0;
		uint32_t colour_base[2] = {}, mv_base[2] = {}, depth_base[2] = {};
		uint32_t colour_w = 0, colour_h = 0, mv_w = 0, mv_h = 0, depth_w = 0, depth_h = 0, out_w = 0, out_h = 0;
	};

	/// Which of the inputs her pass uses: the colour (she is drawn into it - not: she is drawn at presentation), the depth
	/// (she is tested against it), the motion vectors (hers are written into them). `why`: the colour refused.
	struct InputUse
	{
		bool colour = false, depth = false, mv = false;
		const char *why = "";
	};

	inline InputUse use_inputs(const Inputs &x)
	{
		InputUse u;
		// an input size outside the colour texture: not the params' layout this add-on reads (another SDK version)
		if (x.in_w == 0 || x.in_h == 0 || x.colour_w < x.in_w || x.colour_h < x.in_h)
		{
			u.why = "the input size is not within the input colour's texture (params of another layout?)";
			return u;
		}
		if (x.colour_base[0] != 0 || x.colour_base[1] != 0)
		{
			u.why = "the input colour is off its texture's corner"; // pretone draws at the corner
			return u;
		}
		u.colour = true;
		u.depth = x.depth_w >= x.in_w && x.depth_h >= x.in_h && x.depth_base[0] == 0 && x.depth_base[1] == 0;
		// motion vectors at the OUTPUT size (XeSS's HIGH_RES_MV, FSR's display-resolution vectors) are not written into:
		// hers are made at the input's
		const bool high_res = x.out_w > x.in_w && x.mv_w >= x.out_w && x.mv_h >= x.out_h;
		u.mv = !high_res && x.mv_w >= x.in_w && x.mv_h >= x.in_h && x.mv_base[0] == 0 && x.mv_base[1] == 0;
		return u;
	}
}