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
// Portable (no Windows): tests/core_tests.cpp drives it.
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

	/// Not thread-safe: the hooks and the present each call it under one lock (upscaler.cpp).
	class Keeper
	{
	public:
		static constexpr int kSlots = 16;
		/// Presents in a row with no evaluation before the jitter counts as gone (the player turned the upscaler off,
		/// a menu draws without it): the effect then tests her as with no upscaler at all.
		static constexpr int kStale = 3;

		/// Streamline: the constants of (viewport, frame).
		void constants(uint32_t viewport, uint32_t frame, float x, float y)
		{
			Slot *s = find(viewport, frame);
			if (s == nullptr)
			{
				s = &m_slots[m_next];
				m_next = (m_next + 1) % kSlots;
			}
			*s = Slot{true, viewport, frame, x, y};
		}

		/// Streamline: (viewport, frame) evaluated - its constants' jitter is the frame's. kAnyViewport: the inputs named
		/// none (the newest constants of that frame on any viewport). False: no constants were set for it.
		bool evaluated(uint32_t viewport, uint32_t frame)
		{
			const Slot *s = find(viewport, frame);
			if (s == nullptr)
				return false;
			take(Jitter{s->x, s->y, kStreamline});
			return true;
		}

		/// FidelityFX, XeSS: an evaluation carrying its own jitter.
		void evaluated_with(int api, float x, float y)
		{
			take(Jitter{x, y, api});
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
			return m_lastPresented;
		}

	private:
		struct Slot
		{
			bool used = false;
			uint32_t viewport = 0, frame = 0;
			float x = 0.0f, y = 0.0f;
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

		void take(const Jitter &j)
		{
			m_newest = j;
			m_sinceEval = 0;
		}

		Slot m_slots[kSlots] = {};
		int m_next = 0;
		Jitter m_newest, m_lastPresented;
		int m_sinceEval = kStale;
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
}
