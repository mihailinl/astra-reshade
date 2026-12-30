// floor_line.hpp - does the floor go on along a line? For a game with no map of where one can walk to ask about it:
// rays at her knees pass over a roof's edge, and she walked on over it, in the air at her player's height.
#pragma once

#include <algorithm>
#include <cmath>

namespace astra::follow
{
constexpr double FLOOR_STRIDE = 0.5; // m between two looks at the floor
constexpr double FLOOR_DOWN = 1.1;   // m: the floor falls no more than this in a stride (a steep stair and a step on it)
constexpr double FLOOR_UP = 1.0;     // m: ...nor rises more: higher is over her head or a wall, and a wall is the lines' business

constexpr double EDGE_AHEAD = 0.3;   // m: she stops this far from an edge

/// `floor(x, y, top, bottom)`: the height of the highest floor there between the two heights, NaN: none.
/// A crack one look falls into is no edge; two looks in a row, or the last one, are. True where nothing is known: no floor
/// under the line's own beginning (a lift, a boat).
template <class Floor> inline bool floor_goes_on(double x0, double y0, double z0, double x1, double y1, Floor floor)
{
	double at = floor(x0, y0, z0 + 0.5, z0 - 1.5);
	if (std::isnan(at))
		return true;
	const int n = std::clamp(static_cast<int>(std::ceil(std::hypot(x1 - x0, y1 - y0) / FLOOR_STRIDE)), 1, 120);
	for (int i = 1, missed = 0; i <= n; ++i)
	{
		const double k = double(i) / n, z = floor(x0 + (x1 - x0) * k, y0 + (y1 - y0) * k, at + FLOOR_UP, at - FLOOR_DOWN);
		if (!std::isnan(z))
			at = z, missed = 0;
		else if (++missed > 1 || i == n)
			return false;
	}
	return true;
}

/// Her step (dx, dy) of this frame would take her to an edge: the floor she is on ends EDGE_AHEAD of her.
template <class Floor> inline bool at_edge(double x, double y, double z, double dx, double dy, Floor floor)
{
	const double d = std::hypot(dx, dy);
	return d > 1e-6 && !floor_goes_on(x, y, z, x + dx / d * EDGE_AHEAD, y + dy / d * EDGE_AHEAD, floor);
}
} // namespace astra::follow
