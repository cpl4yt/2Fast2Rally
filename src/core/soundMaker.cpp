#include "core/soundMaker.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>

namespace rally::synth {
	namespace {
		constexpr int kRate = 44100;
		constexpr float kTau = 6.28318530718f;

		uint32_t seed = 0x51EEDu;
		float noise() {
			seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
			return (seed & 0xFFFFFF) / float(0x800000) - 1.0f;
		}
		float rnd(float a, float b) { return a + (b - a) * (noise() * 0.5f + 0.5f); }

		using Buf = std::vector<float>;
		Buf silence(float seconds) { return Buf((size_t)(seconds * kRate), 0.0f); }

		struct Svf {
			float lp = 0, bp = 0, hp = 0;
			void run(float in, float cutoff, float damp) {
				const float f = 2.0f * std::sin(3.14159265f * std::clamp(cutoff, 20.0f, kRate * 0.16f) / kRate);
				hp = in - lp - damp * bp;
				bp += f * hp;
				lp += f * bp;
			}
		};
		enum class Band { Low, Mid, High };

		// Filtered noise that starts at `at` and dies away over `decay` seconds.
		// Loops wrap, so grains near the end carry on at the start.
		void burst(Buf& b, float at, float decay, float hz, float damp, float gain, Band band, bool wrap = false, float attack = 0.001f) {
			Svf f;
			const size_t start = (size_t)(at * kRate), len = (size_t)(decay * 5.0f * kRate);
			for (size_t i = 0; i < len; ++i) {
				size_t k = start + i;
				if (k >= b.size()) { if (!wrap) break; k %= b.size(); }
				const float t = (float)i / kRate;
				f.run(noise(), hz, damp);
				const float v = band == Band::Low ? f.lp : band == Band::Mid ? f.bp * damp : f.hp * 0.6f;
				b[k] += v * gain * std::min(1.0f, t / attack) * std::exp(-t / decay);
			}
		}
		// A struck resonance: one decaying partial.
		void ring(Buf& b, float at, float hz, float decay, float gain, bool wrap = false, float slide = 0.0f) {
			const size_t start = (size_t)(at * kRate), len = (size_t)(decay * 5.0f * kRate);
			float phase = 0;
			for (size_t i = 0; i < len; ++i) {
				size_t k = start + i;
				if (k >= b.size()) { if (!wrap) break; k %= b.size(); }
				const float t = (float)i / kRate;
				phase += hz * (1.0f + slide * t) / kRate;
				b[k] += std::sin(kTau * phase) * gain * std::min(1.0f, t * 2000.0f) * std::exp(-t / decay);
			}
		}
		// Several partials at unrelated pitches: the sound of struck sheet, rock or glass.
		void clang(Buf& b, float at, float base, float decay, float gain, int partials) {
			for (int i = 0; i < partials; ++i)
				ring(b, at, base * rnd(0.85f, 1.15f) * (1.0f + i * rnd(0.55f, 0.95f)), decay * rnd(0.5f, 1.1f) / (1.0f + i * 0.25f), gain / (1.0f + i * 0.5f));
		}
		// Debris raining down after a hit.
		void debris(Buf& b, float from, float span, int count, float loHz, float hiHz, float gain) {
			for (int i = 0; i < count; ++i) {
				const float u = rnd(0.0f, 1.0f);
				burst(b, from + u * u * span, rnd(0.003f, 0.018f), rnd(loHz, hiHz), 0.5f, gain * (1.0f - u * 0.8f), Band::Mid);
			}
		}
		void thump(Buf& b, float at, float hz, float decay, float gain) {
			ring(b, at, hz, decay, gain, false, -1.2f);
			burst(b, at, decay * 0.6f, hz * 5.0f, 0.9f, gain * 0.8f, Band::Low);
		}
		void drive(Buf& b, float amount) { for (float& v : b) v = std::tanh(v * amount); }

