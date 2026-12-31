#pragma once
// The running game, for the parts that aren't in the Game class.
#include <pe/core/app.h>
#include <string>
#include "core/maths.h"
#include "core/shapes.h"

namespace rally {
	pe::App& app();
	void setApp(pe::App* running);   // Game's constructor

	inline const pe::Input& inputs() { return app().input(); }
	inline pe::Renderer3D& renderer() { return app().renderer(); }

	// Around a whole 3D picture, its sky included: draws it at the render scale in
	// the settings, with FXAA and the lighting effects if those are on. What comes after is at full size.
	void beginScene();
	void endScene();
	void shutdownScene();   // while the window is still open

	// Everything drawn in 3D from here on is seen from `cam`.
	void begin3D(pe::Camera cam);

	bool fileExists(const std::string& path);
	int randomInt(int lo, int hi);   // both included; for sounds and small variations, not for stages
	// False (and an empty texture) if the file isn't there.
	bool loadTexture(pe::Texture& out, const std::string& path, bool repeat = false);
}
