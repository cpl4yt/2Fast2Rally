#include "game/game.h"
#include "core/app.h"
#include "core/input.h"
#include "core/ui.h"
#include "core/anim.h"
#include "core/audio.h"
#include "core/log.h"
#include <pe/input/forceFeedback.h>
#include <pe/input/joystick.h>
#include <pe/net/relayProtocol.h>
#include <cmath>
#include <cstdio>
#include <algorithm>

namespace rally {
	namespace joy = pe::joy;
	namespace ffb = pe::ffb;

	namespace {
		const char* keyName(pe::Key k) {
			static char buf[16];
			if (k == pe::Key::None) return "-";
			if (k >= pe::Key::A && k <= pe::Key::Z) { std::snprintf(buf, sizeof buf, "%c", 'A' + (int)k - (int)pe::Key::A); return buf; }
			if (k == pe::Key::Num0) return "0";
			if (k >= pe::Key::Num1 && k <= pe::Key::Num9) { std::snprintf(buf, sizeof buf, "%d", (int)k - (int)pe::Key::Num1 + 1); return buf; }
			if (k >= pe::Key::F1 && k <= pe::Key::F12) { std::snprintf(buf, sizeof buf, "F%d", (int)k - (int)pe::Key::F1 + 1); return buf; }
			switch (k) {
			case pe::Key::Space: return "Space"; case pe::Key::Escape: return "Esc"; case pe::Key::Enter: return "Enter";
			case pe::Key::Tab: return "Tab"; case pe::Key::Backspace: return "Backspace"; case pe::Key::Up: return "Up";
			case pe::Key::Down: return "Down"; case pe::Key::Left: return "Left"; case pe::Key::Right: return "Right";
			case pe::Key::LeftShift: return "LShift"; case pe::Key::RightShift: return "RShift";
			case pe::Key::LeftCtrl: return "LCtrl"; case pe::Key::RightCtrl: return "RCtrl";
			case pe::Key::LeftAlt: return "LAlt"; case pe::Key::RightAlt: return "RAlt";
			case pe::Key::Comma: return ","; case pe::Key::Period: return "."; case pe::Key::Slash: return "/";
			case pe::Key::Semicolon: return ";"; case pe::Key::Apostrophe: return "'"; case pe::Key::Minus: return "-";
			case pe::Key::Equals: return "="; case pe::Key::LeftBracket: return "["; case pe::Key::RightBracket: return "]";
			case pe::Key::Backslash: return "\\"; case pe::Key::Grave: return "`";
			default: std::snprintf(buf, sizeof buf, "Key %d", (int)k); return buf;
			}
		}
		const char* padName(pe::PadButton b) {
			switch (b) {
			case pe::PadButton::None: return "-";
			case pe::PadButton::DpadUp: return "D-Up"; case pe::PadButton::DpadRight: return "D-Right";
			case pe::PadButton::DpadDown: return "D-Down"; case pe::PadButton::DpadLeft: return "D-Left";
			case pe::PadButton::North: return "Y / Tri"; case pe::PadButton::East: return "B / Circle";
			case pe::PadButton::South: return "A / Cross"; case pe::PadButton::West: return "X / Square";
			case pe::PadButton::LeftShoulder: return "LB"; case pe::PadButton::LeftTrigger: return "LT";
			case pe::PadButton::RightShoulder: return "RB"; case pe::PadButton::RightTrigger: return "RT";
			case pe::PadButton::Back: return "Back"; case pe::PadButton::Guide: return "Guide";
			case pe::PadButton::Start: return "Start"; case pe::PadButton::LeftStick: return "LS";
			case pe::PadButton::RightStick: return "RS";
			default: { static char b2[16]; std::snprintf(b2, sizeof b2, "Btn %d", (int)b); return b2; }
			}
		}
		std::string axisName(const AxisBinding& a) {
			if (a.axis < 0) return "-";
			char buf[48];
			std::snprintf(buf, sizeof buf, "Axis %d%s%s", a.axis, a.invert ? " (inv)" : "", a.mode == 1 ? " pedal" : "");
			return buf;
		}

		std::vector<std::string> weatherNames() { return { "Clear", "Overcast", "Rain" }; }
		std::vector<std::string> timeNames() { return { "Day", "Dusk", "Night" }; }
	}

