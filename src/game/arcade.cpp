#include "game/arcade.h"
#include "core/maths.h"
#include <algorithm>
#include <cmath>

namespace rally {
	namespace {
		constexpr float kG = 9.81f;
		constexpr float kGateSpacing = 450.0f;
		constexpr float kStartGrace = 4.0f;       // on top of the first gate's time: a standing start
		constexpr float kNitroBurn = 1.0f / 3.2f; // a full tank lasts this long
		constexpr float kCrash = 4.5f;            // m/s: anything less is a scrape

		constexpr float kNearMiss = 1.6f;         // m between the door and what it missed

		struct Level { const char* name; float slack, score; };
		const Level kLevels[] = { { "Easy", 1.45f, 0.75f }, { "Normal", 1.15f, 1.0f }, { "Hard", 0.95f, 1.5f } };
		const Level& level(ArcadeDifficulty d) { return kLevels[std::clamp((int)d, 0, (int)ArcadeDifficulty::Count - 1)]; }

		// The same numbers on every machine, so everyone gets the same pickups.
		struct Dice {
			uint32_t state;
			float next() { state = state * 1664525u + 1013904223u; return (state >> 8) / float(1 << 24); }
			float range(float lo, float hi) { return lo + (hi - lo) * next(); }
		};

		// How long a tidy drive takes to reach each metre of the road: as fast as
		// the corners allow, braking for them and pulling away again.
		std::vector<float> parTimes(const Stage& stage, const CarSpec& spec) {
			const int n = (int)stage.samples.size();
			std::vector<float> speed(n), time(n, 0.0f);
			float power = 0;
			for (const pe::Vec2& p : spec.torqueCurve) power = std::max(power, p.y * p.x * 2.0f * maths::kPi / 60.0f);
			power *= 0.7f * spec.drivetrainEfficiency;
			const auto grip = [&](int i) { return surfaceProps(stage.samples[i].surface).friction * spec.grip * stage.gripMultiplier(stage.samples[i].surface) * kG; };
			for (int i = 0; i < n; ++i) {
				float bend = 1e-4f;
				for (int k = std::max(0, i - 6); k <= std::min(n - 1, i + 6); ++k) bend = std::max(bend, std::fabs(stage.samples[k].curvature));
				speed[i] = std::min(48.0f, std::sqrt(grip(i) * 0.6f / bend));
			}
			for (int i = n - 2; i >= 0; --i) speed[i] = std::min(speed[i], std::sqrt(speed[i + 1] * speed[i + 1] + 2.0f * grip(i) * 0.42f));
			const int first = std::clamp((int)stage.startS, 0, n - 1);
			speed[first] = std::min(speed[first], 3.0f);
			for (int i = first + 1; i < n; ++i) {
				const float v = speed[i - 1];
				const float drag = (spec.dragCoeff * v * v + spec.rollingResistance * v) / spec.mass;
				const float pull = std::max(0.0f, std::min(grip(i) * 0.6f, power / (spec.mass * std::max(v, 4.0f))) - drag);
				speed[i] = std::min(speed[i], std::sqrt(v * v + 2.0f * pull));
				time[i] = time[i - 1] + 2.0f / std::max(1.0f, speed[i] + v);
			}
			return time;
		}
	}

	const char* arcadeDifficultyName(ArcadeDifficulty d) { return level(d).name; }

	CarSpec arcadeSpec(const CarSpec& spec) {
		CarSpec a = spec;
		a.grip *= 1.2f;
		a.slideGrip = std::min(0.95f, a.slideGrip * 1.12f);
		a.peakSlipAngle *= 1.1f;
		a.rearGripBias = std::min(a.rearGripBias, 0.95f);
		for (pe::Vec2& p : a.torqueCurve) p.y *= 1.3f;
		a.shiftTime *= 0.5f;
		a.brakeForce *= 1.25f;
		a.steerRate *= 1.3f;
		a.steerSpeedReduction = std::min(1.0f, a.steerSpeedReduction * 1.2f);
		a.rollInertiaScale *= 1.4f;
		a.tireForceHeight = std::max(a.tireForceHeight, 0.75f);   // corners flat
		a.antiRollFront *= 1.2f; a.antiRollRear *= 1.2f;
		a.damperFront *= 1.15f; a.damperRear *= 1.15f;
		return a;
	}

