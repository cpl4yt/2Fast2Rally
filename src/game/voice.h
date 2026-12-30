#pragma once
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "core/audio.h"

namespace rally {
	// Co-driver voice: plays short word clips back to back, with leading and
	// trailing silence trimmed so calls sound continuous.
	class Voice {
	public:
		// dir: TTS clips; humanDir: recorded co-driver clips (preferred per word).
		void load(const std::string& dir, const std::string& humanDir = std::string());
		void unload();
		void say(const std::vector<std::string>& words, bool interrupt = false);
		void sayOne(const std::string& word, bool interrupt = false) { say({ word }, interrupt); }
		void update(float dt);
		void clear();
		bool busy() const { return current_ != 0 || !queue_.empty(); }
		void setVolume(float v) { volume_ = v; }
		void setPitch(float p) { pitch_ = p; }

		// Countdown beeps.
		void beep(bool high);

	private:
		using Clip = std::shared_ptr<const pe::AudioClip>;
		std::unordered_map<std::string, Clip> clips_;
		std::unordered_map<std::string, bool> humanClip_;
		std::deque<std::string> queue_;
		int current_ = 0;          // the word being said, a mixer id
		float gap_ = 0.0f;
		float volume_ = 1.0f;
		float pitch_ = 1.06f;
		Clip beepLow_, beepHigh_;
		int lowPlaying_ = 0, highPlaying_ = 0;
		bool loaded_ = false;
	};
}
