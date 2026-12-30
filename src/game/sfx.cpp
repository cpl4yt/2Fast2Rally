#include "game/sfx.h"
#include "core/app.h"
#include "core/log.h"
#include <algorithm>
#include <filesystem>

namespace rally {
	namespace {
		bool isAudio(const std::filesystem::path& p) {
			std::string ext = p.extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
			return ext == ".wav" || ext == ".ogg" || ext == ".mp3";
		}
		std::string lower(std::string s) {
			std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
			return s;
		}
		// "click_2" -> "click"
		std::string baseName(std::string stem) {
			size_t us = stem.find_last_of('_');
			if (us != std::string::npos && us + 1 < stem.size() && std::all_of(stem.begin() + us + 1, stem.end(), ::isdigit)) stem.resize(us);
			return stem;
		}
		std::vector<std::filesystem::path> listAudio(const std::string& dir) {
			std::vector<std::filesystem::path> out;
			std::error_code ec;
			if (!std::filesystem::is_directory(dir, ec)) return out;
			for (auto& e : std::filesystem::directory_iterator(dir, ec)) if (isAudio(e.path())) out.push_back(e.path());
			std::sort(out.begin(), out.end());
			return out;
		}
	}

	void Sfx::load(const std::string& root) {
		if (loaded_ || !audio::ready()) return;
		int n = 0;
		for (const char* sub : { "/ui", "/cues", "/garage" })
			for (auto& p : listAudio(root + sub)) {
				pe::AudioFile file;
				if (!file.load(p.string())) { log::warn("sfx: could not load %s", p.string().c_str()); continue; }
				sounds_[baseName(lower(p.stem().string()))].push_back({ file.decode() });
				++n;
			}
		for (auto& p : listAudio(root + "/ambience")) {
			pe::AudioFile file;
			if (!file.load(p.string())) { log::warn("sfx: could not load %s", p.string().c_str()); continue; }
			loops_[lower(p.stem().string())].file = std::move(file);
			++n;
		}
		for (auto& p : listAudio(root + "/music")) {
			pe::AudioFile file;
			if (!file.load(p.string())) { log::warn("sfx: could not load %s", p.string().c_str()); continue; }
			tracks_.push_back(std::move(file));
		}
		log::info("sfx: %d sounds/loops, %d music tracks", n, (int)tracks_.size());
		loaded_ = true;
	}

	void Sfx::unload() {
		if (!loaded_) return;
		pe::Mixer& mixer = audio::mixer();
		for (auto& kv : sounds_) for (Sound& s : kv.second) mixer.stop(s.playing);
		for (auto& kv : loops_) mixer.stop(kv.second.playing);
		mixer.stop(musicPlaying_);
		sounds_.clear(); loops_.clear(); tracks_.clear();
		musicPlaying_ = 0;
		loaded_ = false;
	}

	bool Sfx::has(const std::string& name) const {
		auto it = sounds_.find(name);
		return it != sounds_.end() && !it->second.empty();
	}

	void Sfx::play(const std::string& name, float volume, float pitchVar) {
		auto it = sounds_.find(name);
		if (it == sounds_.end() || it->second.empty()) return;
		Sound& s = it->second[(size_t)randomInt(0, (int)it->second.size() - 1)];
		audio::mixer().stop(s.playing);   // the same recording starts over rather than doubling up
		s.playing = audio::mixer().play(pe::playClip(s.clip), volume, 0.0f, 1.0f + pitchVar * (randomInt(-100, 100) / 100.0f));
	}

	void Sfx::setAmbience(const std::string& name, float volume) { ambName_ = name; ambVolume_ = volume; }
	void Sfx::setCrowd(float volume) { crowdVolume_ = volume; }

	void Sfx::update(float dt) {
		if (!loaded_) return;
		pe::Mixer& mixer = audio::mixer();
		for (auto& kv : loops_) {
			Loop& l = kv.second;
			float target = kv.first == "crowd" ? crowdVolume_ : (kv.first == ambName_ ? ambVolume_ : 0.0f);
			float step = dt * 0.8f;   // ~1.2 s crossfades
			l.vol = l.vol < target ? std::min(target, l.vol + step) : std::max(target, l.vol - step);
			if (l.vol > 0.001f) {
				if (!l.playing) l.playing = mixer.play(l.file.open(), l.vol, 0.0f, 1.0f, true);
				mixer.setGain(l.playing, l.vol);
			}
			else if (l.playing) { mixer.stop(l.playing); l.playing = 0; }
		}
		if (!tracks_.empty()) {
			// Keeps playing at volume 0 (in a stage) so it resumes where it was.
			// With one track it simply loops; with several they play in turn.
			if (musicPlaying_ && !mixer.alive(musicPlaying_)) {
				track_ = (track_ + 1) % (int)tracks_.size();
				musicPlaying_ = 0;
			}
			if (!musicPlaying_) musicPlaying_ = mixer.play(tracks_[(size_t)track_].open(), musicVolume_, 0.0f, 1.0f, tracks_.size() == 1);
			mixer.setGain(musicPlaying_, musicVolume_);
		}
	}
}