		MadeSound shots(const char* name, int takes, float seconds, const std::function<void(Buf&)>& make) {
			MadeSound s{ name, false, {} };
			for (int i = 0; i < takes; ++i) { Buf b = silence(seconds); make(b); s.takes.push_back(std::move(b)); }
			return s;
		}
		MadeSound loop(const char* name, float seconds, const std::function<void(Buf&)>& make) {
			MadeSound s{ name, true, {} };
			Buf b = silence(seconds);
			make(b);
			s.takes.push_back(std::move(b));
			return s;
		}
		// Steady filtered noise, swelling gently `gusts` times over the loop.
		void bed(Buf& b, float hz, float damp, float gain, Band band, float gusts = 0.0f, float depth = 0.0f) {
			Svf f;
			const float phase = rnd(0.0f, 1.0f);
			for (size_t i = 0; i < b.size(); ++i) {
				const float u = (float)i / b.size();
				const float g = 1.0f + depth * (0.6f * std::sin(kTau * (u * gusts + phase)) + 0.4f * std::sin(kTau * (u * (gusts * 2 + 1) + phase * 3)));
				f.run(noise(), hz * (1.0f + 0.3f * (g - 1.0f)), damp);
				b[i] += (band == Band::Low ? f.lp : band == Band::Mid ? f.bp * damp : f.hp * 0.6f) * gain * g;
			}
		}
		// A note that slides between two pitches, for birds, owls and horns.
		void note(Buf& b, float at, float len, float from, float to, float gain, float vibrato = 0.0f) {
			const size_t start = (size_t)(at * kRate), n = (size_t)(len * kRate);
			float phase = 0;
			for (size_t i = 0; i < n; ++i) {
				const float u = (float)i / n;
				phase += (from + (to - from) * u) * (1.0f + 0.04f * std::sin(kTau * vibrato * i / kRate)) / kRate;
				b[(start + i) % b.size()] += (std::sin(kTau * phase) + 0.15f * std::sin(2 * kTau * phase)) * gain * std::sin(3.14159265f * u);
			}
		}
		void birds(Buf& b, int calls, float gain) {
			const float length = (float)b.size() / kRate;
			for (int c = 0; c < calls; ++c) {
				float at = rnd(0.0f, length);
				const float pitch = rnd(2200.0f, 5200.0f), far = rnd(0.25f, 1.0f), gap = rnd(0.07f, 0.2f);
				const float bend = rnd(0.75f, 1.35f);
				const int chirps = 2 + (int)rnd(0.0f, 5.0f);
				for (int i = 0; i < chirps; ++i, at += gap)
					note(b, at, gap * rnd(0.45f, 0.85f), pitch * rnd(0.92f, 1.08f), pitch * bend, gain * far);
			}
		}
	}