	void ArcadeRun::start(const Stage& stage, const CarSpec& spec, ArcadeDifficulty d) {
		*this = ArcadeRun{};
		difficulty = d;
		const float from = stage.startS, to = stage.finishS, length = std::max(1.0f, to - from);

		const std::vector<float> par = parTimes(stage, spec);
		const auto parAt = [&](float s) { return par[std::clamp((int)std::lround(s), 0, (int)par.size() - 1)]; };
		const int legs = std::max(2, (int)std::lround(length / kGateSpacing));
		float previous = from;
		for (int i = 1; i <= legs; ++i) {
			ArcadeGate g;
			g.s = from + length * i / legs;
			// A gate pays for the road after it, so the finish pays nothing.
			const float seconds = (parAt(g.s) - parAt(previous)) * level(d).slack;
			if (i == 1) clock = std::ceil(seconds + kStartGrace);
			else gates.back().bonus = std::ceil(seconds);
			gates.push_back(g);
			previous = g.s;
		}

		// Pickups: rows of stars that weave across the road, with nitro and the
		// odd clock out by the edges.
		Dice dice{ stage.def.seed * 2654435761u + 97u };
		const float edge = std::max(0.5f, stage.halfWidth() - 1.1f);
		const auto put = [&](ArcadePickup::Kind kind, float s, float lateral, float height) {
			const RoadSample r = stage.sampleAt(s);
			ArcadePickup p;
			p.kind = kind;
			p.s = s;
			p.pos = { r.pos.x + r.right.x * lateral, r.pos.y + height, r.pos.z + r.right.y * lateral };
			pickups.push_back(p);
			if (kind == ArcadePickup::Star) ++starCount;
		};
		int until = 2;   // groups to the next clock
		for (float s = from + 70.0f; s < to - 50.0f; s += dice.range(65.0f, 105.0f)) {
			const float roll = dice.next(), side = dice.next() < 0.5f ? -1.0f : 1.0f;
			if (--until <= 0 && roll < 0.5f) { put(ArcadePickup::Clock, s, side * edge, 0.9f); until = 7; }
			else if (roll < 0.40f) put(ArcadePickup::Nitro, s, side * edge * dice.range(0.3f, 1.0f), 0.9f);
			else {
				const float start = dice.range(-1.0f, 1.0f) * edge, end = dice.range(-1.0f, 1.0f) * edge;
				for (int i = 0; i < 5; ++i) put(ArcadePickup::Star, s + i * 6.0f, start + (end - start) * i / 4.0f, 0.9f);
				s += 24.0f;
			}
		}
		// An arc of stars over every jump.
		for (const JumpDef& j : stage.def.jumps) {
			if (j.at < from + 40.0f || j.at > to - 50.0f) continue;
			for (int i = 0; i < 4; ++i) put(ArcadePickup::Star, j.at + 3.0f + i * 5.0f, 0.0f, 1.6f + 0.9f * std::sin((i + 0.5f) / 4.0f * maths::kPi));
		}
		std::stable_sort(pickups.begin(), pickups.end(), [](const ArcadePickup& a, const ArcadePickup& b) { return a.s < b.s; });

		silverScore = (int)(length * 8.0f / 500.0f) * 500;
		goldScore = (int)(length * 16.0f / 500.0f) * 500;
	}

	void ArcadeRun::trick(const char* name, float points, pe::Vec3 pos) {
		pot += points;
		multiplier = std::min(kMaxMultiplier, multiplier + 1);
		comboTime = kComboTime;
		events.push_back({ ArcadeEvent::Trick, name, (int)points, pos });
	}

	void ArcadeRun::endDrift(pe::Vec3 pos) {
		if (drift > 0.6f) {
			bestDrift = std::max(bestDrift, drift);
			trick(drift > 3.0f ? "MEGA DRIFT" : drift > 1.6f ? "BIG DRIFT" : "DRIFT", driftPoints, pos);
		}
		drift = driftPoints = 0;
	}

	void ArcadeRun::bank() {
		const int total = (int)(pot * multiplier * level(difficulty).score);
		if (total > 0) {
			score += total;
			bestCombo = std::max(bestCombo, total);
			events.push_back({ ArcadeEvent::Banked, "BANKED", total });
		}
		pot = 0; multiplier = 0; comboTime = 0;
	}

	void ArcadeRun::lose() {
		if (pot > 0) events.push_back({ ArcadeEvent::Lost, "COMBO LOST", (int)pot * multiplier });
		pot = 0; multiplier = 0; comboTime = 0;
		drift = driftPoints = air_ = 0;
	}

	void ArcadeRun::reset() { lose(); boosting = false; }

