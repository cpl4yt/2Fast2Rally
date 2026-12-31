#pragma once
// Easing curves and springs for everything that moves for show.
#include <algorithm>
#include <cmath>

namespace anim {
	inline float unit(float t) { return std::clamp(t, 0.0f, 1.0f); }
	inline float smooth(float t) { t = unit(t); return t * t * (3.0f - 2.0f * t); }
	inline float outCubic(float t) { t = 1.0f - unit(t); return 1.0f - t * t * t; }
	// Overshoots a little, then settles on 1.
	inline float outBack(float t) { t = unit(t) - 1.0f; return 1.0f + 2.7f * t * t * t + 1.7f * t * t; }
	// Moves v toward target the same way at any frame rate; a higher rate is quicker.
	inline float follow(float v, float target, float rate, float dt) { return target + (v - target) * std::exp(-rate * dt); }
	// A knock that rings and dies away, from 0 at t = 0.
	inline float ring(float t, float speed, float damping) { return t < 0.0f ? 0.0f : std::sin(t * speed) * std::exp(-t * damping); }
}
