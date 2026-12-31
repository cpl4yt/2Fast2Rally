#include "core/app.h"
#include "core/settings.h"
#include <pe/render/postProcess.h>
#include <filesystem>
#include <random>

namespace rally {
	namespace {
		pe::App* running = nullptr;
		pe::PostProcess post;
	}

	pe::App& app() { return *running; }
	void setApp(pe::App* a) { running = a; }

	void beginScene() {
		pe::ui::flush();
		const Settings& cfg = settings();
		// Only when it has something to do: straight to the window is cheapest.
		const bool smaller = cfg.renderScale < 0.995f;
		if (!smaller && !cfg.lightingEffects && cfg.antiAliasing != 1) return;
		if (!post.load()) return;
		post.settings.exposure = post.settings.contrast = post.settings.saturation = 1.0f;
		post.settings.vignette = 0.0f;
		post.settings.renderScale = cfg.renderScale;
		post.settings.smoothEdges = cfg.antiAliasing == 1;
		post.settings.samples = cfg.antiAliasing == 2 ? 4 : 0;
		post.settings.hdr = cfg.lightingEffects;
		post.settings.bloom = cfg.lightingEffects ? 0.6f : 0.0f;
		post.begin(app().width(), app().height(), app().config().clearColor);
	}

	void endScene() {
		pe::ui::flush();
		post.end();
	}

	void shutdownScene() { post.unload(); }

	void begin3D(pe::Camera cam) {
		pe::ui::flush();         // the sky, and anything else already behind the scene
		cam.nearPlane = 0.08f;   // the dashboard is close to the eye, the hills are far off
		cam.farPlane = 5000.0f;
		renderer().begin(cam, app().aspect());
	}

	bool fileExists(const std::string& path) {
		std::error_code ec;
		return std::filesystem::is_regular_file(path, ec);
	}

	int randomInt(int lo, int hi) {
		static std::mt19937 rng{ std::random_device{}() };
		return std::uniform_int_distribution<int>(lo, hi)(rng);
	}

	bool loadTexture(pe::Texture& out, const std::string& path, bool repeat) {
		out.destroy();
		return fileExists(path) && out.create(pe::loadImage(path), pe::Filter::Linear, repeat);
	}
}
