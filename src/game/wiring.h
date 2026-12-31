#pragma once
#include <string>
#include <vector>
#include "game/career.h"

namespace rally {
	// The car's electrics. Power runs from the battery's earth through fuses,
	// relays and wires to whatever uses it, so one bad link takes down
	// everything after it:
	//
	//   earth - main fuse - main feed -+- ignition relay -+- ECU fuse - ECU (crank sensor)
	//                                  |                  +- ignition fuse - coils
	//                                  |                  +- injector fuse - injectors
	//                                  +- pump fuse - pump relay - fuel pump
	//                                  +- lights fuse - headlights
	//                                  +- charge wire (alternator)

	// What reaches one consumer.
	struct Feed {
		float volts = 1.0f;          // 0..1, corrosion drops it
		bool open = false;           // broken, blown or missing: stays dead
		bool cut = false;            // a loose connection has let go for the moment
		bool dead() const { return open || cut; }
	};

	struct Electrics {
		Feed computer;               // the ECU's own power
		Feed ecu;                    // includes the crank sensor: no signal, no spark
		Feed pump, charge;
		Feed lights[2];
		Feed coil[kMaxCylinders], injector[kMaxCylinders];
	};

	Electrics solveWiring(const CarCondition& c, int cylinders);

	// One tick of driving: loose connections let go, shorts blow their fuses,
	// and vibration makes new faults. `shake` is 0..about 1.5.
	void stressWiring(CarCondition& c, int cylinders, float dt, float km, float shake, bool powered, std::vector<std::string>& msgs);
	// A hit (car space, +z forward) or a hard landing knocks the loom about.
	void knockWiring(CarCondition& c, int cylinders, pe::Vec3 where, float severity);
}
