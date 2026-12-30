#pragma once
// 2D shapes the engine's canvas has no call for, and pictures to draw them in.
#include "maths.h"
#include <pe/gfx/renderTarget.h>
#include <pe/ui/ui.h>
#include <algorithm>
#include <cmath>
#include <vector>

// The whole of a render target's picture: its first row is at the bottom.
constexpr pe::Rect kUpright{ 0.0f, 1.0f, 1.0f, -1.0f };

namespace shapes {
	// Where a point in the world shows on screen. Something behind the camera comes out
	// mirrored in front of it: check for that first.
	inline pe::Vec2 onScreen(pe::Vec3 p, const pe::Camera& cam) {
		const pe::Vec2 screen = pe::ui::screenSize();
		const pe::Vec4 clip = cam.viewProjection(screen.x / screen.y) * pe::Vec4(p, 1.0f);
		if (clip.w == 0.0f) return screen * 0.5f;
		return pe::Vec2(clip.x / clip.w + 1.0f, 1.0f - clip.y / clip.w) * 0.5f * screen;
	}

	// Whole pixels, for thin bars and rules that should stay sharp.
	inline pe::Rect pixels(float x, float y, float w, float h) { return { std::trunc(x), std::trunc(y), std::trunc(w), std::trunc(h) }; }
	inline void box(pe::Vec2 at, pe::Vec2 size, pe::Color c) { pe::ui::canvas().rect({ at.x, at.y, size.x, size.y }, c); }

	// `roundness` is how much of the short side the corners take up, 0 to 1.
	inline float radius(const pe::Rect& r, float roundness) { return std::clamp(roundness, 0.0f, 1.0f) * std::min(r.width, r.height) * 0.5f; }
	inline void rounded(pe::Rect r, float roundness, pe::Color c) { pe::ui::canvas().roundedRect(r, radius(r, roundness), c); }
	// A line just outside the edge.
	inline void roundedOutline(pe::Rect r, float roundness, float thickness, pe::Color c) {
		pe::ui::canvas().outline({ r.x - thickness, r.y - thickness, r.width + thickness * 2, r.height + thickness * 2 }, thickness, c, radius(r, roundness) + thickness);
	}

	inline void ellipse(pe::Vec2 center, float rx, float ry, pe::Color c) {
		constexpr int kSteps = 36;
		const auto at = [&](int i) { return center + pe::Vec2(std::cos(i * 2 * maths::kPi / kSteps) * rx, std::sin(i * 2 * maths::kPi / kSteps) * ry); };
		for (int i = 0; i < kSteps; ++i) pe::ui::canvas().triangle(center, at(i), at(i + 1), c);
	}

	inline void line(pe::Vec2 a, pe::Vec2 b, float thickness, pe::Color color) {
		const float length = glm::distance(a, b);
		if (length <= 0.0f) return;
		const pe::Vec2 way = (b - a) / length, side = pe::Vec2(-way.y, way.x) * (thickness * 0.5f);
		pe::Batch2D& c = pe::ui::canvas();
		c.triangle(a + side, b + side, b - side, color);
		c.triangle(a + side, b - side, a - side, color);
	}

	// Angles in degrees, clockwise from the right.
	inline void ring(pe::Vec2 center, float inner, float outer, pe::Color color, float from = 0.0f, float to = 360.0f) {
		const int steps = std::max(6, (int)(std::fabs(to - from) / 8.0f));
		const auto at = [&](int i) { const float a = (from + (to - from) * i / steps) * maths::kDegToRad; return pe::Vec2(std::cos(a), std::sin(a)); };
		pe::Batch2D& c = pe::ui::canvas();
		for (int i = 0; i < steps; ++i) {
			const pe::Vec2 a = at(i), b = at(i + 1);
			c.triangle(center + a * outer, center + b * outer, center + b * inner, color);
			c.triangle(center + a * outer, center + b * inner, center + a * inner, color);
		}
	}

	// In whole-pixel strips, so they neither overlap nor leave gaps.
	inline void gradient(pe::Rect r, pe::Color from, pe::Color to, bool across) {
		const float length = across ? r.width : r.height;
		const int steps = std::clamp((int)length, 1, 256);
		const auto blend = [&](int i) {
			const float t = steps > 1 ? (float)i / (steps - 1) : 0.0f;
			const pe::Vec4 c = glm::mix(pe::Vec4(from.r, from.g, from.b, from.a), pe::Vec4(to.r, to.g, to.b, to.a), t) + 0.5f;
			return pe::Color{ (std::uint8_t)c.r, (std::uint8_t)c.g, (std::uint8_t)c.b, (std::uint8_t)c.a };
		};
		for (int i = 0; i < steps; ++i) {
			const float a = std::floor(length * i / steps), b = i + 1 == steps ? length : std::floor(length * (i + 1) / steps);
			pe::ui::canvas().rect(across ? pe::Rect{ r.x + a, r.y, b - a, r.height } : pe::Rect{ r.x, r.y + a, r.width, b - a }, blend(i));
		}
	}
	inline void gradientV(pe::Rect r, pe::Color top, pe::Color bottom) { gradient(r, top, bottom, false); }
	inline void gradientH(pe::Rect r, pe::Color left, pe::Color right) { gradient(r, left, right, true); }
}

// The canvas draws into `picture` from here to endPicture(). Don't flush() the UI
// in between: it would go back to the screen's size. They nest.
inline std::vector<pe::RenderTarget*>& openPictures() { static std::vector<pe::RenderTarget*> open; return open; }
inline void beginPicture(pe::RenderTarget& picture, pe::Color clear) {
	pe::ui::flush();
	picture.begin(clear);
	pe::ui::canvas().begin(picture.color().width(), picture.color().height());
	openPictures().push_back(&picture);
}
inline void endPicture() {
	pe::ui::flush();
	openPictures().back()->end();
	openPictures().pop_back();
}
