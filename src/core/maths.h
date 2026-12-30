#pragma once
// The pieces of vector maths that GLM leaves out or does differently.
// Matrices apply right to left: move(p) * turnY(a) turns first, then moves.
#include <pe/gfx/camera.h>
#include <pe/math/bounds.h>
#include <pe/math/color.h>
#include <pe/math/rect.h>
#include <pe/math/types.h>
#include <glm/gtc/constants.hpp>

namespace maths {
	constexpr float kPi = glm::pi<float>();
	constexpr float kDegToRad = kPi / 180.0f;
	constexpr float kRadToDeg = 180.0f / kPi;

	// Unlike glm::normalize(), a vector of no length stays that way.
	template <class V>
	V unit(V v) {
		const float length = glm::length(v);
		return length > 0.0f ? v / length : v;
	}
	template <class V>
	float distance2(V a, V b) { return glm::dot(b - a, b - a); }

	inline pe::Mat4 move(pe::Vec3 by) { return glm::translate(pe::Mat4(1.0f), by); }
	inline pe::Mat4 size(pe::Vec3 by) { return glm::scale(pe::Mat4(1.0f), by); }
	inline pe::Mat4 turnX(float a) { return glm::rotate(pe::Mat4(1.0f), a, pe::Vec3(1, 0, 0)); }
	inline pe::Mat4 turnY(float a) { return glm::rotate(pe::Mat4(1.0f), a, pe::Vec3(0, 1, 0)); }
	inline pe::Mat4 turnZ(float a) { return glm::rotate(pe::Mat4(1.0f), a, pe::Vec3(0, 0, 1)); }
	// About an axis of any length; one of no length turns nothing.
	inline pe::Mat4 turn(pe::Vec3 axis, float a) {
		return glm::length(axis) > 0.0f ? glm::rotate(pe::Mat4(1.0f), a, axis) : pe::Mat4(1.0f);
	}
	inline pe::Quat spin(pe::Vec3 axis, float a) {
		return glm::length(axis) > 0.0f ? glm::angleAxis(a, glm::normalize(axis)) : pe::Quat(1.0f, 0.0f, 0.0f, 0.0f);
	}
	inline pe::Quat euler(float pitch, float yaw, float roll) { return pe::Quat(pe::Vec3(pitch, yaw, roll)); }
	inline pe::Vec3 at(const pe::Mat4& m, pe::Vec3 p) { return pe::Vec3(m * pe::Vec4(p, 1.0f)); }

	// With only that much of the colour showing, 0 to 1.
	inline pe::Color fade(pe::Color c, float alpha) {
		c.a = (std::uint8_t)(255.0f * glm::clamp(alpha, 0.0f, 1.0f));
		return c;
	}

	struct Ray { pe::Vec3 position, direction; };   // direction of length 1
	struct Hit { bool hit = false; float distance = 0.0f; pe::Vec3 point{ 0.0f }, normal{ 0.0f }; };

	// Where a ray meets a box. From inside it, the distance is to the way out.
	inline Hit hitBox(const Ray& ray, const pe::Bounds& box) {
		float enter = -1e30f, leave = 1e30f;
		int in = 0, out = 0;   // the axes of those two faces
		for (int i = 0; i < 3; ++i) {
			const float from = ray.position[i], dir = ray.direction[i];
			if (glm::abs(dir) < 1e-8f) {
				if (from < box.min[i] || from > box.max[i]) return {};
				continue;
			}
			const float a = (box.min[i] - from) / dir, b = (box.max[i] - from) / dir;
			if (glm::min(a, b) > enter) { enter = glm::min(a, b); in = i; }
			if (glm::max(a, b) < leave) { leave = glm::max(a, b); out = i; }
		}
		if (leave < 0.0f || enter > leave) return {};
		const bool inside = enter < 0.0f;
		Hit h;
		h.hit = true;
		h.distance = inside ? leave : enter;
		h.point = ray.position + ray.direction * h.distance;
		const int axis = inside ? out : in;
		h.normal[axis] = ray.direction[axis] > 0.0f ? -1.0f : 1.0f;
		return h;
	}
}
