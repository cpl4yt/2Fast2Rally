#include "game/damage.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace rally {
	namespace {
		struct ZoneShape {
			pe::Vec3 at;      // in half extents (x, z); y in metres above the middle
			pe::Vec3 push;    // which way the metal goes
			float depth;      // m at full crush
			float radius;     // m
		};
		const ZoneShape kZones[dent::Count] = {
			{ {  1, 0,  1 }, { -0.35f, -0.08f, -0.93f }, 0.46f, 1.15f },
			{ {  0, 0,  1 }, {  0.0f,  -0.10f, -0.99f }, 0.42f, 1.15f },
			{ { -1, 0,  1 }, {  0.35f, -0.08f, -0.93f }, 0.46f, 1.15f },
			{ {  1, 0,  0 }, { -1.0f,   0.0f,   0.0f  }, 0.22f, 1.25f },
			{ { -1, 0,  0 }, {  1.0f,   0.0f,   0.0f  }, 0.22f, 1.25f },
			{ {  1, 0, -1 }, { -0.35f, -0.08f,  0.93f }, 0.40f, 1.10f },
			{ {  0, 0, -1 }, {  0.0f,  -0.10f,  0.99f }, 0.36f, 1.15f },
			{ { -1, 0, -1 }, {  0.35f, -0.08f,  0.93f }, 0.40f, 1.10f },
			{ {  0, 0.85f, -0.15f }, { 0.12f, -0.99f, 0.0f }, 0.20f, 1.20f },
		};

		pe::Vec3 centre(const ZoneShape& s, pe::Vec3 half) { return { s.at.x * half.x, s.at.y, s.at.z * half.z }; }

		// Smooth and repeatable, -1..1: vertices in the same place move the same way.
		float crumple(pe::Vec3 p, float seed) {
			return std::sin(p.x * 11.3f + p.y * 7.1f + seed) * std::sin(p.z * 9.7f - p.y * 13.9f + seed * 2.3f) * 0.65f
				+ std::sin(p.x * 23.0f - p.z * 19.0f + p.y * 29.0f + seed * 4.1f) * 0.35f;
		}
	}

	void CarDents::add(int z, float amount) {
		zone[z] = (uint8_t)std::clamp(zone[z] + (int)std::lround(amount * 255.0f), 0, 255);
	}
	void CarDents::atLeast(int z, float amount) {
		zone[z] = std::max(zone[z], (uint8_t)std::clamp((int)std::lround(amount * 255.0f), 0, 255));
	}
	bool CarDents::any() const {
		return std::any_of(std::begin(zone), std::end(zone), [](uint8_t v) { return v != 0; });
	}
	float CarDents::worst() const { return *std::max_element(std::begin(zone), std::end(zone)) / 255.0f; }
	float CarDents::front() const {
		return std::min(1.0f, at(dent::Front) + 0.5f * (at(dent::FrontLeft) + at(dent::FrontRight)));
	}

	void CarDents::hit(pe::Vec3 point, float amount, pe::Vec3 half) {
		float weight[dent::Roof]{}, most = 0.0f;
		for (int i = 0; i < dent::Roof; ++i) {
			const pe::Vec3 c = centre(kZones[i], half);
			weight[i] = std::max(0.0f, 1.0f - std::hypot(point.x - c.x, point.z - c.z) / 1.4f);
			most = std::max(most, weight[i]);
		}
		if (most <= 0.0f) return;
		// The nearest zone takes it all, its neighbours some.
		for (int i = 0; i < dent::Roof; ++i) add(i, amount * (weight[i] / most) * (weight[i] / most));
	}

	pe::Vec3 impactPoint(pe::Vec3 dv, float dSpinY, pe::Vec3 half) {
		const float fx = dv.x, fz = dv.z, f2 = fx * fx + fz * fz;
		if (f2 < 1e-6f) return { 0.0f, 0.0f, half.z };
		const float len = std::sqrt(f2), dx = fx / len, dz = fz / len;
		// Torque about the middle says how far the line of the blow passes from it:
		// rz * fx - rx * fz = spin * inertia / mass.
		const float arm = dSpinY * (half.x * half.x + half.z * half.z) / 3.0f / len;
		// The nearest point of that line to the middle, then back against the blow to the outline.
		const pe::Vec3 p{ -arm * dz, 0.0f, arm * dx };
		float t = 1e9f;
		if (std::fabs(dx) > 1e-4f) t = std::min(t, ((dx > 0 ? -half.x : half.x) - p.x) / -dx);
		if (std::fabs(dz) > 1e-4f) t = std::min(t, ((dz > 0 ? -half.z : half.z) - p.z) / -dz);
		if (t > 1e8f) t = 0.0f;
		return { std::clamp(p.x - dx * t, -half.x, half.x), 0.0f, std::clamp(p.z - dz * t, -half.z, half.z) };
	}

	pe::Vec3 dentedPoint(pe::Vec3 p, const CarDents& dents, pe::Vec3 half) {
		pe::Vec3 move{ 0.0f };
		for (int i = 0; i < dent::Count; ++i) {
			if (!dents.zone[i]) continue;
			const ZoneShape& s = kZones[i];
			const pe::Vec3 d = p - centre(s, half);
			// Crush reaches up and down the panel further than along it.
			const float ky = i == dent::Roof ? 1.0f : 0.7f;
			const float r2 = (d.x * d.x + d.y * d.y * ky * ky + d.z * d.z) / (s.radius * s.radius);
			if (r2 >= 1.0f) continue;
			const float w = (1.0f - r2) * (1.0f - r2), deep = dents.at(i) * s.depth * w;
			const float n = crumple(p, i * 1.7f);
			move += s.push * (deep * (1.0f + 0.5f * n));
			move.y += deep * 0.3f * crumple(p, i * 3.1f + 5.0f);
		}
		return p + move;
	}

	void subdivide(pe::MeshData& mesh, const pe::Mat4& toCar, float maxEdge) {
		std::unordered_map<uint64_t, uint32_t> middles;
		const auto isLong = [&](uint32_t a, uint32_t b) {
			const pe::Vec3 d = pe::Vec3(toCar * pe::Vec4(mesh.vertices[a].position - mesh.vertices[b].position, 0.0f));
			return glm::dot(d, d) > maxEdge * maxEdge;
		};
		const auto middle = [&](uint32_t a, uint32_t b) {
			const uint64_t key = ((uint64_t)std::min(a, b) << 32) | std::max(a, b);
			auto it = middles.find(key);
			if (it != middles.end()) return it->second;
			const pe::Vertex va = mesh.vertices[a], vb = mesh.vertices[b];
			pe::Vertex v;
			v.position = (va.position + vb.position) * 0.5f;
			const pe::Vec3 n = va.normal + vb.normal;
			v.normal = glm::dot(n, n) > 1e-8f ? glm::normalize(n) : va.normal;
			v.uv = (va.uv + vb.uv) * 0.5f;
			v.color = { (uint8_t)((va.color.r + vb.color.r) / 2), (uint8_t)((va.color.g + vb.color.g) / 2),
				(uint8_t)((va.color.b + vb.color.b) / 2), (uint8_t)((va.color.a + vb.color.a) / 2) };
			const uint32_t i = (uint32_t)mesh.vertices.size();
			mesh.vertices.push_back(v);
			middles.emplace(key, i);
			return i;
		};

		std::vector<uint32_t> done, todo = std::move(mesh.indices);
		done.reserve(todo.size());
		while (!todo.empty()) {
			const uint32_t c = todo.back(); todo.pop_back();
			const uint32_t b = todo.back(); todo.pop_back();
			const uint32_t a = todo.back(); todo.pop_back();
			const uint32_t t[3] = { a, b, c };
			const bool cut[3] = { isLong(a, b), isLong(b, c), isLong(c, a) };
			const int cuts = cut[0] + cut[1] + cut[2];
			const auto put = [&](uint32_t x, uint32_t y, uint32_t z) { todo.insert(todo.end(), { x, y, z }); };
			if (cuts == 0) done.insert(done.end(), { a, b, c });
			else if (cuts == 3) {
				const uint32_t ab = middle(a, b), bc = middle(b, c), ca = middle(c, a);
				put(a, ab, ca); put(ab, b, bc); put(ca, bc, c); put(ab, bc, ca);
			}
			else if (cuts == 1) {
				const int e = cut[0] ? 0 : cut[1] ? 1 : 2;
				const uint32_t p = t[e], q = t[(e + 1) % 3], r = t[(e + 2) % 3], m = middle(p, q);
				put(p, m, r); put(m, q, r);
			}
			else {
				// Two long edges, p-q and q-r; r-p stays whole.
				const int e = !cut[2] ? 0 : !cut[0] ? 1 : 2;
				const uint32_t p = t[e], q = t[(e + 1) % 3], r = t[(e + 2) % 3], pq = middle(p, q), qr = middle(q, r);
				put(pq, q, qr); put(p, pq, qr); put(p, qr, r);
			}
		}
		mesh.indices = std::move(done);
	}

	void deform(const pe::MeshData& rest, pe::MeshData& out, const CarDents& dents, const pe::Mat4& toCar, pe::Vec3 half) {
		out = rest;
		if (!dents.any()) return;
		const pe::Mat4 back = glm::inverse(toCar);
		bool moved = false;
		for (size_t i = 0; i < out.vertices.size(); ++i) {
			pe::Vertex& v = out.vertices[i];
			const pe::Vec3 p = pe::Vec3(toCar * pe::Vec4(v.position, 1.0f));
			const pe::Vec3 q = dentedPoint(p, dents, half);
			const pe::Vec3 d = q - p;
			const float far2 = glm::dot(d, d);
			if (far2 < 1e-6f) continue;
			moved = true;
			v.position = pe::Vec3(back * pe::Vec4(q, 1.0f));
			// Scraped paint: patchy, darker the further in.
			const float scuff = std::min(1.0f, std::sqrt(far2) / 0.16f) * (0.55f + 0.45f * crumple(p * 1.7f, 9.0f));
			const float k = 1.0f - 0.55f * std::clamp(scuff, 0.0f, 1.0f);
			v.color.r = (uint8_t)(v.color.r * k);
			v.color.g = (uint8_t)(v.color.g * k);
			v.color.b = (uint8_t)(v.color.b * k);
		}
		if (!moved) return;
		// Tip each normal by as much as its faces turned: flat stays flat, smooth stays smooth.
		std::vector<pe::Vec3> turn(out.vertices.size(), pe::Vec3{ 0.0f });
		std::vector<uint16_t> faces(out.vertices.size(), 0);
		const auto unit = [](pe::Vec3 n) { const float l = glm::length(n); return l > 1e-12f ? n / l : pe::Vec3{ 0.0f }; };
		for (size_t i = 0; i + 2 < out.indices.size(); i += 3) {
			const uint32_t a = out.indices[i], b = out.indices[i + 1], c = out.indices[i + 2];
			const pe::Vec3 before = unit(glm::cross(rest.vertices[b].position - rest.vertices[a].position, rest.vertices[c].position - rest.vertices[a].position));
			const pe::Vec3 after = unit(glm::cross(out.vertices[b].position - out.vertices[a].position, out.vertices[c].position - out.vertices[a].position));
			for (uint32_t k : { a, b, c }) { turn[k] += after - before; ++faces[k]; }
		}
		for (size_t i = 0; i < out.vertices.size(); ++i) {
			if (!faces[i]) continue;
			const pe::Vec3 n = out.vertices[i].normal + turn[i] / (float)faces[i];
			if (glm::dot(n, n) > 1e-8f) out.vertices[i].normal = glm::normalize(n);
		}
	}
}
