#pragma once
#include <pe/math/types.h>
#include <pe/gfx/mesh.h>
#include <cstdint>

namespace rally {
	// How far in each part of the bodywork is pushed. Small enough to send in every
	// network snapshot; the shape of the dents follows from it, the same everywhere.
	// Car space throughout: +x left, +y up, +z forward, origin mid-chassis.
	namespace dent {
		enum Zone { FrontLeft, Front, FrontRight, Left, Right, RearLeft, Rear, RearRight, Roof, Count };
	}

	struct CarDents {
		uint8_t zone[dent::Count]{};   // 0 straight .. 255 crushed flat

		float at(int z) const { return zone[z] / 255.0f; }
		void add(int z, float amount);        // amount 0..1
		void atLeast(int z, float amount);
		bool any() const;
		float worst() const;
		float front() const;                  // 0..1, how stove-in the nose is
		bool operator==(const CarDents&) const = default;

		// A hit at `point` on the car's outline that knocked `amount` (0..1) out of it.
		void hit(pe::Vec3 point, float amount, pe::Vec3 halfExtents);
	};

	// Where the car was struck, from the change in velocity and spin the hit caused
	// (both in car space): the point on the outline that the blow's line runs through.
	pe::Vec3 impactPoint(pe::Vec3 dv, float dSpinY, pe::Vec3 halfExtents);

	// Cuts triangles until no edge is longer than maxEdge (measured after `toCar`),
	// so there are vertices to push about. Shared edges are cut alike: no cracks.
	void subdivide(pe::MeshData& mesh, const pe::Mat4& toCar, float maxEdge);

	// `out` is `rest` with the dents in it: pushed in, crumpled and scraped. `toCar`
	// takes the mesh's space to the car's.
	void deform(const pe::MeshData& rest, pe::MeshData& out, const CarDents& dents, const pe::Mat4& toCar, pe::Vec3 halfExtents);

	// Where one car-space point ends up.
	pe::Vec3 dentedPoint(pe::Vec3 p, const CarDents& dents, pe::Vec3 halfExtents);
}
