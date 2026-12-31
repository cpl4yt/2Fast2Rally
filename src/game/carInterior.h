#pragma once
#include "game/carSpec.h"
#include "game/meshBuilder.h"
#include "game/surfaces.h"

namespace rally {
	// Where things go in one car's cabin (car space: +x driver's side, +z ahead).
	struct CabinFit {
		float W;                              // half width of the body
		float belt, roofY, floorY, seatTop;
		float eyeY, eyeZ;                     // the driver's
		float cabFront, cabBack;
		float frontSlope, rearSlope, roofInset;
		float dashTop, dashBack, dashFront;
		pe::Vec3 hub, cluster;                // steering wheel and gauges
	};

	// A rally cockpit after the real car each body stands for.
	struct CabinMeshes {
		MeshBuilder solid, lit;               // lit: tripmeter digits, shift lights
		MeshBuilder steer;                    // origin at the hub, in the x-y plane
		MeshBuilder gearLever, handbrake;     // in car space, turned about the pivots
		pe::Vec3 gearPivot{}, handbrakePivot{};
		pe::Vec3 gearKnob{}, handGrip{};      // from the pivots: where the hand goes
		float wheelRadius = 0.15f;
		PickTex pick;                         // materials of all of the above
	};

	// `crew` gets the harnesses, worn over the suits.
	void buildCabin(const CarSpec& spec, const CabinFit& fit, CabinMeshes& out, MeshBuilder& crew);
}
