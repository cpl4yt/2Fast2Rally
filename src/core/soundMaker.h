#pragma once
#include <string>
#include <vector>

namespace rally::synth {
	// Sounds built from physical ingredients (bursts of noise, ringing modes,
	// grains) for everything that has no recording. A recording with the same
	// name in res/audio/sfx/ always wins.
	struct MadeSound {
		std::string name;
		bool loop = false;
		std::vector<std::vector<float>> takes;   // mono, 44.1 kHz; one-shots have several
	};
	std::vector<MadeSound> makeSounds();
}