	// ------------------------------------------------------------------
	// Background: the selected car on a turntable.
	// ------------------------------------------------------------------
	void Game::drawMenuBackground(float dt) {
		if (!menuGround_) menuGround_.upload(pe::MeshData::plane(80, 80, 32));
		menuSpin_ += dt * 0.25f;
		Environment env = makeEnvironment("forest", Weather::Clear, TimeOfDay::Dusk);
		env.fogDensity = 0.012f;
		env.lampIntensity = 1.0f;
		world_.setEnvironment(env);

		pe::Camera cam{};
		float r = 7.2f;
		cam.position = { std::sin(menuSpin_) * r, 2.1f, std::cos(menuSpin_) * r };
		cam.target = { 0, 0.55f, 0 };
		cam.up = { 0, 1, 0 };
		cam.fovY = 40;
		// Shift the car to the right of the screen so menus sit on the left.
		pe::Vec3 fwd = maths::unit(cam.target - cam.position);
		pe::Vec3 right = glm::cross(fwd, pe::Vec3{ 0, 1, 0 });
		cam.position = cam.position - right * 2.6f;
		cam.target = cam.target - right * 2.6f;

		// A newly chosen car drops onto the turntable and bounces on its springs.
		if (menuCar_ != menuCarRender_.spec().name) { menuCar_ = menuCarRender_.spec().name; menuCarAge_ = 0; }
		menuCarAge_ += std::min(dt, 0.05f);
		const float fall = std::max(0.0f, 0.9f - 4.9f * menuCarAge_ * menuCarAge_), landed = menuCarAge_ - 0.43f;
		const float bounce = -0.09f * anim::ring(landed, 13.0f, 4.5f), beat = (float)pe::Window::time();
		cam.position.y += 0.08f * std::sin(beat * 0.5f);

		menuVisual_ = CarVisual{};
		menuVisual_.position = { 0, menuCarRender_.spec().wheelRadius + menuCarRender_.spec().restLength - menuCarRender_.spec().mountY - 0.06f, 0 };
		menuVisual_.position.y += fall + bounce;
		menuVisual_.rotation = maths::euler(0.02f * anim::ring(landed, 11.0f, 4.0f), 0, 0.0012f * std::sin(beat * 40.0f));
		for (int i = 0; i < 4; ++i) menuVisual_.wheelOffset[i] = menuCarRender_.spec().restLength - 0.06f + bounce + (landed < 0 ? 0.06f : 0.0f);
		menuVisual_.dirt = 0.15f;
		menuVisual_.steerInput = 0.6f * std::sin(beat * 0.6f);
		menuVisual_.steerAngle = 0.5f * menuVisual_.steerInput;

		const CarLights lights = menuCarRender_.lights(menuVisual_);
		world_.beginFrame(cam, &lights);
		beginScene();
		world_.drawSky(cam);
		begin3D(cam);
		pe::Material& m = world_.colorMaterial();
		world_.drawClouds(cam);
		m.texture = &world_.gravelTexture();
		m.color = pe::Color{ 215, 200, 185, 255 };
		renderer().draw(menuGround_, pe::Mat4(1.0f), m);
		menuCarRender_.draw(world_, menuVisual_, dt, true, CarView::Exterior);
		world_.drawAmbient(cam, 0.8f);
		menuCarRender_.drawGlow(world_, menuVisual_, cam);
		endScene();
		// Darken the left side for menu legibility.
		const pe::Vec2 screen = pe::ui::screenSize();
		shapes::gradientH({ 0, 0, screen.x * 0.62f, screen.y }, pe::Color{ 10, 11, 14, 235 }, pe::Color{ 10, 11, 14, 0 });
	}

	// ------------------------------------------------------------------
	void Game::screenMainMenu() {
		float s = ui::s();
		int H = pe::ui::screenSize().y;
		float x = 90 * s, y = H * 0.12f;
		if (logo_) {
			// Logo (res/logo.png): fit into a 270x270 box at the top left.
			y = H * 0.03f;
			float sc = std::min(460 * s / logo_.width(), 270 * s / logo_.height());
			pe::ui::canvas().image(logo_, { x + 95 * s, y + 5 * s * std::sin((float)pe::Window::time() * 1.6f), logo_.width() * sc, logo_.height() * sc });
			y += logo_.height() * sc + 6 * s;
			ui::text("Co-op rally: one drives, one navigates.", x + 6 * s, y, 28 * s, ui::kText);
			y += 46 * s;
		}
		else {
			ui::text("2FAST2RALLY", x, y, 110 * s, ui::kAccent, ui::Left, true);
			ui::text("Co-op rally: one drives, one navigates.", x + 6 * s, y + 120 * s, 30 * s, ui::kText);
			y += 200 * s;
		}
		float bw = 460 * s, bh = 56 * s, gap = 10 * s;
		if (ui::button({ x, y, bw, bh }, "Career (garage)")) openCareer();
		y += bh + gap;
		if (ui::button({ x, y, bw, bh }, "Solo")) openScreen(Screen::SoloSetup);
		y += bh + gap;
		if (ui::button({ x, y, bw, bh }, "Arcade")) openScreen(Screen::Arcade);
		y += bh + gap;
		if (ui::button({ x, y, bw, bh }, "Host Co-op")) { joinStatus_.clear(); openScreen(Screen::HostMenu); }
		y += bh + gap;
		if (ui::button({ x, y, bw, bh }, "Join Co-op")) openJoinMenu();
		y += bh + gap;
		if (ui::button({ x, y, bw * 0.49f, bh }, "Leaderboards")) { boardStage_ = stageIndex_; openScreen(Screen::Leaderboard); }
		if (ui::button({ x + bw * 0.51f, y, bw * 0.49f, bh }, "Stage Editor")) editorOpen(stageIndex_);
		y += bh + gap;
		if (ui::button({ x, y, bw, bh }, "Settings")) { settingsReturn_ = Screen::MainMenu; openScreen(Screen::Settings); }
		y += bh + gap;
		if (ui::button({ x, y, bw * 0.49f, bh }, "How to Play")) openScreen(Screen::HowToPlay);
		if (ui::button({ x + bw * 0.51f, y, bw * 0.49f, bh }, "Credits")) openScreen(Screen::Credits);
		y += bh + gap;
		if (ui::button({ x, y, bw, bh }, "Quit")) quit();
		ui::text(std::string("v") + PE_GAME_VERSION + "  |  F11 fullscreen", x, H - 50 * s, 20 * s, ui::kTextDim);
	}

