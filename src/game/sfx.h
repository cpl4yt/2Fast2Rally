#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "core/audio.h"

namespace rally {
	// Recorded sounds played from the game thread: menu blips, stage cues,
	// ambience loops and the music playlist. Every slot is optional - a
	// missing file just means silence (or the built-in fallback). See ASSETS.md.
	class Sfx {
	public:
		void load(const std::string& root);   // e.g. "res/audio"
		void unload();

		// One-shots from ui/ and cues/: "click", "move", "back", "beep", "go",
		// "split", "finish", "penalty", "cheer"... Variants: name_1, name_2, ...
		bool has(const std::string& name) const;
		void play(const std::string& name, float volume = 1.0f, float pitchVar = 0.0f);

		// Ambience loop by name ("day", "night", "snow", "rain"), "" for none.
		// Crossfades between loops.
		void setAmbience(const std::string& name, float volume);
		bool hasLoop(const std::string& name) const { return loops_.count(name) > 0; }
		void setCrowd(float volume);          // crowd loop level, 0 = off

		// Music playlist (every track in music/, played in turn).
		void setMusicVolume(float v) { musicVolume_ = v; }
		void update(float dt);

	private:
		// `playing` is a mixer id, 0 = stopped.
		struct Sound { std::shared_ptr<const pe::AudioClip> clip; int playing = 0; };
		struct Loop { pe::AudioFile file; float vol = 0.0f; int playing = 0; };
		std::map<std::string, std::vector<Sound>> sounds_;
		std::map<std::string, Loop> loops_;    // ambience/*, incl. "crowd"
		std::string ambName_;
		float ambVolume_ = 0.0f, crowdVolume_ = 0.0f;
		std::vector<pe::AudioFile> tracks_;
		int track_ = 0;
		int musicPlaying_ = 0;
		float musicVolume_ = 0.0f;
		bool loaded_ = false;
	};
}
