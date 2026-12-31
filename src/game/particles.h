#pragma once
#include <pe/math/types.h>
#include <pe/math/color.h>
#include <pe/gfx/camera.h>
#include <pe/gfx/texture.h>
#include <vector>
#include "game/surface.h"
#include "game/vehicle.h"

namespace rally {
	struct Particle {
		pe::Vec3 pos, vel;
		float life, maxLife;
		float size, growth;
		pe::Color color;
		float drag, gravity;
		bool additive;
		bool paper = false;      // confetti: a flat piece that tumbles
		float spin = 0;
	};

	class Particles {
	public:
		void clear() { parts_.clear(); }
		// Spawns dust/spray/smoke/exhaust/flames for a car. quality: 0 off, 1 low, 2 high.
		void emitForCar(const CarVisual& v, const CarSpec& spec, float dt, int quality, bool backfire, float wetness = 0.0f);
		void emitImpact(pe::Vec3 pos, pe::Color c, int count);
		void emitSparks(pe::Vec3 pos, pe::Vec3 carVel, int count);
		void emitDebris(pe::Vec3 pos, pe::Vec3 carVel, pe::Color paint, int count);      // flakes of bodywork and glass
		void emitEngineSmoke(const CarVisual& v, const CarSpec& spec, float dt, int quality);   // from a stove-in nose
		void emitLanding(pe::Vec3 pos, pe::Vec3 carVel, pe::Color dust, float strength);   // a ring of dust
		void emitExhaust(const CarVisual& v, const CarSpec& spec, pe::Color color, float amount, float dt, int quality);   // a sick engine
		void emitNitro(const CarVisual& v, const CarSpec& spec, float dt, int quality);   // flames while it burns
		void emitSparkle(pe::Vec3 pos, pe::Vec3 carVel, pe::Color color, int count);      // a pickup bursts
		void emitConfetti(pe::Vec3 pos, pe::Vec3 vel, int count);
		void update(float dt);
		void draw(const pe::Camera& cam, const pe::Texture& tex, float light = 1.0f);

		// Weather (camera-relative volume).
		void drawWeather(const pe::Camera& cam, float dt, bool rain, bool snow, pe::Vec3 carVel, float light = 1.0f);

	private:
		void spawn(const Particle& p);
		std::vector<Particle> parts_;
		struct Drop { pe::Vec3 p; };
		std::vector<Drop> drops_;
		unsigned rng_ = 12345;
		float frand() { rng_ = rng_ * 1664525u + 1013904223u; return (rng_ >> 8) / float(1 << 24); }
		float accum_ = 0;
	};
}
