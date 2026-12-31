#pragma once
#include <functional>
#include <pe/math/types.h>
#include <pe/math/color.h>
#include <pe/gfx/camera.h>
#include <pe/gfx/model.h>
#include <pe/gfx/renderTarget.h>
#include <pe/render/gltfSkinnedModel.h>
#include <array>
#include <deque>
#include <memory>
#include <vector>
#include <string>
#include "game/stage.h"
#include "game/surfaces.h"

namespace rally {
	// Lighting/fog/sky for a weather + time-of-day + environment combination.
	struct Environment {
		pe::Color skyTop, skyHorizon;
		pe::Vec3 sunDir;
		pe::Vec3 sunColor;
		pe::Vec3 ambient;
		pe::Color fogColor;
		float fogDensity;
		float wetness;
		float lampIntensity;   // car lights
		bool precipitation;    // rain or snow falling
		bool snowfall;
		bool night;            // stars, no sun glow
	};
	Environment makeEnvironment(const std::string& env, Weather w, TimeOfDay t);

	// A car's lamps. Each throws a cone with a picture in it (res/textures/light_*.png).
	enum class Beam { Round, Square, Spot, Tail, Count };
	struct CarLights {
		struct Lamp { pe::Vec3 position{ 0.0f }; float strength = 0; Beam beam = Beam::Round; };
		std::array<Lamp, 4> lamps;
		pe::Vec3 ahead{ 0, 0, 1 }, right{ -1, 0, 0 }, up{ 0, 1, 0 };   // tail lamps shine the other way
	};

	// Owns everything needed to draw the world: the lit shader, textures,
	// prop models, and the per-stage banner textures.
	class World {
	public:
		bool init();
		void shutdown();

		// Builds per-stage render data (banners, far hills).
		void setStage(const Stage* stage);
		const Environment& env() const { return env_; }
		void setEnvironment(const Environment& e) { env_ = e; }

		// Uniforms that change per frame.
		void beginFrame(const pe::Camera& cam, const CarLights* lights = nullptr);
		void drawSky(const pe::Camera& cam) const;           // 2D pass, before begin3D()
		void drawClouds(const pe::Camera& cam);              // over the sky and nothing else yet, or after everything solid
		void drawStage(const pe::Camera& cam, float drawDistance);
		void drawWater();
		// Where the car is: the crowd watches it.
		void setCar(pe::Vec3 position) { carPos_ = position; }
		// Birds, drifting leaves, fireflies and the crowd's camera flashes. Late in the frame.
		void drawAmbient(const pe::Camera& cam, float light);

		// Generic lit material helpers for other renderers (car, gantries).
		const pe::Shader& shader() const { return shader_; }
		pe::Material& colorMaterial() { return colorMat_; }
		void setEmissive(float e);
		void setGloss(float g);      // paint and glass: the sky and the sun in them
		void setShadowed(bool on);   // whether what is drawn next takes the sun's shadows
		// This frame's shadow maps, round focus. `others` draws what else casts
		// one. After beginFrame(), and only with the lighting effects on.
		void drawShadows(pe::Vec3 focus, const std::function<void()>& others);
		void setGlow(float g);   // how far past white a lamp goes, with effects on
		void setAlphaCut(float a);
		void setFogDensity(float d);

		const pe::Texture& whiteTexture() const { return white_; }
		const SurfaceTextures& textures() const { return surfaces_; }
		const pe::Texture& gravelTexture() const { return gravel_; }
		const pe::Texture& particleTexture() const { return particle_; }

	private:
		void drawProps(const pe::Camera& cam, float drawDistance);
		pe::Model& propModel(PropKind k);
		void drawPerson(const Prop& p, float now);

		void set(const char* uniform, float value);
		void set(const char* uniform, pe::Vec3 value);

		pe::Shader shader_;
		bool shaderEffects_ = false;   // what shader_ was built with
		bool loadSurface();
		pe::Texture white_{}, grass_{}, gravel_{}, dirt_{}, snow_{}, tarmac_{}, snowRoad_{}, mud_{}, particle_{}, bark_{}, stone_{}, blob_{};
		SurfaceTextures surfaces_;
		pe::Texture beams_;                // the light patterns, one in each quarter
		// These point at the textures and the shader above.
		pe::Material terrainMat_{}, roadMat_[(int)Surface::Count]{}, shoulderMat_{}, plainMat_{}, colorMat_{};

		std::vector<pe::Model> propModels_;
		struct Scenery { pe::Mesh near, far; pe::MeshData farData; };   // far: hardly any triangles
		std::vector<Scenery> scenery_[2];     // trees and rocks, bare and snowy: kSceneryVariants of each kind
		const Scenery& sceneryOf(const Prop& p) const;
		pe::Material foliageMat_{}, grassMat_{}, shadeMat_{};
		pe::Mesh carShade_{};
		// A square of the stage and the props in it.
		struct PropCell {
			pe::Vec2 min{ 0.0f }, max{ 0.0f };
			std::vector<const Prop*> scenery, others;
			pe::Mesh grass, shade;   // tufts on the verges; soft dark where things meet the ground
			pe::Mesh far;                     // all of `scenery` at once, simplified
		};
		std::vector<PropCell> cells_;
		void buildCells();

		const Stage* stage_ = nullptr;
		Environment env_{};
		std::deque<pe::RenderTarget> bannerRT_;   // they can't move once made
		pe::Mesh bannerQuad_{};
		pe::Mesh gantryMesh_{};
		pe::Model gantry_[2];                         // start, finish
		struct Person {
			pe::GltfSkinnedModel model;
			int idle = -1, cheer = -1, skin = -1, face = -1, shirt = -1;
		};
		std::vector<std::unique_ptr<Person>> spectators_, marshals_;
		pe::Vec3 carPos_{ 0.0f };
		std::vector<pe::Vec3> flashes_;               // camera flashes going off this frame
		pe::Mesh hillsMesh_{}, cloudMesh_{};
		bool hillsBuilt_ = false;
		bool ready_ = false;
	};
}
