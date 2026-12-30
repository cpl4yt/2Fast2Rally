#include "core/audio.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>

namespace rally::audio {
	namespace {
		std::atomic<float> master{ 1.0f };
		bool muted = false;
	}

	void mute() { muted = true; }

	void setMaster(float volume) {
		master = muted ? 0.0f : std::clamp(volume, 0.0f, 1.0f);
		static bool hooked = false;
		if (hooked) return;
		hooked = true;
		mixer().setEffect([](float* stereo, int frames) {
			const float gain = master.load();
			for (int i = 0; i < frames * 2; ++i) stereo[i] *= gain;
		});
	}

	bool loadMono(const std::string& path, int rate, std::vector<float>& out) {
		pe::AudioFile file;
		if (!file.load(path)) return false;
		const auto clip = file.decode();
		if (!clip || !clip->valid()) return false;
		std::vector<float> mono((size_t)clip->frames());
		for (size_t i = 0; i < mono.size(); ++i) {
			float sum = 0;
			for (int c = 0; c < clip->channels; ++c) sum += clip->samples[i * (size_t)clip->channels + (size_t)c];
			mono[i] = sum / (32768.0f * clip->channels);
		}
		if (clip->rate == rate) { out = std::move(mono); return true; }
		const double step = (double)clip->rate / rate;
		out.resize((size_t)(mono.size() / step));
		for (size_t i = 0; i < out.size(); ++i) {
			const double at = i * step;
			const size_t k = std::min((size_t)at, mono.size() - 1), next = std::min(k + 1, mono.size() - 1);
			out[i] = mono[k] + (mono[next] - mono[k]) * (float)(at - (double)k);
		}
		return true;
	}

	bool saveWav(const std::string& path, const std::vector<float>& mono, int rate) {
		std::error_code ec;
		std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
		std::ofstream f(path, std::ios::binary);
		if (!f) return false;
		const auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) f.put((char)(v >> (8 * i))); };
		const auto u16 = [&](uint16_t v) { f.put((char)v); f.put((char)(v >> 8)); };
		const uint32_t bytes = (uint32_t)mono.size() * 2;
		f << "RIFF"; u32(36 + bytes); f << "WAVEfmt "; u32(16); u16(1); u16(1); u32((uint32_t)rate); u32((uint32_t)rate * 2); u16(2); u16(16);
		f << "data"; u32(bytes);
		for (float v : mono) u16((uint16_t)(int16_t)std::clamp(v * 32767.0f, -32768.0f, 32767.0f));
		return (bool)f;
	}
}
