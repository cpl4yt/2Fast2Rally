#pragma once
#include <string>
#include <vector>
#include "game/wiring.h"

namespace rally {
	// Finding what's wrong. The game never names the broken part: there are
	// symptoms on the stage, and these tools in the workshop.

	// Note down what the engine computer can see. It only knows symptoms, and
	// it remembers them until cleared, so loose connections leave a trace.
	void logCodes(CarCondition& c, const CarSpec& spec, const Electrics& e);
	std::vector<std::string> readCodes(const CarCondition& c, const CarSpec& spec);
	std::vector<std::string> compressionTest(const CarCondition& c, const CarSpec& spec);
	std::vector<std::string> readPlugs(const CarCondition& c, const CarSpec& spec);
	std::string plugLooks(const CarCondition& c, int cylinder);

	// Electrical parts and wires: what a multimeter says ("" for anything else).
	std::string meterReading(const CarCondition& c, int part);
	// Coils, relays and the like look the same working or not.
	bool isElectronic(const PartDef& d);
	// Whether looking at the fitted part tells you anything; `why` if not.
	bool canSee(const CarCondition& c, int part, std::string* why);

	// Symptoms you can hear and see.
	float knockLevel(const CarCondition& c, int cylinders);     // 0..1
	float blueSmoke(const CarCondition& c, int cylinders);      // 0..1, burning oil
	float blackSmoke(const CarCondition& c, int cylinders);     // 0..1, unburnt fuel
}
