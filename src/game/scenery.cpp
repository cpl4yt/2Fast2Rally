#include "game/scenery.h"
#include "core/maths.h"
#include <pe/render/modelFile.h>
#include "core/log.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace rally {
	namespace {
		struct Look {
			const char* files[kSceneryVariants];   // in res/models/nature
			pe::Color leaves;                      // its foliage is multiplied by this over 128
			PropCollision hit;
		};
		const Look& look(PropKind kind) {
			static const Look looks[] = {
				{ { "pine_a", "pine_b" }, { 112, 124, 116, 255 }, { 0.42f, 0.42f, 6.0f } },
				{ { "pine2_a", "pine2_b" }, { 132, 138, 112, 255 }, { 0.36f, 0.36f, 6.0f } },
				{ { "birch_a", "birch_b" }, { 200, 184, 120, 255 }, { 0.24f, 0.24f, 6.0f } },
				{ { "birch2_a", "birch2_b" }, { 226, 194, 116, 255 }, { 0.22f, 0.22f, 6.0f } },
				{ { "oak_a", "oak_b" }, { 158, 156, 112, 255 }, { 0.3f, 0.3f, 6.0f } },
				{ { "oak2_a", "oak2_b" }, { 184, 170, 112, 255 }, { 0.28f, 0.28f, 6.0f } },
				{ { "dead_a", "dead_b" }, { 128, 128, 128, 255 }, { 0.36f, 0.36f, 6.0f } },
				{ { "rock1", "rock1" }, { 150, 150, 120, 255 }, { 0.72f, 0.88f, 1.3f } },
				{ { "rock2", "rock2" }, { 150, 150, 120, 255 }, { 0.6f, 0.76f, 1.2f } },
				{ { "rock3", "rock3" }, { 150, 150, 120, 255 }, { 0.6f, 0.78f, 1.1f } },
				{ { "rock4", "rock4" }, { 150, 150, 120, 255 }, { 0.6f, 0.9f, 1.3f } },
				{ { "stump", "stump" }, { 150, 150, 120, 255 }, { 0.42f, 0.36f, 0.6f } },
				{ { "log", "log" }, { 150, 150, 120, 255 }, { 1.2f, 0.28f, 0.6f } },
				{ { "bush_a", "bush_b" }, { 150, 158, 112, 255 }, { 0.3f, 0.3f, 0.8f } },
			};
			static_assert(sizeof looks / sizeof looks[0] == (size_t)PropKind::Bush + 1);
			return looks[(int)kind];
		}
	}

	bool isScenery(PropKind kind) { return kind <= PropKind::Bush; }
	bool isTree(PropKind kind) { return kind <= PropKind::DeadTree; }

	int sceneryVariant(const Prop& p) { return (int)(std::fabs(p.pos.x * 1.7f + p.pos.z) * 37.0f) % kSceneryVariants; }

	pe::MeshData sceneryMesh(PropKind kind, int variant, bool snow, bool simple) {
		const Look& l = look(kind);
		const std::string file = std::string("res/models/nature/") + l.files[variant] + (snow ? "_snow" : "") + (simple ? "_far" : "") + ".glb";
		pe::ModelData data;
		pe::MeshData out;
		if (!pe::loadModelData(file, data)) { log::warn("scenery: could not load %s", file.c_str()); return out; }
		float top = 0.01f;
		for (const auto& part : data.parts) for (const pe::Vertex& v : part.mesh.vertices) top = std::max(top, v.position.y);
		for (const auto& part : data.parts) {
			const auto& surface = data.materials[part.material];
			const std::string& name = surface.name;
			const bool leaves = name == "Green" || name == "DarkGreen";
			pe::Color c = surface.color;
			if (name == "Snow") c = { 238, 242, 250, 255 };
			else if (name == "Rock") c = { 148, 145, 138, 255 };
			else if (name == "White") c = { 246, 242, 232, 255 };
			else if (name == "Wood") c = { 118, 88, 66, 255 };
			else if (name == "LightWood") c = { 206, 170, 124, 255 };
			const uint32_t first = (uint32_t)out.vertices.size();
			for (pe::Vertex v : part.mesh.vertices) {
				// Less light gets down to the lower branches.
				const float up = v.position.y / top, k = leaves && isTree(kind) ? 0.72f + 0.42f * up : 1.0f;
				const auto by = [k](unsigned char a, unsigned char b) { return (unsigned char)std::clamp(a * (b / 128.0f) * k, 0.0f, 255.0f); };
				v.color = leaves ? pe::Color{ by(c.r, l.leaves.r), by(c.g, l.leaves.g), by(c.b, l.leaves.b), 255 } : pe::Color{ c.r, c.g, c.b, 255 };
				if (name == "Snow") v.uv = { 0.0f, 0.0f };   // smooth: foliage.png is white in its corner
				// The shader takes these from bark.png and stone.png: a whole number of
				// repeats along u changes nothing else.
				else if (name == "Wood" || name == "White" || name == "LightWood") v.uv.x += 2048.0f;
				else if (name == "Rock") v.uv.x += 4096.0f;
				out.vertices.push_back(v);
			}
			for (uint32_t i : part.mesh.indices) out.indices.push_back(first + i);
		}
		return out;
	}

	PropCollision sceneryCollision(PropKind kind) { return look(kind).hit; }

	void appendMesh(pe::MeshData& to, const pe::MeshData& mesh, const pe::Mat4& place, pe::Color tint) {
		const uint32_t first = (uint32_t)to.vertices.size();
		const glm::mat3 turn(place);
		for (pe::Vertex v : mesh.vertices) {
			v.position = maths::at(place, v.position);
			v.normal = maths::unit(turn * v.normal);
			v.color = { (unsigned char)(v.color.r * tint.r / 255), (unsigned char)(v.color.g * tint.g / 255), (unsigned char)(v.color.b * tint.b / 255), 255 };
			to.vertices.push_back(v);
		}
		for (uint32_t i : mesh.indices) to.indices.push_back(first + i);
	}
}