	void Game::screenSoloSetup() {
		float s = ui::s();
		int H = pe::ui::screenSize().y;
		float x = 90 * s, y = H * 0.1f, w = 640 * s, h = 56 * s, g = 12 * s;
		ui::text("SOLO", x, y, 70 * s, ui::kAccent, ui::Left, true);
		y += 100 * s;
		std::vector<std::string> stages, carNames;
		for (auto& d : stageDefs_) stages.push_back(d.name);
		for (auto& c : cars_) carNames.push_back(c.name);
		int mode = soloRally_ ? 1 : 0;
		if (ui::choice({ x, y, w, h }, "Mode", mode, { "Single stage", "Rally event" })) soloRally_ = mode == 1;
		y += h + g;
		if (!soloRally_) ui::choice({ x, y, w, h }, "Stage", stageIndex_, stages);
		else {
			std::vector<std::string> evs;
			for (size_t i = 0; i < eventNames_.size(); ++i) evs.push_back(eventNames_[i] + " (" + std::to_string(eventStages_[i].size()) + " stages)");
			ui::choice({ x, y, w, h }, "Event", soloEvent_, evs);
			if (soloEvent_ < (int)eventStages_.size() && !eventStages_[soloEvent_].empty()) stageIndex_ = eventStages_[soloEvent_][0];
		}
		y += h + g;
		if (ui::choice({ x, y, w, h }, "Car", carIndex_, carNames)) menuCarRender_.build(cars_[carIndex_]);
		y += h + g;
		int wi = (int)weather_, ti = (int)timeOfDay_;
		if (ui::choice({ x, y, w, h }, "Weather", wi, weatherNames())) weather_ = (Weather)wi;
		y += h + g;
		if (ui::choice({ x, y, w, h }, "Time of day", ti, timeNames())) timeOfDay_ = (TimeOfDay)ti;
		y += h + g;
		int role = soloAsNavigator_ ? 1 : 0;
		if (ui::choice({ x, y, w, h }, "Role", role, { "Driver (AI co-driver)", "Navigator (AI driver)" })) soloAsNavigator_ = role == 1;
		y += h + g;
		ui::choice({ x, y, w, h }, "Transmission", settings().transmission, { "Automatic", "Sequential", "H-pattern + clutch" }); y += h + g * 2;

		if (!stageDefs_.empty()) {
			const StageDef& d = stageDefs_[std::clamp(stageIndex_, 0, (int)stageDefs_.size() - 1)];
			ui::text(d.description, x, y, 22 * s, ui::kTextDim);
			const auto& top = leaderboard_.top(d.id);
			std::string best = top.empty() ? "No time set yet" : "Best: " + ui::formatTime(top.front().time) + "  (" + top.front().driver + " / " + top.front().navigator + ")";
			ui::text(best, x, y + 30 * s, 22 * s, ui::kAccent);
			y += 80 * s;
		}
		if (!cars_.empty()) ui::text(cars_[carIndex_].description, x, y - 14 * s, 20 * s, ui::kTextDim);
		y += 24 * s;
		if (ui::button({ x, y, w * 0.6f, 66 * s }, soloRally_ ? "START RALLY" : "START STAGE")) {
			rally_ = RallyState{};
			int first = stageIndex_;
			if (soloRally_) { startRally(soloEvent_); first = rally_.stageAt(0); }
			startStage(first, carIndex_, weather_, timeOfDay_, soloAsNavigator_ ? Role::Navigator : Role::Driver, false);
			return;
		}
		if (ui::button({ x + w * 0.64f, y, w * 0.36f, 66 * s }, "Back") || ui::back()) openScreen(Screen::MainMenu);
	}

	// Starts the lobby's stage, or the current rally stage when a rally is running.
	void Game::hostStartStage() {
		if (lobby_.rally && !rally_.active) startRally(lobby_.event);
		if (!lobby_.rally) rally_ = RallyState{};
		int stage = rally_.active ? rally_.stageAt(rally_.index) : lobby_.stage;
		nlohmann::json j = { {"stage", stage}, {"car", lobby_.car}, {"weather", lobby_.weather},
			{"timeOfDay", lobby_.timeOfDay}, {"driverIsHost", lobby_.driverIsHost},
			{"rally", rally_.active}, {"rallyIndex", rally_.index}, {"rallyCount", rally_.count}, {"rallyTotal", rally_.total},
			{"rallyEvent", rally_.event} };
		session_.sendStart(j);
		startStage(stage, lobby_.car, (Weather)lobby_.weather, (TimeOfDay)lobby_.timeOfDay,
			lobby_.driverIsHost ? Role::Driver : Role::Navigator, true);
	}

