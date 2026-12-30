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
	};

	class Particles {
	public:
		void clear() { parts_.clear(); }
		// Spawns dust/spray/smoke/exhaust/flames for a car. quality: 0 off, 1 low, 2 high.
		void emitForCar(const CarVisual& v, const CarSpec& spec, float dt, int quality, bool backfire);
		void emitImpact(pe::Vec3 pos, pe::Color c, int count);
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
