#include "core/app.h"
#include <filesystem>
#include <random>

namespace rally {
	namespace { pe::App* running = nullptr; }

	pe::App& app() { return *running; }
	void setApp(pe::App* a) { running = a; }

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
