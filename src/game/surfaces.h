#pragma once
#include "game/damage.h"
#include <vector>
// What things that only have a colour are made of: a tiling texture per
// material (res/textures/<name>.png), and meshes split up by material.
#include <pe/gfx/model.h>
#include <pe/gfx/renderer3d.h>
#include <array>
#include <functional>

namespace rally {
	enum class Tex { Paint, Glass, Plastic, Tread, Metal, Fabric, Concrete, Wood, RoadPaint, Water,
		HillsForest, HillsRock, Cardboard, Lens, Face, TyreMark, Clouds, Foliage, Count };

	class SurfaceTextures {
	public:
		void load();
		void destroy();
		const pe::Texture& operator[](Tex t) const { return textures_[(int)t]; }
	private:
		std::array<pe::Texture, (int)Tex::Count> textures_;
	};

	// The material of a triangle, from its colour, middle and normal.
	using PickTex = std::function<Tex(pe::Color, pe::Vec3 middle, pe::Vec3 normal)>;

	// A coloured mesh drawn with each part's material over its colour.
	class TexturedMesh {
	public:
		// Lays the textures on from the sides, at their real size: one unit in
		// `mesh` is `scale` metres. Tread goes round the x axis instead.
		void build(const pe::MeshData& mesh, const PickTex& pick, float scale = 1.0f, bool dentable = false);
		// Reshapes a dentable one (built in car space) to the car's damage.
		void dent(const CarDents& dents, pe::Vec3 halfExtents);
		void destroy();
		// `material` gives everything but the texture. `all` puts one texture on every part.
		void draw(const SurfaceTextures& textures, const pe::Mat4& m, pe::Material material, const Tex* all = nullptr) const;
		explicit operator bool() const;
	private:
		std::array<pe::Mesh, (int)Tex::Count> parts_;
		std::vector<pe::MeshData> rest_;   // as built, one per texture; empty unless dentable
	};

	// The model as one mesh, its colours read from its palette picture (or from
	// `palette`, if the file doesn't hold it) into the vertices.
	pe::MeshData bakePalette(const pe::ModelData& model, const pe::Image* palette = nullptr);

	// Texture coordinates for shapes from MeshBuilder with no material of their own:
	// lengths along each face, longest side first (so along a plank), in tiles of `tile` metres.
	void uvsAlongFaces(pe::MeshData& mesh, float tile);
}