	void ArcadeRun::step(float dt, const ArcadeCar& car, const std::vector<PhysicsEngine::StaticBox>& obstacles) {
		if (timeUp) return;
		const pe::Vec3 flat = maths::unit(pe::Vec3{ car.forward.x, 0, car.forward.z });
		const pe::Vec3 side = { flat.z, 0, -flat.x };
		const float along = glm::dot(car.velocity, flat), across = glm::dot(car.velocity, side);
		const float speed = std::sqrt(along * along + across * across);

		// --- Gates and the clock ---
		while (nextGate < (int)gates.size() && car.progress >= gates[nextGate].s) {
			const ArcadeGate& g = gates[nextGate++];
			if (nextGate == (int)gates.size()) break;   // the finish is the game's to call
			clock += g.bonus;
			events.push_back({ ArcadeEvent::Gate, "CHECKPOINT", (int)g.bonus, car.position });
		}
		clock -= dt;

		// --- Crashes ---
		if (car.crash > kCrash) { ++crashes; lose(); }

		// --- Drifting ---
		const float angle = std::atan2(std::fabs(across), std::max(0.1f, along)) * maths::kRadToDeg;
		const bool sliding = car.wheelsOnGround >= 2 && speed > 8.0f && along > 0.0f && angle > (drift > 0 ? 9.0f : 13.0f);
		if (sliding) {
			drift += dt;
			driftPoints += speed * std::min(angle, 60.0f) * 0.22f * dt;
			nitro += 0.13f * dt;
			if (multiplier > 0) comboTime = kComboTime;   // a slide keeps the combo alive
		}
		else if (drift > 0 && car.wheelsOnGround > 0) endDrift(car.position);

		// --- Jumps ---
		if (car.wheelsOnGround == 0) air_ += dt;
		else if (air_ > 0) {
			if (air_ > 0.4f && car.upright && speed > 6.0f) {
				bestAir = std::max(bestAir, air_);
				nitro += 0.12f * air_;
				trick(air_ > 1.3f ? "HUGE AIR" : air_ > 0.8f ? "BIG AIR" : "AIR", 320.0f * air_, car.position);
			}
			air_ = 0;
		}

		// --- Near misses: something solid went by close to the door this step ---
		missWait_ = std::max(0.0f, missWait_ - dt);
		if (speed > 14.0f && missWait_ <= 0.0f && car.crash <= 0.0f) {
			for (const PhysicsEngine::StaticBox& o : obstacles) {
				const pe::Vec3 to = o.center - car.position;
				if (std::fabs(to.y) > o.halfExtents.y + 1.5f) continue;
				const float ahead = glm::dot(to, flat), gap = std::fabs(glm::dot(to, side)) - o.halfExtents.x - car.halfWidth;
				if (ahead > 0.0f || ahead + along * dt <= 0.0f || gap < 0.0f || gap > kNearMiss) continue;
				++nearMisses;
				missWait_ = 0.5f;
				nitro += 0.08f;
				trick(gap < 0.5f ? "PAINT SCRAPER" : "NEAR MISS", (40.0f + speed * 3.0f) * (1.6f - gap / kNearMiss), car.position);
				break;
			}
		}

		// --- Pickups ---
		while (firstPickup_ < pickups.size() && pickups[firstPickup_].s < car.progress - 25.0f) ++firstPickup_;
		for (size_t i = firstPickup_; i < pickups.size() && pickups[i].s < car.progress + 25.0f; ++i) {
			ArcadePickup& p = pickups[i];
			const pe::Vec3 to = p.pos - car.position;
			if (p.taken || to.x * to.x + to.z * to.z > 2.1f * 2.1f || std::fabs(to.y) > 2.6f) continue;
			p.taken = true;
			switch (p.kind) {
			case ArcadePickup::Star:
				++stars;
				// Stars top the pot up and hold the combo, without raising it.
				pot += 40.0f;
				multiplier = std::max(1, multiplier);
				comboTime = kComboTime;
				events.push_back({ ArcadeEvent::Pickup, "", 40, p.pos });
				break;
			case ArcadePickup::Nitro:
				nitro += 0.4f;
				events.push_back({ ArcadeEvent::Pickup, "NITRO", 0, p.pos });
				break;
			case ArcadePickup::Clock:
				clock += 3.0f;
				events.push_back({ ArcadeEvent::Pickup, "+3 SECONDS", 0, p.pos });
				break;
			}
		}

		// --- Nitro: needs a little in the tank to light, then burns to the end ---
		nitro = std::clamp(nitro, 0.0f, 1.0f);
		boosting = car.nitroHeld && nitro > (boosting ? 0.0f : 0.08f);
		if (boosting) nitro = std::max(0.0f, nitro - kNitroBurn * dt);

		// --- The combo runs out ---
		if (multiplier > 0 && drift <= 0 && air_ <= 0) {
			comboTime -= dt;
			if (comboTime <= 0) bank();
		}

		if (clock <= 0) {
			clock = 0;
			endDrift(car.position);
			bank();
			boosting = false;
			timeUp = true;
			events.push_back({ ArcadeEvent::TimeUp, "TIME UP" });
		}
	}

	void ArcadeRun::finish() {
		if (timeUp) return;
		nextGate = (int)gates.size();
		endDrift({});
		bank();
		boosting = false;
		timeBonus = (int)(clock * 100.0f * level(difficulty).score);
		cleanBonus = crashes == 0 ? (int)(2500 * level(difficulty).score) : 0;
		score += timeBonus + cleanBonus;
	}
}