	void Game::screenLobby() {
		float s = ui::s();
		int H = pe::ui::screenSize().y;
		bool host = session_.isHost();
		float x = 90 * s, y = H * 0.08f, w = 680 * s, h = 54 * s, g = 10 * s;
		ui::text("CO-OP LOBBY", x, y, 70 * s, ui::kAccent, ui::Left, true);
		y += 96 * s;

		std::string hostN = lobby_.hostName, clientN = lobby_.clientConnected ? lobby_.clientName : "(waiting...)";
		std::string driverN = lobby_.driverIsHost ? hostN : clientN;
		std::string navN = lobby_.driverIsHost ? clientN : hostN;
		ui::panel({ x, y, w, 120 * s });
		ui::text("DRIVER", x + 20 * s, y + 18 * s, 22 * s, ui::kTextDim);
		ui::text(driverN, x + 20 * s, y + 46 * s, 34 * s, ui::kText);
		ui::text("NAVIGATOR", x + w * 0.52f, y + 18 * s, 22 * s, ui::kTextDim);
		ui::text(navN, x + w * 0.52f, y + 46 * s, 34 * s, ui::kText);
		bool hostReady = lobby_.hostReady, clientReady = lobby_.clientReady;
		ui::text(lobby_.driverIsHost ? (hostReady ? "READY" : "not ready") : (clientReady ? "READY" : "not ready"), x + 20 * s, y + 88 * s, 20 * s, (lobby_.driverIsHost ? hostReady : clientReady) ? ui::kGood : ui::kTextDim);
		ui::text(lobby_.driverIsHost ? (clientReady ? "READY" : "not ready") : (hostReady ? "READY" : "not ready"), x + w * 0.52f, y + 88 * s, 20 * s, (lobby_.driverIsHost ? clientReady : hostReady) ? ui::kGood : ui::kTextDim);
		y += 136 * s;

		std::vector<std::string> stages, carNames;
		for (auto& d : stageDefs_) stages.push_back(d.name);
		for (auto& c : cars_) carNames.push_back(c.name);
		if (host) {
			bool changed = false;
			{
				int mode = lobby_.rally ? 1 : 0;
				if (ui::choice({ x, y, w, h }, "Mode", mode, { "Single stage", "Rally event" })) { lobby_.rally = mode == 1; changed = true; }
				y += h + g;
			}
			if (!lobby_.rally) { changed |= ui::choice({ x, y, w, h }, "Stage", lobby_.stage, stages); y += h + g; }
			else {
				std::vector<std::string> evs;
				for (size_t i = 0; i < eventNames_.size(); ++i) evs.push_back(eventNames_[i] + " (" + std::to_string(eventStages_[i].size()) + " stages)");
				changed |= ui::choice({ x, y, w, h }, "Event", lobby_.event, evs); y += h + g;
			}
			if (ui::choice({ x, y, w, h }, "Car", lobby_.car, carNames)) { changed = true; menuCarRender_.build(cars_[lobby_.car]); }
			y += h + g;
			changed |= ui::choice({ x, y, w, h }, "Weather", lobby_.weather, weatherNames()); y += h + g;
			changed |= ui::choice({ x, y, w, h }, "Time of day", lobby_.timeOfDay, timeNames()); y += h + g;
			if (ui::button({ x, y, w, h }, "Swap Driver / Navigator")) { lobby_.driverIsHost = !lobby_.driverIsHost; changed = true; }
			y += h + g;
			if (changed) { lobby_.hostReady = false; lobby_.clientReady = false; lobbyChanged(); }
		}
		else {
			auto line = [&](const std::string& a, const std::string& b) {
				ui::text(a, x + 16 * s, y + 12 * s, 24 * s, ui::kTextDim);
				ui::text(b, x + w - 16 * s, y + 12 * s, 24 * s, ui::kText, ui::Right);
				y += h + g;
			};
			if (lobby_.rally) line("Rally event", lobby_.event < (int)eventNames_.size() ? eventNames_[lobby_.event] : "?");
			else line("Stage", lobby_.stage < (int)stages.size() ? stages[lobby_.stage] : "?");
			line("Car", lobby_.car < (int)carNames.size() ? carNames[lobby_.car] : "?");
			line("Weather", weatherNames()[std::clamp(lobby_.weather, 0, 2)]);
			line("Time of day", timeNames()[std::clamp(lobby_.timeOfDay, 0, 2)]);
			line("Mode", lobby_.rally ? "Rally event" : "Single stage");
			ui::text("The host picks the stage, car and roles.", x + 16 * s, y + 8 * s, 20 * s, ui::kTextDim);
			y += h + g;
		}

		bool& myReady = host ? lobby_.hostReady : lobby_.clientReady;
		bool before = myReady;
		// The host has a second button here: share the code, or send the partner away.
		bool canKick = host && lobby_.clientConnected, canCopy = host && !canKick && !session_.roomCode().empty();
		ui::toggle({ x, y, canKick || canCopy ? w * 0.6f : w, h }, "I'm ready", myReady);
		if (canKick && ui::button({ x + w * 0.64f, y, w * 0.36f, h }, "Remove partner")) session_.kickPartner("The host removed you from the rally.");
		if (canCopy && ui::button({ x + w * 0.64f, y, w * 0.36f, h }, "Copy code")) pe::Window::setClipboardText(pe::relay::prettyCode(session_.roomCode()));
		if (myReady != before) {
			if (host) lobbyChanged();
			else session_.sendLobbyRequest({ {"ready", myReady} });
		}
		y += h + g * 2;

		if (host) {
			bool canStart = lobby_.clientConnected && lobby_.hostReady && lobby_.clientReady;
			if (ui::button({ x, y, w * 0.6f, 66 * s }, "START STAGE", canStart) || (auto_.netHost && canStart)) { hostStartStage(); return; }
			if (!lobby_.clientConnected || !relayLost_.empty()) drawJoinHelp(x, y + 80 * s);
		}
		else ui::text(lobby_.hostReady && lobby_.clientReady ? "Waiting for host to start..." : "Get ready!", x, y + 20 * s, 24 * s, ui::kTextDim);
		if (ui::button({ x + w * 0.64f, y, w * 0.36f, 66 * s }, "Leave") || ui::back()) {
			lobby_ = LobbyState{};
			openScreen(Screen::MainMenu);
			return;
		}
		if (session_.partnerConnected()) {
			ui::text("Ping " + session_.pingText(), x, H - 50 * s, 20 * s, ui::kTextDim);
		}
	}

