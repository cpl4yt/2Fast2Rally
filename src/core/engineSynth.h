#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace rally::synth {
	// The synthesised engine, used when a car has no recorded engine pack.
	// Each cylinder fires a pressure pulse at its own point in the four-stroke
	// cycle; the pulses ring down an exhaust pipe, get driven into distortion
	// under load and pass through the resonances of the car. The unevenness
	// between cylinders is what gives each layout its own voice.
	// One sample at a time, on the audio thread. No dependencies or allocations.
	class EngineSynth {
	public:
		static constexpr int kRate = 44100;

		struct Input {
			float rpm = 900.0f, idleRpm = 900.0f, redline = 7500.0f;
			int cylinders = 4;
			float load = 0.0f;    // 0..1 throttle
			float boost = 0.0f;   // 0..1 turbo spool
			float speed = 0.0f;   // m/s, for the gearbox whine
			unsigned dead = 0;    // bitmask of cylinders that aren't firing
			float knock = 0.0f;   // 0..1 rod knock
		};

		// A bang in the exhaust (anti-lag, overrun, nitro).
		void pop(float strength) { popEnv_ = std::max(popEnv_, strength); }

		// The engine itself: exhaust, intake and mechanical noise.
		float sample(const Input& in) {
			if (in.cylinders != cylinders_) setLayout(in.cylinders);
			// The game updates in steps; glide so revs don't zipper.
			rpm_ += (std::max(200.0f, in.rpm) - rpm_) * 0.0025f;
			load_ += (std::clamp(in.load, 0.0f, 1.0f) - load_) * 0.0020f;
			const float revs = std::clamp((rpm_ - in.idleRpm) / std::max(1.0f, in.redline - in.idleRpm), 0.0f, 1.0f);

			const float cyclesPerSec = rpm_ / 120.0f;   // four-stroke: one cycle every two turns
			cycle_ += cyclesPerSec / kRate;
			if (cycle_ >= 1.0f) {
				cycle_ -= 1.0f;
				// No two combustions are alike, least of all at idle.
				const float rough = 0.10f + 0.22f * (1.0f - revs) * (1.0f - load_);
				for (int i = 0; i < cylinders_; ++i) {
					next_[i] = 1.0f + noise() * rough * 1.25f;
					nextLate_[i] = (noise() + 1.0f) * 0.004f;   // and never quite on time
				}
			}

			// Rev limiter: the spark is cut in bursts.
			float spark = 1.0f;
			if (load_ > 0.5f && rpm_ > in.redline - 120.0f) {
				limiter_ += 17.0f / kRate;
				if (limiter_ >= 1.0f) limiter_ -= 1.0f;
				if (limiter_ > 0.5f) spark = 0.15f;
			}

			// Exhaust pulses. Off the throttle they are weaker and softer-edged.
			const float width = 0.030f + 0.020f * (1.0f - load_);
			const float power = (0.34f + 0.66f * load_) * spark;
			float bank[2] = { 0.0f, 0.0f };
			float firing = 0.0f;
			for (int i = 0; i < cylinders_; ++i) {
				float d = cycle_ - offset_[i] - late_[i];
				if (d < 0.0f) d += 1.0f;
				const float t = d / width;
				if (t > 14.0f) { amp_[i] = next_[i] * ((in.dead >> i) & 1u ? 0.12f : 1.0f); late_[i] = nextLate_[i]; }   // picked up only while silent
				if (t > 14.0f) continue;
				const float e = std::exp(1.0f - t);
				const float p = t * e * gain_[i] * amp_[i];
				bank[bank_[i]] += p;
				firing += p;
			}

			// Turbulent gas in the pulses, overrun crackle and backfires.
			const float n = noise();
			grit_ += (n - grit_) * 0.35f;
			const float rasp = grit_ * firing * (0.28f + 0.50f * load_);
			float crackle = 0.0f;
			if (load_ < 0.12f && revs > 0.3f && noise() > 1.0f - 30.0f / kRate * revs) popEnv_ = std::max(popEnv_, 0.45f + 0.35f * (noise() + 1.0f));
			if (popEnv_ > 0.001f) {
				crackle = noise() * popEnv_ * 3.2f;
				popEnv_ *= 0.9965f;
			}

			// One pipe per bank, of slightly different lengths.
			const float a = pipe_[0].run(bank[0] * power + rasp * power + crackle, delay_[0]);
			const float b = banks_ > 1 ? pipe_[1].run(bank[1] * power, delay_[1]) : 0.0f;
			float x = a + b;

			// Drive harder under load for the hard-edged bark.
			const float drive = 1.1f + 3.8f * load_ * (0.45f + 0.55f * revs);
			const float lean = 0.35f * load_;   // clips one side harder, for a throatier edge
			x = (std::tanh((x - mean(x)) * drive + lean) - std::tanh(lean)) / std::sqrt(drive);

			// Muffler opens up with throttle and revs; the body of the car booms underneath.
			const float open = 450.0f + 2600.0f * (0.18f + 0.82f * load_) * (0.3f + 0.7f * revs);
			muffler_.run(x, open, 1.1f);
			chest_.run(x, 92.0f + 34.0f * revs, 0.35f);
			rumble_.run(x, 58.0f + 22.0f * revs, 0.55f);
			bark_.run(x, formant_ * (1.0f + 0.25f * revs), 0.45f);
			float out = muffler_.lp * 0.80f + chest_.bp * 0.58f + rumble_.bp * 0.40f + bark_.bp * (0.26f + 0.44f * load_);

			// Intake roar, breathing in time with the cylinders.
			intake_.run(n, 500.0f + 2200.0f * revs, 0.7f);
			const float breath = 0.55f + 0.45f * std::sin(6.2831853f * cycle_ * cylinders_);
			out += intake_.bp * breath * load_ * (0.04f + 0.16f * revs);

			// Valvetrain and injectors: what you mostly hear at idle.
			valves_.run(noise(), 3400.0f, 0.5f);
			const float tick = 1.0f - frac(cycle_ * cylinders_ * 2.0f);
			out += valves_.bp * tick * tick * tick * (0.030f + 0.018f * revs);

			// A worn big end: a hard metal knock, twice a cycle.
			const int half = cycle_ < 0.5f ? 0 : 1;
			if (half != half_) { half_ = half; knockEnv_ = in.knock; }
			knock_.run(noise() * knockEnv_, 1150.0f, 0.12f);
			knockEnv_ *= 0.992f;
			out += knock_.bp * 0.35f;

			return out * (0.88f - 0.12f * load_ - 0.02f * revs) * (cylinders_ == 8 ? 0.8f : 1.0f);   // two pipes are louder
		}

		// Straight-cut gears sing with road speed.
		float gearWhine(const Input& in) {
			speed_ += (in.speed - speed_) * 0.002f;
			load_ = std::clamp(load_, 0.0f, 1.0f);
			const float amount = std::clamp(speed_ / 15.0f, 0.0f, 1.0f) * (0.010f + 0.022f * load_);
			whine_ += (90.0f + speed_ * 34.0f) / kRate;
			if (whine_ >= 1.0f) whine_ -= 1.0f;
			return (std::sin(6.2831853f * whine_) + 0.35f * std::sin(12.5663706f * whine_)) * amount;
		}

		// Turbo: a whistle and rush of air that climb with boost.
		float turbo(float boost) {
			boost_ += (std::clamp(boost, 0.0f, 1.0f) - boost_) * 0.0008f;
			if (boost_ < 0.01f) return 0.0f;
			const float hz = 1500.0f + 4300.0f * boost_;
			turboPhase_ += hz / kRate;
			if (turboPhase_ >= 1.0f) turboPhase_ -= 1.0f;
			air_.run(noise(), hz, 0.12f);
			return (std::sin(6.2831853f * turboPhase_) * 0.022f + air_.bp * 0.018f) * boost_ * boost_;
		}

	private:
		struct Svf {
			float lp = 0, bp = 0;
			void run(float in, float cutoff, float damp) {
				const float f = 2.0f * std::sin(3.14159265f * std::min(cutoff, kRate * 0.16f) / kRate);
				const float hp = in - lp - damp * bp;
				bp += f * hp;
				lp += f * bp;
				if (!(std::fabs(lp) < 50.0f)) lp = bp = 0;   // also catches NaN
			}
		};
		// An open-ended pipe: the echo comes back inverted and duller.
		struct Pipe {
			static constexpr int kSize = 1024;
			float line[kSize]{};
			float damped = 0;
			int at = 0;
			float run(float in, int delay) {
				damped += (line[(at - delay + kSize) % kSize] - damped) * 0.45f;
				const float y = in - 0.68f * damped;
				line[at] = y;
				at = (at + 1) % kSize;
				return y;
			}
		};

		static float frac(float v) { return v - std::floor(v); }
		float noise() {
			rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
			return (rng_ & 0xFFFFFF) / float(0x800000) - 1.0f;
		}
		float mean(float x) { mean_ += (x - mean_) * 0.004f; return mean_; }

		void setLayout(int cylinders) {
			cylinders_ = std::clamp(cylinders, 1, 8);
			banks_ = 1;
			for (int i = 0; i < 8; ++i) {
				offset_[i] = (float)i / cylinders_;
				gain_[i] = 1.0f;
				bank_[i] = 0;
				amp_[i] = next_[i] = 1.0f;
			}
			auto set = [&](const float* gain, const float* shift) {
				for (int i = 0; i < cylinders_; ++i) { gain_[i] = gain[i]; offset_[i] = frac(offset_[i] + shift[i]); }
			};
			delay_[0] = 310; delay_[1] = 352; formant_ = 430.0f;
			if (cylinders_ == 4) {           // unequal headers: hard, slightly ragged
				const float g[] = { 1.0f, 0.72f, 0.92f, 0.66f }, s[] = { 0.0f, 0.012f, 0.0f, 0.018f };
				set(g, s);
			}
			else if (cylinders_ == 5) {      // the off-beat warble
				const float g[] = { 1.0f, 0.62f, 0.95f, 0.70f, 0.84f }, s[] = { 0.0f, 0.016f, 0.004f, 0.022f, 0.008f };
				set(g, s);
				delay_[0] = 274; formant_ = 540.0f;
			}
			else if (cylinders_ == 6) {      // smoother and higher
				const float g[] = { 1.0f, 0.80f, 0.96f, 0.84f, 0.98f, 0.78f }, s[] = { 0.0f, 0.008f, 0.0f, 0.008f, 0.0f, 0.008f };
				set(g, s);
				delay_[0] = 252; formant_ = 600.0f;
			}
			else if (cylinders_ == 8) {      // cross-plane: each bank fires unevenly
				const int order[] = { 0, 1, 0, 0, 1, 0, 1, 1 };
				for (int i = 0; i < 8; ++i) { bank_[i] = order[i]; gain_[i] = order[i] ? 0.78f : 1.0f; }
				banks_ = 2;
				delay_[0] = 420; delay_[1] = 489; formant_ = 310.0f;
			}
		}

		int cylinders_ = 0, banks_ = 1;
		float offset_[8]{}, gain_[8]{}, amp_[8]{}, next_[8]{};
		float late_[8]{}, nextLate_[8]{};
		float grit_ = 0;
		int bank_[8]{};
		int delay_[2]{ 310, 352 };
		float formant_ = 430.0f;
		Pipe pipe_[2];
		Svf muffler_, chest_, rumble_, bark_, intake_, valves_, air_, knock_;
		float knockEnv_ = 0;
		int half_ = 0;
		float rpm_ = 900.0f, load_ = 0, speed_ = 0, boost_ = 0;
		float cycle_ = 0, limiter_ = 0, popEnv_ = 0, mean_ = 0;
		float whine_ = 0, turboPhase_ = 0;
		uint32_t rng_ = 0x2F2F2F2Fu;
	};
}
