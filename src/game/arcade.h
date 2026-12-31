#pragma once
#include <string>
#include <vector>
#include "game/carSpec.h"
#include "game/stage.h"

namespace rally {
	enum class ArcadeDifficulty { Easy, Normal, Hard, Count };
	const char* arcadeDifficultyName(ArcadeDifficulty d);

	// The same car with the rough edges taken off: more grip and power, slides
	// that hold their speed, and hard to roll.
	CarSpec arcadeSpec(const CarSpec& spec);

	struct ArcadePickup {
		enum Kind : uint8_t { Star, Nitro, Clock } kind = Star;
		pe::Vec3 pos{};
		float s = 0;
		bool taken = false;
	};

	struct ArcadeGate {
		float s = 0;
		float bonus = 0;        // seconds it puts on the clock
	};

	// Something that happened in a step, for the HUD and the sounds.
	struct ArcadeEvent {
		enum Kind : uint8_t { Trick, Pickup, Banked, Lost, Gate, TimeUp } kind = Trick;
		std::string text;
		int points = 0;
		pe::Vec3 pos{};
	};

	// What the rules need to know about the car, once a step.
	struct ArcadeCar {
		pe::Vec3 position{}, velocity{}, forward{ 0, 0, 1 };
		float progress = 0;
		float halfWidth = 0.9f;
		int wheelsOnGround = 4;
		bool upright = true;
		float crash = 0;        // m/s of a hit into the bodywork this step
		bool nitroHeld = false;
	};

	// The rules of arcade mode: a clock that gates refill, tricks that build a
	// combo, nitro, and things to collect. Knows nothing of drawing or sound.
	class ArcadeRun {
	public:
		void start(const Stage& stage, const CarSpec& spec, ArcadeDifficulty difficulty);
		void step(float dt, const ArcadeCar& car, const std::vector<PhysicsEngine::StaticBox>& obstacles);
		void reset();           // the car was put back on the road: the combo is gone
		void finish();          // over the line: banks the combo and adds the bonuses

		ArcadeDifficulty difficulty = ArcadeDifficulty::Normal;
		std::vector<ArcadeGate> gates;     // the last one is the finish
		std::vector<ArcadePickup> pickups; // in order of s
		std::vector<ArcadeEvent> events;   // whoever shows them clears them

		int nextGate = 0;
		float clock = 0;                   // seconds left
		bool timeUp = false;

		float nitro = 0.5f;                // 0..1
		bool boosting = false;

		int score = 0;                     // banked
		float pot = 0;                     // points at stake
		int multiplier = 0;                // 0 = no combo
		float comboTime = 0;               // until the pot is banked
		float drift = 0;                   // seconds of the slide going on now, 0 = none
		float driftPoints = 0;

		// For the results.
		float bestDrift = 0, bestAir = 0;  // seconds
		int bestCombo = 0, nearMisses = 0, stars = 0, starCount = 0, crashes = 0;
		int timeBonus = 0, cleanBonus = 0;

		// 0 none, 1 bronze, 2 silver, 3 gold.
		int medal() const { return timeUp ? 0 : score >= goldScore ? 3 : score >= silverScore ? 2 : 1; }
		int silverScore = 0, goldScore = 0;

		static constexpr float kComboTime = 2.6f;
		static constexpr int kMaxMultiplier = 8;

	private:
		void trick(const char* name, float points, pe::Vec3 pos);
		void endDrift(pe::Vec3 pos);
		void bank();
		void lose();

		float air_ = 0, missWait_ = 0;
		size_t firstPickup_ = 0;           // everything before it is behind the car
	};
}