	// ------------------------------------------------------------------
	void Game::screenSettings() {
		Settings& cfg = settings();
		float s = ui::s();
		int H = pe::ui::screenSize().y;
		float x = 70 * s, y = H * 0.06f, w = 760 * s, h = 46 * s, g = 8 * s;
		pe::ui::canvas().rect({ 0, 0, pe::ui::screenSize().x, (float)H }, pe::Color{ 10, 11, 14, 190 });
		ui::text("SETTINGS", x, y, 64 * s, ui::kAccent, ui::Left, true);
		y += 86 * s;
		const char* tabs[] = { "Graphics", "Audio", "Controls", "Gameplay" };
		float tw = (w - 30 * s) / 4;
		for (int i = 0; i < 4; ++i) {
			pe::Rect r = { x + i * (tw + 10 * s), y, tw, h };
			if (ui::button(r, tabs[i])) { settingsTab_ = i; rebindAction_ = -1; }
			if (settingsTab_ == i) pe::ui::canvas().rect(shapes::pixels(r.x, r.y + r.height - 4 * s, r.width, 4 * s), ui::kAccent);
		}
		y += h + 20 * s;

		bool video = false;
		switch (settingsTab_) {
		case 0: {
			// What it costs on the left, the window and the camera on the right.
			const float x2 = x + w + 50 * s, w2 = std::min(w, pe::ui::screenSize().x - x2 - 40 * s);
			float y2 = y;
			int preset = cfg.preset();
			const bool custom = preset == Settings::kPresets;
			std::vector<std::string> presets = { "Low", "Medium", "High", "Ultra" };
			if (custom) presets.push_back("Custom");
			if (ui::choice({ x, y, w, h }, "Quality", preset, presets) && preset < Settings::kPresets) cfg.applyPreset(preset);
			y += h + g;
			if (ui::slider({ x, y, w, h }, "Render scale", cfg.renderScale, 0.5f, 1.0f)) cfg.renderScale = std::round(cfg.renderScale * 20.0f) / 20.0f;
			y += h + g;
			ui::choice({ x, y, w, h }, "Anti-aliasing", cfg.antiAliasing, { "Off", "FXAA", "4x MSAA" }); y += h + g;
			ui::toggle({ x, y, w, h }, "Lighting effects", cfg.lightingEffects); y += h + g;
			if (ui::slider({ x, y, w, h }, "Draw distance", cfg.drawDistance, 200, 900, "%.0f m", 1.0f)) cfg.drawDistance = std::round(cfg.drawDistance / 10.0f) * 10.0f;
			y += h + g;
			ui::choice({ x, y, w, h }, "Trees", cfg.treeDetail, { "Low", "Medium", "High", "Ultra" }); y += h + g;
			ui::choice({ x, y, w, h }, "Spectators", cfg.crowdDetail, { "Off", "Nearby", "All" }); y += h + g;
			ui::choice({ x, y, w, h }, "Particles", cfg.particleQuality, { "Off", "Low", "High" }); y += h + g;
			ui::toggle({ x, y, w, h }, "Birds, leaves and fireflies", cfg.ambientLife); y += h + g;
			// MSAA belongs to the window, which is made once.
			// With effects or a smaller picture, MSAA is that picture's: no restart.
			if ((cfg.antiAliasing == 2) != config_.msaa && !cfg.lightingEffects && cfg.renderScale >= 0.995f) ui::text("Restart the game to turn 4x MSAA " + std::string(config_.msaa ? "off" : "on"), x, y + 4 * s, 20 * s, ui::kAccent);

			video |= ui::toggle({ x2, y2, w2, h }, "Fullscreen (F11)", cfg.fullscreen); y2 += h + g;
			{
				static const int sizes[][2] = { { 1280, 720 }, { 1366, 768 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 } };
				std::vector<std::string> names;
				int size = (int)std::size(sizes);
				for (int i = 0; i < (int)std::size(sizes); ++i) {
					names.push_back(std::to_string(sizes[i][0]) + " x " + std::to_string(sizes[i][1]));
					if (sizes[i][0] == cfg.windowW && sizes[i][1] == cfg.windowH) size = i;
				}
				if (size == (int)std::size(sizes)) names.push_back(std::to_string(cfg.windowW) + " x " + std::to_string(cfg.windowH));
				if (ui::choice({ x2, y2, w2, h }, "Window size", size, names) && size < (int)std::size(sizes)) { cfg.windowW = sizes[size][0]; cfg.windowH = sizes[size][1]; video = true; }
				y2 += h + g;
			}
			video |= ui::toggle({ x2, y2, w2, h }, "V-Sync", cfg.vsync); y2 += h + g;
			{
				static const int limits[] = { 0, 30, 45, 60, 90, 120, 144 };
				int limit = 0;
				for (int i = 0; i < (int)std::size(limits); ++i) if (limits[i] == cfg.fpsLimit) limit = i;
				if (ui::choice({ x2, y2, w2, h }, "FPS limit", limit, { "Off", "30", "45", "60", "90", "120", "144" })) { cfg.fpsLimit = limits[limit]; video = true; }
				y2 += h + g;
			}
			ui::toggle({ x2, y2, w2, h }, "Show FPS", cfg.showFps); y2 += h + g;
			ui::slider({ x2, y2, w2, h }, "Field of view", cfg.fov, 55, 100, "%.0f", 1.0f); y2 += h + g;
			{
				// Cockpit camera, shown in cm.
				float hcm = cfg.seatHeight * 100.0f, fcm = cfg.seatForward * 100.0f;
				ui::slider({ x2, y2, w2, h }, "Seat height", hcm, -15, 15, "%+.0f cm", 1.0f); y2 += h + g;
				ui::slider({ x2, y2, w2, h }, "Seat forward", fcm, -20, 15, "%+.0f cm", 1.0f); y2 += h + g;
				cfg.seatHeight = hcm * 0.01f; cfg.seatForward = fcm * 0.01f;
			}
			ui::slider({ x2, y2, w2, h }, "In-car head movement", cfg.headMovement, 0, 1); y2 += h + g;
			break;
		}
		case 1: {
			if (ui::slider({ x, y, w, h }, "Master volume", cfg.masterVolume, 0, 1)) audio::setMaster(cfg.masterVolume);
			y += h + g;
			ui::slider({ x, y, w, h }, "Engine", cfg.engineVolume, 0, 1); y += h + g;
			ui::slider({ x, y, w, h }, "Effects (surface, wind, impacts)", cfg.effectsVolume, 0, 1); y += h + g;
			ui::slider({ x, y, w, h }, "Co-driver voice", cfg.voiceVolume, 0, 1); y += h + g;
			ui::slider({ x, y, w, h }, "Menu music", cfg.musicVolume, 0, 1); y += h + g;
			if (ui::button({ x, y, w * 0.5f, h }, "Test voice")) voice_.say({ "left", "4", "tightens", "into", "right", "2", "dontcut" }, true);
			y += h + g;
			break;
		}
		case 2: {
			// Rebinding capture.
			if (rebindAction_ >= 0) {
				if (rebindKind_ == 3) {
					AxisBinding b;
					if (input::pollAxisCapture(b)) {
						AxisBinding* target = rebindAxis_ == 0 ? &cfg.steerAxis : rebindAxis_ == 1 ? &cfg.throttleAxis : rebindAxis_ == 2 ? &cfg.brakeAxis : &cfg.clutchAxis;
						*target = b;
						rebindAction_ = -1;
					}
					if (inputs().pressed(pe::Key::Escape)) rebindAction_ = -1;
				}
				else if (rebindKind_ == 2) {
					// Gamepad button or any wheel/shifter button (DirectInput).
					pe::PadButton b = input::pollAnyPadButton();
					int jb = input::pollAnyJoyButton();
					if (b != pe::PadButton::None) { cfg.pad[rebindAction_] = b; cfg.joy[rebindAction_] = 0; rebindAction_ = -1; }
					else if (jb > 0) { cfg.joy[rebindAction_] = jb; cfg.pad[rebindAction_] = pe::PadButton::None; rebindAction_ = -1; }
					else if (inputs().pressed(pe::Key::Delete)) { cfg.pad[rebindAction_] = pe::PadButton::None; cfg.joy[rebindAction_] = 0; rebindAction_ = -1; }
					else if (inputs().pressed(pe::Key::Escape)) rebindAction_ = -1;
				}
				else {
					pe::Key k = input::pollAnyKey();
					if (k != pe::Key::None) {
						if (k == pe::Key::Delete) k = pe::Key::None;
						(rebindKind_ == 0 ? cfg.keys : cfg.keysAlt)[rebindAction_] = k;
						rebindAction_ = -1;
					}
				}
			}
			float rowH = 34 * s;
			float c1 = x + w * 0.42f, cw = w * 0.19f;
			ui::text("Action", x, y, 20 * s, ui::kTextDim);
			ui::text("Key", c1, y, 20 * s, ui::kTextDim);
			ui::text("Alt key", c1 + cw + 6 * s, y, 20 * s, ui::kTextDim);
			ui::text("Gamepad", c1 + 2 * (cw + 6 * s), y, 20 * s, ui::kTextDim);
			y += 28 * s;
			// As tall as fits above the Save button.
			const float actionH = std::min(rowH, (H - 108 * s - y) / (int)Action::Count);
			for (int a = 0; a < (int)Action::Count; ++a) {
				ui::text(actionName((Action)a), x, y + 3 * s, 20 * s, ui::kText);
				for (int kind = 0; kind < 3; ++kind) {
					pe::Rect r = { c1 + kind * (cw + 6 * s), y, cw, actionH - 4 * s };
					bool waiting = rebindAction_ == a && rebindKind_ == kind;
					std::string label = waiting ? "press..." : kind == 0 ? keyName(cfg.keys[a]) : kind == 1 ? keyName(cfg.keysAlt[a]) : (cfg.joy[a] > 0 ? input::joyButtonName(cfg.joy[a]) : padName(cfg.pad[a]));
					if (ui::button(r, label)) { rebindAction_ = a; rebindKind_ = kind; }
				}
				y += actionH;
			}
			// --- Right column: gamepad / wheel ---
			float x2 = x + w + 50 * s;
			float w2 = std::min(w, pe::ui::screenSize().x - x2 - 40 * s);
			float y2 = H * 0.06f + 86 * s + h + 20 * s;
			float c2 = x2 + w2 * 0.36f, cw2 = w2 * 0.2f;
			std::string pad = inputs().padConnected() ? "Gamepad: connected" : "Gamepad: none";
			ui::text(pad, x2, y2, 20 * s, ui::kTextDim); y2 += 26 * s;
			for (int d = 0; d < joy::deviceCount(); ++d) { ui::text("Dev" + std::to_string(d + 1) + ": " + joy::deviceName(d), x2, y2, 18 * s, ui::kTextDim); y2 += 22 * s; }
			if (joy::deviceCount() == 0) { ui::text("No wheels / pedals / shifters found (plug in, then restart)", x2, y2, 18 * s, ui::kTextDim); y2 += 22 * s; }
			y2 += 4 * s;
			const char* axisLabels[] = { "Steering axis", "Throttle axis", "Brake axis", "Clutch axis" };
			AxisBinding* axes[] = { &cfg.steerAxis, &cfg.throttleAxis, &cfg.brakeAxis, &cfg.clutchAxis };
			for (int i = 0; i < 4; ++i) {
				ui::text(axisLabels[i], x2, y2 + 6 * s, 21 * s, ui::kText);
				bool waiting = rebindAction_ == 100 + i;
				if (ui::button({ c2, y2, cw2 * 1.4f, rowH - 4 * s }, waiting ? "move it..." : axisName(*axes[i]))) {
					rebindAction_ = 100 + i; rebindKind_ = 3; rebindAxis_ = i; input::beginAxisCapture();
				}
				if (ui::button({ c2 + cw2 * 1.5f, y2, cw2 * 0.7f, rowH - 4 * s }, axes[i]->invert ? "Inverted" : "Invert")) axes[i]->invert = !axes[i]->invert;
				if (ui::button({ c2 + cw2 * 2.3f, y2, cw2 * 0.85f, rowH - 4 * s }, axes[i]->mode == 0 ? "Centered" : "Pedal")) axes[i]->mode = axes[i]->mode == 0 ? 1 : 0;
				y2 += rowH;
			}
			y2 += 6 * s;
			ui::slider({ x2, y2, w2, h * 0.85f }, "Steering deadzone", cfg.steerDeadzone, 0, 0.3f); y2 += h;
			ui::slider({ x2, y2, w2, h * 0.85f }, "Steering linearity", cfg.steerLinearity, 1, 2.5f, "%.2f", 1.0f); y2 += h;
			ui::slider({ x2, y2, w2, h * 0.85f }, "Keyboard steering speed", cfg.keyboardSteerSpeed, 1, 8, "%.1f", 1.0f); y2 += h;
			if (ui::slider({ x2, y2, w2, h * 0.85f }, "Wheel rotation (match your wheel)", cfg.wheelRotation, 180, 1080, "%.0f deg", 1.0f)) cfg.wheelRotation = std::round(cfg.wheelRotation / 10.0f) * 10.0f;
			y2 += h + 8 * s;
			ui::text(ffb::wheelAvailable() ? std::string("Force feedback: ") + ffb::wheelName() : "Force feedback: no FFB wheel found", x2, y2, 20 * s, ffb::wheelAvailable() ? ui::kGood : ui::kTextDim);
			y2 += 30 * s;
			ui::slider({ x2, y2, w2, h * 0.85f }, "Force feedback strength", cfg.ffbStrength, 0, 1); y2 += h;
			ui::toggle({ x2, y2, w2, h * 0.85f }, "Invert force feedback", cfg.ffbInvert); y2 += h;
			ui::toggle({ x2, y2, w2, h * 0.85f }, "Gamepad rumble", cfg.rumble); y2 += h;
			if (ui::button({ x2, y2, w2 * 0.45f, h * 0.85f }, "Reset controls")) cfg.resetControls();
			break;
		}
		case 3: {
			ui::textField({ x, y, w, h }, "Player name", cfg.playerName, 20); y += h + g;
			ui::toggle({ x, y, w, h }, "Show speed in mph", cfg.useMph); y += h + g;
			ui::choice({ x, y, w, h }, "Transmission", cfg.transmission, { "Automatic", "Sequential (Q/E)", "H-pattern + clutch" }); y += h + g;
			ui::toggle({ x, y, w, h }, "ABS", cfg.abs); y += h + g;
			ui::toggle({ x, y, w, h }, "Traction control", cfg.tcs); y += h + g;
			ui::toggle({ x, y, w, h }, "Anti-flip assist", cfg.antiFlip); y += h + g;
			ui::choice({ x, y, w, h }, "Damage", cfg.damage, { "Off", "Looks only", "Full" }); y += h + g;
			ui::toggle({ x, y, w, h }, "AI co-driver voice", cfg.aiCodriverVoice); y += h + g;
			ui::choice({ x, y, w, h }, "Default camera", cfg.defaultCamera, { "Chase", "Near chase", "Bonnet", "Cockpit" }); y += h + g;
			break;
		}
		}
		if (video) applyVideoSettings();

		float by = H - 100 * s;
		if (ui::button({ x, by, 300 * s, 60 * s }, "Save & Back") || (ui::back() && rebindAction_ < 0)) {
			cfg.save(kSettingsPath);
			cfg.manualGearbox = cfg.transmission != 0;
			openScreen(settingsReturn_ == Screen::Stage ? Screen::MainMenu : settingsReturn_);
		}
	}

