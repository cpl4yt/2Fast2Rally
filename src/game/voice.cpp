#include "game/voice.h"
#include "game/paceNotes.h"
#include "core/app.h"
#include "core/log.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace rally {
	namespace {
		// Trims near-silent frames from both ends.
		void trimSilence(pe::AudioClip& clip) {
			const int ch = clip.channels, frames = clip.frames();
			const auto loud = [&](int f) {
				for (int c = 0; c < ch; ++c) if (std::abs((int)clip.samples[(size_t)(f * ch + c)]) > 900) return true;
				return false;
			};
			int a = 0, b = frames;
			while (a < b && !loud(a)) ++a;
			while (b > a && !loud(b - 1)) --b;
			const int pad = clip.rate / 50; // keep 20 ms either side
			a = std::max(0, a - pad);
			b = std::min(frames, b + pad);
			if (b > a + 10) clip.samples = std::vector<int16_t>(clip.samples.begin() + a * ch, clip.samples.begin() + b * ch);
		}

		std::shared_ptr<const pe::AudioClip> tone(float freq, float seconds, float volume) {
			auto clip = std::make_shared<pe::AudioClip>();
			const int frames = (int)(clip->rate * seconds);
			clip->samples.reserve((size_t)frames);
			for (int i = 0; i < frames; ++i) {
				float t = (float)i / clip->rate;
				float env = std::min(1.0f, t * 200.0f) * std::min(1.0f, (seconds - t) * 30.0f);
				clip->samples.push_back((int16_t)(std::sin(2.0f * maths::kPi * freq * t) * 32767.0f * volume * env));
			}
			return clip;
		}
	}

	void Voice::load(const std::string& dir, const std::string& humanDir) {
		if (loaded_ || !audio::ready()) return;
		std::vector<std::string> keys = allNoteWords();
		for (const char* extra : { "ready", "go", "goodluck", "finished" }) keys.push_back(extra);
		int count = 0, human = 0;
		for (const std::string& k : keys) {
			// A recorded co-driver (any of these formats) wins over the TTS clip.
			std::string path;
			bool isHuman = false;
			for (const char* ext : { ".wav", ".ogg", ".mp3" }) {
				std::string p = humanDir + "/" + k + ext;
				if (!humanDir.empty() && fileExists(p)) { path = p; isHuman = true; break; }
			}
			if (path.empty()) path = dir + "/" + k + ".wav";
			if (!fileExists(path)) continue;
			pe::AudioFile file;
			if (!file.load(path)) continue;
			const Clip whole = file.decode();
			if (!whole || !whole->valid()) continue;
			auto clip = std::make_shared<pe::AudioClip>(*whole);
			trimSilence(*clip);
			clips_[k] = std::move(clip);
			humanClip_[k] = isHuman;
			++count;
			if (isHuman) ++human;
		}
		if (human > 0) log::info("voice: %d recorded co-driver clips from %s", human, humanDir.c_str());
		beepLow_ = tone(880.0f, 0.16f, 0.5f);
		beepHigh_ = tone(1320.0f, 0.5f, 0.55f);
		loaded_ = true;
		log::info("voice: loaded %d clips", count);
	}

	void Voice::unload() {
		if (!loaded_) return;
		clear();
		audio::mixer().stop(lowPlaying_);
		audio::mixer().stop(highPlaying_);
		clips_.clear();
		beepLow_.reset();
		beepHigh_.reset();
		loaded_ = false;
	}

	void Voice::say(const std::vector<std::string>& words, bool interrupt) {
		if (interrupt) clear();
		for (const auto& w : words) queue_.push_back(w);
	}

	void Voice::clear() {
		queue_.clear();
		if (current_) audio::mixer().stop(current_);
		current_ = 0;
	}

	void Voice::update(float dt) {
		if (current_) {
			if (audio::mixer().alive(current_)) return;
			current_ = 0;
			gap_ = 0.02f;
		}
		if (gap_ > 0.0f) { gap_ -= dt; return; }
		while (!queue_.empty()) {
			std::string w = queue_.front();
			queue_.pop_front();
			auto it = clips_.find(w);
			if (it == clips_.end()) continue;
			// TTS is sped up a touch; people aren't.
			current_ = audio::mixer().play(pe::playClip(it->second), volume_, 0.0f, humanClip_[w] ? 1.0f : pitch_);
			return;
		}
	}

	void Voice::beep(bool high) {
		if (!loaded_) return;
		int& playing = high ? highPlaying_ : lowPlaying_;
		audio::mixer().stop(playing);
		playing = audio::mixer().play(pe::playClip(high ? beepHigh_ : beepLow_), volume_ * 0.8f);
	}
}
