#pragma once
#include <pe/math/types.h>
#include <pe/math/color.h>
#include <pe/gfx/camera.h>
#include <pe/gfx/model.h>
#include <pe/gfx/renderTarget.h>
#include <deque>
#include <vector>
#include <string>
#include "game/stage.h"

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
		void beginFrame(const pe::Camera& cam, pe::Vec3 lampPos, pe::Vec3 lampDir, bool lampsOn, float lampScale = 1.0f);
		void drawSky(const pe::Camera& cam) const;           // 2D pass, before begin3D()
		void drawStage(const pe::Camera& cam, float drawDistance);
		void drawWater();

		// Generic lit material helpers for other renderers (car, gantries).
		const pe::Shader& shader() const { return shader_; }
		pe::Material& colorMaterial() { return colorMat_; }
		void setEmissive(float e);
		void setAlphaCut(float a);
		void setFogDensity(float d);

		const pe::Texture& whiteTexture() const { return white_; }
		const pe::Texture& particleTexture() const { return particle_; }

	private:
		void drawProps(const pe::Camera& cam, float drawDistance);
		pe::Model& propModel(PropKind k);

		void set(const char* uniform, float value);
		void set(const char* uniform, pe::Vec3 value);

		pe::Shader shader_;
		pe::Texture white_{}, grass_{}, gravel_{}, dirt_{}, snow_{}, tarmac_{}, snowRoad_{}, mud_{}, particle_{};
		// These point at the textures and the shader above.
		pe::Material terrainMat_{}, roadMat_[(int)Surface::Count]{}, shoulderMat_{}, plainMat_{}, colorMat_{};

		std::vector<pe::Model> propModels_;
		std::vector<float> propScale_;     // normalisation so models are a sensible size
		std::vector<float> propYOffset_;

		const Stage* stage_ = nullptr;
		Environment env_{};
		std::deque<pe::RenderTarget> bannerRT_;   // they can't move once made
		pe::Mesh bannerQuad_{};
		pe::Mesh gantryMesh_{};
		pe::Model spectatorBody_{}, spectatorHead_{};
		pe::Mesh hillsMesh_{};
		bool hillsBuilt_ = false;
		bool ready_ = false;
	};
}