	void Game::screenLeaderboard() {
		float s = ui::s();
		int H = pe::ui::screenSize().y;
		float x = 90 * s, y = H * 0.08f, w = 1000 * s;
		ui::text("LEADERBOARDS", x, y, 70 * s, ui::kAccent, ui::Left, true);
		y += 100 * s;
		std::vector<std::string> stages;
		for (auto& d : stageDefs_) stages.push_back(d.name);
		ui::choice({ x + w * 0.62f, y, w * 0.38f, 54 * s }, "Board", boardKind_, { "Rally times", "Arcade scores" });
		const bool arcade = boardKind_ == 1;
		if (!arcade) for (auto& e : eventNames_) stages.push_back("Rally: " + e);
		boardStage_ = std::clamp(boardStage_, 0, std::max(0, (int)stages.size() - 1));
		ui::choice({ x, y, w * 0.6f, 54 * s }, "Stage", boardStage_, stages);
		y += 74 * s;
		if (!stageDefs_.empty()) {
			bool rallyBoard = boardStage_ >= (int)stageDefs_.size();
			const auto& top = leaderboard_.top(arcade ? arcadeBoardId(boardStage_) : rallyBoard ? rallyBoardId(boardStage_ - (int)stageDefs_.size()) : stageDefs_[std::clamp(boardStage_, 0, (int)stageDefs_.size() - 1)].id);
			float cols[] = { 0, 60, 230, 430, 630, 860 };
			const char* heads[] = { "#", arcade ? "Score" : "Time", "Driver", arcade ? "Difficulty" : "Navigator", "Car", "Date" };
			for (int i = 0; i < 6; ++i) ui::text(heads[i], x + cols[i] * s, y, 22 * s, ui::kTextDim);
			y += 36 * s;
			if (top.empty()) ui::text(arcade ? "No scores yet - go set one!" : "No times yet - go set one!", x, y, 26 * s, ui::kText);
			for (size_t i = 0; i < top.size(); ++i) {
				const RunRecord& r = top[i];
				pe::Color c = i == 0 ? ui::kAccent : ui::kText;
				ui::text(std::to_string(i + 1), x + cols[0] * s, y, 26 * s, c);
				ui::text(arcade ? std::to_string(r.score) : ui::formatTime(r.time) + (r.penalties > 0 ? "*" : ""), x + cols[1] * s, y, 26 * s, c);
				ui::text(r.driver, x + cols[2] * s, y, 24 * s, ui::kText);
				ui::text(r.navigator, x + cols[3] * s, y, 24 * s, ui::kText);
				ui::text(r.car, x + cols[4] * s, y, 22 * s, ui::kTextDim);
				ui::text(r.date, x + cols[5] * s, y, 22 * s, ui::kTextDim);
				y += 40 * s;
			}
			if (!arcade) ui::text("* includes penalties", x, H - 160 * s, 20 * s, ui::kTextDim);
		}
		if (ui::button({ x, H - 110 * s, 300 * s, 60 * s }, "Back") || ui::back()) openScreen(Screen::MainMenu);
	}

