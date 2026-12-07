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
}
