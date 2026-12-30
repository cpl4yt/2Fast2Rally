#pragma once
// Unlit triangles and lines that are new every frame: tyre marks, particles,
// weather and the garage's markers.
#include <pe/gfx/texture.h>
#include <pe/render/meshBuilder.h>

namespace rally::flat {
	bool init();      // once there is a window
	void shutdown();  // while it is still open

	// Queue shapes, then draw() them all. Both sides show.
	pe::MeshBuilder& batch();   // for anything not below
	// a and d share the first colour, b and c the second.
	void quad(pe::Vec3 a, pe::Vec3 b, pe::Vec3 c, pe::Vec3 d, pe::Color ad, pe::Color bc);
	void quad(pe::Vec3 a, pe::Vec3 b, pe::Vec3 c, pe::Vec3 d, pe::Color color);
	void cube(pe::Vec3 center, float size, pe::Color color);
	void draw(const pe::Texture* texture = nullptr, bool additive = false, bool depthWrite = true);

	// One pixel wide. They wait for drawLines().
	void line(pe::Vec3 a, pe::Vec3 b, pe::Color c);
	void wireBox(pe::Vec3 center, pe::Vec3 size, pe::Color c);
	void drawLines();
}