	// ------------------------------------------------------------------
	void Game::screenHowToPlay() {
		float s = ui::s();
		int W = pe::ui::screenSize().x, H = pe::ui::screenSize().y;
		pe::ui::canvas().rect({ 0, 0, (float)W, (float)H }, pe::Color{ 10, 11, 14, 200 });
		float x = 70 * s, y = 40 * s;
		ui::text("HOW TO PLAY", x, y, 64 * s, ui::kAccent, ui::Left, true);
		y += 84 * s;
		float colW = W * 0.5f - 90 * s;
		float lx = x, rx = W * 0.5f + 20 * s;
		float ly = y, ry = y;
		auto head = [&](float cx, float& cy, const char* t) { ui::text(t, cx, cy, 30 * s, ui::kAccent); cy += 40 * s; };
		auto line = [&](float cx, float& cy, const std::string& t, pe::Color c = ui::kText) { ui::text(t, cx, cy, 22 * s, c); cy += 30 * s; };
		(void)colW;

		head(lx, ly, "ONE DRIVES, ONE NAVIGATES");
		line(lx, ly, "The navigator has the pace notes and the map.", ui::kTextDim);
		line(lx, ly, "The driver only sees the notes the navigator calls.", ui::kTextDim);
		line(lx, ly, "Talk to each other - or use the built-in co-driver voice.", ui::kTextDim);
		ly += 12 * s;
		head(lx, ly, "DRIVER");
		line(lx, ly, "W / S  throttle, brake & reverse     A / D  steer");
		line(lx, ly, "Space  handbrake     R  reset to road (+5 s)");
		line(lx, ly, "C  camera     B  look back     Esc  pause");
		line(lx, ly, "Gamepad / wheel: triggers or pedals, stick or wheel.");
		line(lx, ly, "H-pattern: hold Shift (clutch) + 1-6, 0 = R, N = neutral, I = start");
		ly += 12 * s;
		head(lx, ly, "NAVIGATOR");
		line(lx, ly, "Space (or A button, or click)  call the next note");
		line(lx, ly, "Tab  switch view: seat / chase / map / pace book");
		line(lx, ly, "Call a note 2-6 seconds before the corner:");
		line(lx, ly, "the list shows  wait  /  CALL NOW  /  LATE!");
		line(lx, ly, "Split times and deltas are yours to tell the driver.");

		head(rx, ry, "READING PACE NOTES");
		PaceNote ex[4];
		ex[0].direction = -1; ex[0].severity = 4;
		ex[1].direction = 1; ex[1].severity = 2; ex[1].mods = MOD_TIGHTENS; ex[1].link = "into";
		ex[2].direction = -1; ex[2].severity = 0; ex[2].mods = MOD_DONTCUT;
		ex[3].type = NoteType::Crest; ex[3].link = "100";
		for (int i = 0; i < 4; ++i) {
			pe::Rect r = { rx, ry + i * 74 * s, 120 * s, 68 * s };
			drawNoteIcon(ex[i], r, 1.0f, false);
			ui::text(noteText(ex[i]), r.x + r.width + 16 * s, r.y + 22 * s, 24 * s, ui::kText);
		}
		ry += 4 * 74 * s + 10 * s;
		line(rx, ry, "Numbers: 1 = slowest ... 6 = nearly flat out.");
		line(rx, ry, "Hairpin and square = slower than a 1.");
		line(rx, ry, "tightens / opens: the corner gets sharper / wider.");
		line(rx, ry, "don't cut: rocks on the inside.   caution: danger.");
		line(rx, ry, "Links: into = straight after, and = close, 50/70/100 = metres.");
		ry += 12 * s;
		head(rx, ry, "RULES");
		line(rx, ry, "Reset or roll over: +5 s.   Cut a corner: +2 s.");
		line(rx, ry, "Rally mode: pick an event, drive its stages back to back.");
		line(rx, ry, "Arcade: no penalties. Beat the clock, chain tricks, burn nitro (Left Shift).");

		if (ui::button({ x, H - 100 * s, 340 * s, 62 * s }, firstRun_ ? "Let's go!" : "Back") || ui::back()) {
			firstRun_ = false;
			settings().save(kSettingsPath);
			openScreen(Screen::MainMenu);
		}
	}

