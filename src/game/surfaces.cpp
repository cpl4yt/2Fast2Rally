#include "game/surfaces.h"
#include "core/app.h"
#include "core/log.h"
#include <algorithm>
#include <cmath>

namespace rally {
	namespace {
		struct Info { const char* name; float tile; };   // metres one repeat covers
		const Info kInfo[(int)Tex::Count] = {
			{ "paint", 1.3f }, { "glass", 1.1f }, { "plastic", 0.3f }, { "tread", 0.3f }, { "metal", 1.2f }, { "fabric", 0.27f },
			{ "concrete", 2.7f }, { "wood", 1.5f }, { "road_paint", 1.0f }, { "water", 7.0f }, { "hills_forest", 260.0f }, { "hills_rock", 700.0f },
			{ "cardboard", 0.4f }, { "lens", 0.2f }, { "face", 1.0f }, { "tyre_mark", 0.4f }, { "clouds", 2600.0f }, { "foliage", 1.6f },
		};
	}

	void SurfaceTextures::load() {
		for (int i = 0; i < (int)Tex::Count; ++i) {
			const std::string path = std::string("res/textures/") + kInfo[i].name + ".png";
			// Without its texture a surface is its plain colour.
			if (!loadTexture(textures_[i], path, true)) log::warn("world: could not load %s", path.c_str());
		}
	}

	void SurfaceTextures::destroy() { for (pe::Texture& t : textures_) t.destroy(); }

	void TexturedMesh::build(const pe::MeshData& mesh, const PickTex& pick, float scale, bool dentable) {
		destroy();
		std::array<pe::MeshData, (int)Tex::Count> out;
		for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
			pe::Vertex v[3] = { mesh.vertices[mesh.indices[i]], mesh.vertices[mesh.indices[i + 1]], mesh.vertices[mesh.indices[i + 2]] };
			const pe::Vec3 face = glm::cross(v[1].position - v[0].position, v[2].position - v[0].position);
			const float area = glm::length(face);
			if (area < 1e-12f) continue;
			const pe::Vec3 n = face / area, middle = (v[0].position + v[1].position + v[2].position) / 3.0f;
			const Tex tex = pick(v[0].color, middle, n);
			const float k = scale / kInfo[(int)tex].tile;
			const pe::Vec3 side = glm::abs(n);
			const float round = std::atan2(middle.y, middle.z), radius = std::hypot(middle.y, middle.z);
			// A whole number of repeats, so they meet where the tyre closes.
			const float repeats = std::max(1.0f, std::round(2 * maths::kPi * radius * k));
			for (pe::Vertex& p : v) {
				const pe::Vec3 q = p.position * k;
				if (tex == Tex::Tread) {
					const float turn = std::remainder(std::atan2(p.position.y, p.position.z) - round, 2 * maths::kPi) + round;
					p.uv = { turn / (2 * maths::kPi) * repeats, q.x };
				}
				else if (side.x > side.y && side.x > side.z) p.uv = { q.z, -q.y };
				else if (side.y > side.z) p.uv = { q.x, q.z };
				else p.uv = { q.x, -q.y };
				pe::MeshData& o = out[(int)tex];
				o.indices.push_back((std::uint32_t)o.vertices.size());
				o.vertices.push_back(p);
			}
		}
		if (dentable) rest_.resize((int)Tex::Count);
		for (int i = 0; i < (int)Tex::Count; ++i) {
			if (out[i].vertices.empty()) continue;
			if (dentable) subdivide(out[i], pe::Mat4(1.0f), 0.22f);
			parts_[i].upload(out[i]);
			if (dentable) rest_[i] = std::move(out[i]);
		}
	}

	void TexturedMesh::destroy() { for (pe::Mesh& m : parts_) m.destroy(); rest_.clear(); }

	void TexturedMesh::dent(const CarDents& dents, pe::Vec3 halfExtents) {
		pe::MeshData bent;
		for (size_t i = 0; i < rest_.size(); ++i) {
			if (rest_[i].vertices.empty()) continue;
			deform(rest_[i], bent, dents, pe::Mat4(1.0f), halfExtents);
			parts_[i].stream(bent);
		}
	}

	void TexturedMesh::draw(const SurfaceTextures& textures, const pe::Mat4& m, pe::Material material, const Tex* all) const {
		for (int i = 0; i < (int)Tex::Count; ++i) {
			if (!parts_[i]) continue;
			material.texture = &textures[all ? *all : (Tex)i];
			renderer().draw(parts_[i], m, material);
		}
	}

	TexturedMesh::operator bool() const {
		return std::any_of(parts_.begin(), parts_.end(), [](const pe::Mesh& m) { return (bool)m; });
	}

	pe::MeshData bakePalette(const pe::ModelData& model, const pe::Image* palette) {
		pe::MeshData out;
		for (const pe::ModelData::Part& part : model.parts) {
			const pe::Image* img = palette;
			if (!img && part.material < (int)model.materials.size()) {
				const int picture = model.materials[part.material].picture;
				if (picture >= 0) img = &model.pictures[picture].image;
			}
			const auto first = (std::uint32_t)out.vertices.size();
			for (pe::Vertex v : part.mesh.vertices) {
				if (img && !img->empty()) {
					const auto at = [](float t, int size) { return std::clamp((int)((t - std::floor(t)) * size), 0, size - 1); };
					const std::uint8_t* c = &img->pixels[((size_t)at(v.uv.y, img->height) * img->width + at(v.uv.x, img->width)) * 4];
					v.color = { c[0], c[1], c[2], 255 };
				}
				out.vertices.push_back(v);
			}
			for (std::uint32_t i : part.mesh.indices) out.indices.push_back(first + i);
		}
		return out;
	}

	void uvsAlongFaces(pe::MeshData& mesh, float tile) {
		for (size_t i = 0; i + 2 < mesh.vertices.size(); i += 3) {
			pe::Vertex* v = &mesh.vertices[i];
			const pe::Vec3 e1 = v[1].position - v[0].position, e2 = v[2].position - v[0].position;
			const pe::Vec2 t1 = v[1].uv - v[0].uv, t2 = v[2].uv - v[0].uv;
			const float det = t1.x * t2.y - t2.x * t1.y;
			if (std::fabs(det) < 1e-8f) continue;
			// The face's own sides, from the 0..1 coordinates MeshBuilder gave it.
			pe::Vec3 u = (e1 * t2.y - e2 * t1.y) / det, w = (e2 * t1.x - e1 * t2.x) / det;
			if (glm::length(u) < glm::length(w)) std::swap(u, w);
			u = maths::unit(u); w = maths::unit(w);
			for (int k = 0; k < 3; ++k) v[k].uv = pe::Vec2(glm::dot(v[k].position, u), glm::dot(v[k].position, w)) / tile;
		}
	}
}