	std::vector<MadeSound> makeSounds() {
		std::vector<MadeSound> out;

		// --- Crashing into things: each material has its own voice ---
		out.push_back(shots("hit_wood", 3, 1.1f, [](Buf& b) {      // tree trunk, post, log
			thump(b, 0, rnd(70, 100), 0.09f, 0.9f);
			ring(b, 0, rnd(180, 260), 0.07f, 0.5f);
			ring(b, 0, rnd(420, 560), 0.04f, 0.35f);
			burst(b, 0, 0.012f, 3500, 0.7f, 1.2f, Band::Mid);
			for (int i = 0; i < 14; ++i) burst(b, rnd(0.005f, 0.16f), rnd(0.002f, 0.01f), rnd(900, 3200), 0.3f, rnd(0.3f, 0.9f), Band::Mid);   // splintering
			debris(b, 0.1f, 0.7f, 25, 700, 3000, 0.35f);
			drive(b, 1.4f);
		}));
		out.push_back(shots("hit_post", 3, 0.7f, [](Buf& b) {      // thin marker post snapping
			thump(b, 0, rnd(130, 170), 0.04f, 0.5f);
			burst(b, 0, 0.006f, 4200, 0.6f, 1.4f, Band::Mid);
			ring(b, 0, rnd(600, 800), 0.05f, 0.45f);
			burst(b, rnd(0.02f, 0.05f), 0.008f, rnd(1500, 2500), 0.3f, 0.8f, Band::Mid);
			debris(b, 0.05f, 0.4f, 10, 1000, 3500, 0.3f);
		}));
		out.push_back(shots("hit_rock", 3, 1.0f, [](Buf& b) {
			thump(b, 0, rnd(55, 75), 0.12f, 1.0f);
			burst(b, 0, 0.02f, 2600, 1.0f, 1.3f, Band::Low);
			clang(b, 0, rnd(310, 420), 0.05f, 0.4f, 4);
			burst(b, 0.01f, 0.09f, 900, 0.8f, 0.7f, Band::Mid);      // grinding off it
			debris(b, 0.08f, 0.7f, 30, 500, 2200, 0.45f);
			drive(b, 1.6f);
		}));
		out.push_back(shots("hit_barrier", 3, 0.8f, [](Buf& b) {   // hollow plastic
			thump(b, 0, rnd(90, 120), 0.08f, 0.8f);
			ring(b, 0, rnd(230, 300), 0.11f, 0.55f, false, -0.4f);
			ring(b, 0.004f, rnd(370, 450), 0.07f, 0.35f);
			burst(b, 0, 0.03f, 1400, 0.8f, 0.8f, Band::Mid);
			burst(b, rnd(0.09f, 0.16f), 0.03f, 900, 0.7f, 0.4f, Band::Mid);
		}));
		out.push_back(shots("hit_canvas", 3, 0.9f, [](Buf& b) {    // tent or hoarding
			thump(b, 0, rnd(80, 100), 0.06f, 0.5f);
			burst(b, 0, 0.09f, 700, 1.0f, 0.9f, Band::Low, false, 0.008f);
			for (int i = 0; i < 6; ++i) burst(b, rnd(0.02f, 0.4f), rnd(0.02f, 0.05f), rnd(400, 1500), 1.0f, rnd(0.15f, 0.4f), Band::Mid, false, 0.01f);
			clang(b, rnd(0.05f, 0.12f), rnd(500, 700), 0.09f, 0.2f, 3);   // poles
		}));
		out.push_back(shots("hit_ground", 3, 0.8f, [](Buf& b) {    // banks, ditches, dirt
			thump(b, 0, rnd(48, 66), 0.13f, 1.0f);
			burst(b, 0, 0.08f, 500, 1.1f, 1.0f, Band::Low);
			debris(b, 0.04f, 0.5f, 35, 400, 1800, 0.25f);
		}));

		// --- The car breaking ---
		out.push_back(shots("crunch", 4, 1.0f, [](Buf& b) {        // sheet metal folding
			thump(b, 0, rnd(75, 110), 0.07f, 0.8f);
			for (int i = 0; i < 45; ++i) { const float u = rnd(0, 1); burst(b, u * u * 0.22f, rnd(0.003f, 0.02f), rnd(500, 3800), 0.18f, rnd(0.4f, 1.2f) * (1.0f - u), Band::Mid); }
			clang(b, 0, rnd(240, 380), 0.14f, 0.3f, 6);
			drive(b, 2.0f);
		}));
		out.push_back(shots("scrape", 3, 0.7f, [](Buf& b) {
			const float hz = rnd(1400, 2400);
			for (int i = 0; i < 70; ++i) { const float at = rnd(0.0f, 0.45f); burst(b, at, rnd(0.006f, 0.02f), hz * rnd(0.8f, 1.25f), 0.12f, 0.35f * (1.0f - at), Band::Mid); }
		}));
		out.push_back(shots("glass", 3, 1.4f, [](Buf& b) {
			burst(b, 0, 0.02f, 6000, 1.0f, 1.0f, Band::High);
			for (int i = 0; i < 60; ++i) { const float u = rnd(0, 1); ring(b, u * u * 0.8f, rnd(2500, 7000), rnd(0.008f, 0.06f), rnd(0.05f, 0.3f) * (1.0f - u * 0.7f)); }
		}));
		out.push_back(shots("windscreen", 2, 1.0f, [](Buf& b) {    // laminated glass cracking, not falling
			thump(b, 0, 140, 0.04f, 0.5f);
			burst(b, 0, 0.008f, 5200, 0.8f, 1.4f, Band::Mid);
			float at = 0.01f;
			for (int i = 0; i < 40; ++i) { at += rnd(0.002f, 0.022f); burst(b, at, rnd(0.001f, 0.004f), rnd(2500, 6500), 0.25f, rnd(0.3f, 1.0f) * std::exp(-at * 3.0f), Band::Mid); }
		}));
		out.push_back(shots("wheel_off", 2, 2.2f, [](Buf& b) {
			burst(b, 0, 0.01f, 3200, 0.5f, 1.3f, Band::Mid);          // studs shearing
			clang(b, 0, 520, 0.16f, 0.5f, 6);
			thump(b, 0.02f, 80, 0.1f, 0.9f);
			float at = 0.35f, gap = 0.4f, g = 0.8f;                   // the wheel bouncing away
			for (int i = 0; i < 7; ++i, at += gap, gap *= 0.74f, g *= 0.72f) { thump(b, at, rnd(95, 120), 0.05f, g); clang(b, at, rnd(600, 800), 0.05f, g * 0.2f, 3); }
		}));
		out.push_back(shots("part_fall", 3, 1.5f, [](Buf& b) {     // something metal hitting the road
			float at = 0.0f, gap = rnd(0.18f, 0.26f), g = 0.7f;
			const float pitch = rnd(380, 700);
			for (int i = 0; i < 7; ++i, at += gap, gap *= 0.72f, g *= 0.75f) { clang(b, at, pitch * rnd(0.95f, 1.05f), 0.12f, g * 0.5f, 6); burst(b, at, 0.006f, 4000, 0.6f, g, Band::Mid); }
		}));
		out.push_back(shots("puncture", 2, 2.4f, [](Buf& b) {
			thump(b, 0, 90, 0.05f, 1.0f);
			burst(b, 0, 0.03f, 2500, 1.0f, 1.2f, Band::Low);
			burst(b, 0.02f, 0.6f, 5200, 0.9f, 0.5f, Band::High, false, 0.01f);          // air escaping
			for (float at = 0.3f, gap = 0.09f; at < 1.9f; at += gap, gap *= 1.06f) thump(b, at, 62, 0.025f, 0.55f * (2.0f - at) / 1.7f);   // flapping rubber
		}));
		out.push_back(shots("belt_snap", 2, 1.3f, [](Buf& b) {
			burst(b, 0, 0.012f, 2800, 0.4f, 1.5f, Band::Mid);
			for (int i = 0; i < 12; ++i) { const float at = 0.03f + i * rnd(0.022f, 0.05f); clang(b, at, rnd(700, 1600), 0.025f, 0.35f * std::exp(-at * 2.5f), 3); }
		}));
		out.push_back(shots("engine_seize", 2, 2.0f, [](Buf& b) {
			thump(b, 0, 60, 0.14f, 1.1f);
			clang(b, 0, 210, 0.3f, 0.6f, 7);
			for (float at = 0.05f, gap = 0.04f, g = 0.9f; at < 1.2f; at += gap, gap *= 1.16f, g *= 0.9f) { clang(b, at, rnd(260, 330), 0.04f, g * 0.4f, 4); thump(b, at, 75, 0.02f, g * 0.6f); }
			drive(b, 1.8f);
		}));
		out.push_back(shots("grind", 3, 0.45f, [](Buf& b) {        // gear teeth clashing
			const float teeth = rnd(120, 190);
			for (float at = 0.0f; at < 0.32f; at += 1.0f / teeth) { burst(b, at, 0.0025f, rnd(1700, 2600), 0.2f, 0.8f * rnd(0.5f, 1.0f), Band::Mid); ring(b, at, 640, 0.004f, 0.2f); }
		}));
		out.push_back(loop("steam", 2.0f, [](Buf& b) {             // overheating
			bed(b, 5500, 0.8f, 0.5f, Band::High, 5, 0.12f);
			for (int i = 0; i < 60; ++i) burst(b, rnd(0, 2.0f), rnd(0.004f, 0.012f), rnd(700, 1800), 0.3f, rnd(0.1f, 0.5f), Band::Mid, true);
		}));
		out.push_back(loop("drag", 2.0f, [](Buf& b) {              // a corner without its wheel, on the road
			bed(b, 1900, 0.25f, 0.7f, Band::Mid, 9, 0.35f);
			for (int i = 0; i < 260; ++i) burst(b, rnd(0, 2.0f), rnd(0.003f, 0.012f), rnd(900, 4500), 0.15f, rnd(0.2f, 0.9f), Band::Mid, true);
		}));

		// --- Driving ---
		out.push_back(shots("shift", 4, 0.3f, [](Buf& b) {     // sequential box: clack-thunk
			burst(b, 0, 0.005f, rnd(2200, 3000), 0.4f, 1.0f, Band::Mid);
			clang(b, 0.002f, rnd(850, 1150), 0.018f, 0.25f, 3);
			thump(b, rnd(0.035f, 0.055f), rnd(85, 105), 0.035f, 0.9f);
		}));
		out.push_back(shots("handbrake", 3, 0.45f, [](Buf& b) {    // ratchet
			float at = 0.0f;
			for (int i = 0; i < 6; ++i, at += rnd(0.022f, 0.035f)) { burst(b, at, 0.0025f, rnd(3000, 4200), 0.25f, 0.9f, Band::Mid); ring(b, at, rnd(1100, 1400), 0.006f, 0.2f); }
		}));
		out.push_back(shots("bump", 4, 0.35f, [](Buf& b) {         // suspension working
			thump(b, 0, rnd(70, 105), 0.04f, 0.9f);
			burst(b, 0.004f, 0.012f, rnd(500, 900), 0.6f, 0.5f, Band::Mid);
			if (rnd(0, 1) > 0.4f) clang(b, rnd(0.01f, 0.03f), rnd(600, 900), 0.012f, 0.12f, 3);
		}));
		out.push_back(shots("landing", 3, 1.0f, [](Buf& b) {
			thump(b, 0, rnd(45, 58), 0.14f, 1.2f);
			burst(b, 0, 0.06f, 900, 1.0f, 0.9f, Band::Low);
			thump(b, rnd(0.05f, 0.09f), rnd(65, 80), 0.08f, 0.7f);   // the other axle
			for (int i = 0; i < 16; ++i) burst(b, rnd(0.02f, 0.25f), rnd(0.004f, 0.012f), rnd(700, 2600), 0.25f, rnd(0.15f, 0.5f), Band::Mid);
			debris(b, 0.1f, 0.6f, 25, 600, 3000, 0.25f);
			drive(b, 1.5f);
		}));
		out.push_back(shots("stones", 6, 0.12f, [](Buf& b) {       // a stone off the underside
			burst(b, 0, 0.003f, rnd(2500, 5000), 0.5f, 1.0f, Band::Mid);
			clang(b, 0, rnd(700, 2200), 0.012f, 0.5f, 3);
		}));
		out.push_back(loop("brake_squeal", 1.5f, [](Buf& b) {
			for (size_t i = 0; i < b.size(); ++i) {
				const float t = (float)i / kRate, wobble = 1.0f + 0.003f * std::sin(kTau * 6.0f * t);
				b[i] = (std::sin(kTau * 2860.0f * t * wobble) * 0.6f + std::sin(kTau * 4310.0f * t) * 0.25f) * (0.75f + 0.25f * std::sin(kTau * 11.0f * t)) + noise() * 0.05f;
			}
		}));
		out.push_back(loop("gravel", 3.0f, [](Buf& b) {            // tyres throwing stones
			bed(b, 240, 1.0f, 0.55f, Band::Low, 7, 0.3f);
			bed(b, 1500, 0.8f, 0.14f, Band::Mid, 11, 0.4f);
			for (int i = 0; i < 900; ++i) { const float g = rnd(0, 1); burst(b, rnd(0, 3.0f), rnd(0.001f, 0.007f), rnd(700, 4200), 0.3f, 0.12f + g * g * g * 0.9f, Band::Mid, true); }
			for (int i = 0; i < 25; ++i) clang(b, rnd(0.0f, 2.9f), rnd(600, 1800), 0.01f, rnd(0.08f, 0.25f), 3);
		}));
		out.push_back(loop("tarmac", 2.0f, [](Buf& b) {            // tyre roar and tread hum
			bed(b, 420, 1.0f, 0.8f, Band::Low, 3, 0.08f);
			bed(b, 1100, 0.7f, 0.22f, Band::Mid, 5, 0.1f);
			for (size_t i = 0; i < b.size(); ++i) b[i] += std::sin(kTau * 190.0f * i / kRate) * 0.04f;
		}));
		out.push_back(loop("skid", 2.0f, [](Buf& b) {              // squeal: a wavering tone over scrub
			bed(b, 1300, 0.25f, 0.35f, Band::Mid, 7, 0.25f);
			float p1 = 0, p2 = 0, jitter = 0;
			for (size_t i = 0; i < b.size(); ++i) {
				const float t = (float)i / kRate;
				jitter += (noise() - jitter) * 0.004f;
				p1 += (880.0f + 35.0f * std::sin(kTau * 4.5f * t) + 500.0f * jitter) / kRate;
				p2 += (1345.0f + 50.0f * std::sin(kTau * 3.0f * t) + 700.0f * jitter) / kRate;
				b[i] += (std::sin(kTau * p1) * 0.3f + std::sin(kTau * p2) * 0.16f) * (0.75f + 0.25f * std::sin(kTau * 9.5f * t));
			}
		}));
		out.push_back(loop("snow", 3.0f, [](Buf& b) {              // squeak and crunch
			bed(b, 500, 1.1f, 0.5f, Band::Low, 5, 0.25f);
			for (int i = 0; i < 1400; ++i) burst(b, rnd(0, 3.0f), rnd(0.002f, 0.009f), rnd(350, 1600), 0.6f, rnd(0.08f, 0.4f), Band::Mid, true, 0.002f);
		}));
		out.push_back(loop("grass", 3.0f, [](Buf& b) {
			bed(b, 300, 1.0f, 0.5f, Band::Low, 9, 0.35f);
			for (int i = 0; i < 500; ++i) burst(b, rnd(0, 3.0f), rnd(0.008f, 0.03f), rnd(2000, 5500), 0.8f, rnd(0.04f, 0.2f), Band::Mid, true, 0.006f);
			for (int i = 0; i < 30; ++i) burst(b, rnd(0, 3.0f), 0.02f, rnd(120, 260), 0.8f, rnd(0.2f, 0.6f), Band::Low, true);
		}));
		out.push_back(loop("spray", 2.0f, [](Buf& b) {             // water off the tyres on a wet road
			bed(b, 4200, 1.0f, 0.5f, Band::Mid, 7, 0.2f);
			bed(b, 6500, 0.9f, 0.2f, Band::High, 4, 0.2f);
		}));
		out.push_back(loop("bridge", 2.0f, [](Buf& b) {            // planks drumming
			bed(b, 160, 0.8f, 0.4f, Band::Low);
			for (float at = 0.0f; at < 1.97f; at += 0.09f) { thump(b, at, rnd(95, 135), 0.022f, rnd(0.3f, 0.6f)); burst(b, at, 0.006f, rnd(900, 1500), 0.4f, 0.25f, Band::Mid, true); }
		}));
		out.push_back(loop("wind", 4.0f, [](Buf& b) {
			bed(b, 420, 1.0f, 0.8f, Band::Low, 3, 0.35f);
			bed(b, 1400, 0.5f, 0.15f, Band::Mid, 5, 0.5f);
		}));
		out.push_back(loop("rain", 4.0f, [](Buf& b) {              // hiss, and drops on the roof
			bed(b, 5000, 1.0f, 0.25f, Band::High, 2, 0.1f);
			for (int i = 0; i < 1100; ++i) { const float g = rnd(0, 1); burst(b, rnd(0, 4.0f), rnd(0.001f, 0.005f), rnd(1500, 5000), 0.3f, 0.05f + g * g * 0.45f, Band::Mid, true); }
			for (int i = 0; i < 90; ++i) ring(b, rnd(0, 4.0f), rnd(300, 900), 0.008f, rnd(0.04f, 0.14f), true);
		}));

		// --- Around the stage ---
		out.push_back(loop("amb_forest", 24.0f, [](Buf& b) {
			bed(b, 700, 1.1f, 0.09f, Band::Low, 3, 0.45f);
			bed(b, 3800, 1.0f, 0.02f, Band::Mid, 5, 0.6f);          // leaves
			birds(b, 34, 0.11f);
		}));
		out.push_back(loop("amb_night", 16.0f, [](Buf& b) {
			bed(b, 500, 1.1f, 0.08f, Band::Low, 2, 0.4f);
			for (int c = 0; c < 4; ++c) {                             // crickets
				const float pitch = rnd(3900, 4900), rate = rnd(0.55f, 0.85f), g = rnd(0.015f, 0.04f);
				for (float at = rnd(0, 1); at < 16.0f; at += rate) for (int i = 0; i < 4; ++i) note(b, at + i * 0.033f, 0.022f, pitch, pitch, g);
			}
			for (float at : { 3.0f, 11.5f }) { note(b, at, 0.35f, 390, 370, 0.09f, 6); note(b, at + 0.55f, 0.18f, 380, 370, 0.07f); note(b, at + 0.8f, 0.5f, 385, 340, 0.09f, 6); }   // owl
		}));
		out.push_back(loop("amb_mountain", 20.0f, [](Buf& b) {
			bed(b, 380, 0.9f, 0.3f, Band::Low, 4, 0.55f);
			bed(b, 950, 0.18f, 0.12f, Band::Mid, 3, 0.7f);          // whistling over the rocks
			birds(b, 6, 0.05f);
		}));
		out.push_back(loop("amb_snow", 20.0f, [](Buf& b) {
			bed(b, 300, 1.0f, 0.3f, Band::Low, 3, 0.5f);
			bed(b, 620, 0.15f, 0.09f, Band::Mid, 2, 0.75f);
		}));
		out.push_back(loop("crowd", 8.0f, [](Buf& b) {             // applause, voices and cowbells
			for (int i = 0; i < 2600; ++i) burst(b, rnd(0, 8.0f), rnd(0.002f, 0.006f), rnd(900, 2600), 0.6f, rnd(0.05f, 0.3f), Band::Mid, true);
			bed(b, 650, 0.7f, 0.12f, Band::Mid, 9, 0.5f);
			for (int i = 0; i < 40; ++i) { const float at = rnd(0, 8.0f), hz = rnd(300, 750); note(b, at, rnd(0.2f, 0.7f), hz, hz * rnd(0.8f, 1.4f), rnd(0.02f, 0.06f), rnd(5, 8)); }
			for (int i = 0; i < 6; ++i) { const float at = rnd(0, 7.0f); for (int k = 0; k < 5; ++k) { ring(b, at + k * 0.14f, 560, 0.07f, 0.09f, true); ring(b, at + k * 0.14f, 845, 0.05f, 0.06f, true); } }
		}));
		out.push_back(shots("horn", 2, 1.2f, [](Buf& b) {          // a fan's air horn
			const float hz = rnd(370, 430);
			for (float k : { 1.0f, 1.26f }) for (int h = 1; h <= 5; ++h) { note(b, 0.0f, 0.35f, hz * k * h, hz * k * h, 0.25f / h); note(b, 0.45f, 0.7f, hz * k * h, hz * k * h * 0.97f, 0.25f / h); }
		}));
		return out;
	}
}
