// pet_clip.hpp - the parts of V's petting clip (stage D) and how far his hand is aimed at her real head through it.
//
// The clip (cyberpunk/tools/pet/bl_pet.py: INTRO_N, STROKE_N, OUTRO_N at 30 fps) is one motion: V reaches out, strokes
// her, takes his hand back. It was made for a head at one place; her real one is a little elsewhere. The game's hand IK
// holds his wrist at "the clip's own wrist + a shift", and the shift is eased in while the hand is still over her and
// eased out once it is off her, so it never moves his hand at once.
//
// Portable C++ (tests/pet_clip_tests.cpp).
#pragma once

#include <algorithm>

namespace astra::pet_clip
{
constexpr double kIn = 1.0, kStroke = 3.3, kOut = 1.0; // s
constexpr double kLength = kIn + kStroke + kOut;

// 0..1 with no jump in speed or acceleration at either end
inline double smoother(double x)
{
	x = std::clamp(x, 0.0, 1.0);
	return x * x * x * (x * (6 * x - 15) + 10);
}

// The shift's share at `t` s into the clip: 0 while his arm hangs, 1 from a little before the palm lands until a little
// after it lifts, 0 again before the clip ends.
inline double aim(double t)
{
	const double in = smoother(t / (0.8 * kIn));
	const double out = smoother((t - kIn - kStroke - 0.1 * kOut) / (0.8 * kOut));
	return in * (1.0 - out);
}

// His palm is on her (or just leaving her): the touch goes to her engine.
inline bool touching(double t)
{
	return t < kIn + kStroke + 0.3 * kOut;
}
} // namespace astra::pet_clip
