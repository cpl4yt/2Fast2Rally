#pragma once
// What the car synth, the sound effects and the co-driver share: they all play
// their own sources on the engine's mixer.
#include <pe/audio/audioFile.h>
#include <pe/audio/audioManager.h>
#include <string>
#include <vector>

namespace rally::audio {
	inline bool ready() { return pe::AudioManager::deviceReady(); }
	inline pe::Mixer& mixer() { return pe::AudioManager::mixer(); }
	void setMaster(float volume);   // 0..1, over everything
	void mute();                    // for good, whatever setMaster() says

	// A whole recording as mono samples at `rate`. False if it can't be read.
	bool loadMono(const std::string& path, int rate, std::vector<float>& out);
	bool saveWav(const std::string& path, const std::vector<float>& mono, int rate);
}