	void Game::screenCredits() {
		float s = ui::s();
		int W = pe::ui::screenSize().x, H = pe::ui::screenSize().y;
		pe::ui::canvas().rect({ 0, 0, (float)W, (float)H }, pe::Color{ 10, 11, 14, 170 });
		float x = 90 * s, y = 60 * s;
		ui::text("CREDITS", x, y, 64 * s, ui::kAccent, ui::Left, true);
		y += 100 * s;
		auto item = [&](const char* a, const char* b) {
			ui::text(a, x, y, 24 * s, ui::kText);
			ui::text(b, x + 20 * s, y + 29 * s, 20 * s, ui::kTextDim);
			y += 60 * s;
		};
		item("2Fast2Rally", "Christian Larsen - game design, logo and the Prairie engine it is built on.");
		item("Prairie engine", "Rigid-body physics and ENet networking.");
		item("SDL3", "Sam Lantinga and contributors - zlib license.");
		item("ENet", "Lee Salzman - MIT license.");
		item("JSON for Modern C++", "Niels Lohmann - MIT license.");
		item("Cherry Bomb One font", "Satsuyako - SIL Open Font License.");
		item("Co-driver voice", "Generated with Windows text-to-speech (tools/genvoice.ps1).");
		item("Engine, surface and weather sounds", "Synthesised in real time.");
		item("Crash, glass, starter, crowd and workshop sounds", "Sonniss GDC Game Audio Bundle: Coll Anderson, Carlo Ascrizzi, Sound Ex Machina, Soundopolis, Varazuvi.");
		item("Car models", "Kayque Rotondo - Rally Cars Low Poly 3D Models - CC0.");
		item("Spectators, trees and rocks", "Quaternius - Animated Characters Pack, Ultimate Nature Pack - CC0.");
		item("Menu sounds, garage part and trackside models", "Kenney (kenney.nl) - Interface Sounds, Car Kit, Racing Kit - CC0.");
		item("Tarmac and garage textures", "ambientCG and Poly Haven - CC0.");
		ui::text(std::string("Version ") + PE_GAME_VERSION, x, H - 150 * s, 22 * s, ui::kTextDim);
		if (ui::button({ x, H - 110 * s, 300 * s, 60 * s }, "Back") || ui::back()) openScreen(Screen::MainMenu);
		(void)W;
	}
}
