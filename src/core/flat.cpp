#include "core/flat.h"
#include "core/app.h"
#include <pe/gfx/debugDraw.h>

namespace rally::flat {
	namespace {
		pe::MeshBuilder triangles;
		pe::Mesh mesh;
		pe::Shader shader;
		pe::DebugDraw lines;
	}

	bool init() {
		return lines.init() && pe::Renderer3D::loadShader(shader, "vec4 surface() { return texture(albedo, vUv) * vColor; }\n");
	}

	void shutdown() {
		triangles.clear();
		mesh.destroy();
		shader.destroy();
		lines.shutdown();
	}

	pe::MeshBuilder& batch() { return triangles; }

	void quad(pe::Vec3 a, pe::Vec3 b, pe::Vec3 c, pe::Vec3 d, pe::Color ad, pe::Color bc) {
		pe::MeshData& m = triangles.data;
		const auto first = (std::uint32_t)m.vertices.size();
		const pe::Vec3 up(0, 1, 0);   // unlit: which way it faces doesn't matter
		m.vertices.push_back({ a, up, { 0, 1 }, ad });
		m.vertices.push_back({ b, up, { 1, 1 }, bc });
		m.vertices.push_back({ c, up, { 1, 0 }, bc });
		m.vertices.push_back({ d, up, { 0, 0 }, ad });
		for (std::uint32_t i : { 0u, 1u, 2u, 0u, 2u, 3u }) m.indices.push_back(first + i);
	}
	void quad(pe::Vec3 a, pe::Vec3 b, pe::Vec3 c, pe::Vec3 d, pe::Color color) { quad(a, b, c, d, color, color); }

	void cube(pe::Vec3 p, float size, pe::Color color) {
		const float h = size * 0.5f;
		const auto at = [&](float x, float y, float z) { return p + pe::Vec3(x, y, z) * h; };
		for (float s : { -1.0f, 1.0f }) {
			quad(at(s, -1, -1), at(s, -1, 1), at(s, 1, 1), at(s, 1, -1), color);
			quad(at(-1, s, -1), at(1, s, -1), at(1, s, 1), at(-1, s, 1), color);
			quad(at(-1, -1, s), at(1, -1, s), at(1, 1, s), at(-1, 1, s), color);
		}
	}

	void draw(const pe::Texture* texture, bool additive, bool depthWrite) {
		if (triangles.empty()) return;
		mesh.stream(triangles.data);
		triangles.data.vertices.clear();   // keeps the memory for the next frame
		triangles.data.indices.clear();
		pe::Material m;
		m.texture = texture;
		m.shader = &shader;
		m.doubleSided = true;
		m.additive = additive;
		m.depthWrite = depthWrite;
		renderer().draw(mesh, pe::Mat4(1.0f), m);
	}

	void line(pe::Vec3 a, pe::Vec3 b, pe::Color c) { lines.line(a, b, c); }
	void wireBox(pe::Vec3 center, pe::Vec3 size, pe::Color c) { lines.box(maths::move(center), size, c); }

	void drawLines() { lines.flush(renderer().viewProjection()); }
}
