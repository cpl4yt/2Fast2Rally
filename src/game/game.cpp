#include "game/game.h"
#include "core/app.h"
#include "game/stageGen.h"
#include "core/input.h"
#include "core/ui.h"
#include "core/anim.h"
#include "core/audio.h"
#include "core/flat.h"
#include <pe/input/forceFeedback.h>
#include <pe/render/drawStats.h>
#include "core/log.h"
#include <filesystem>
#include <algorithm>
#include <cmath>

namespace rally {
	// The settings decide what kind of window opens, so they are read first.
	Game::Game(const AutoOptions& opts) : auto_(opts) {
		setApp(this);
		// Started from somewhere else: go to the game's folder now, not once the
		// settings there have been missed.
		std::error_code ec;
		if (!std::filesystem::is_directory("res", ec)) {
			const std::string exe = pe::Window::basePath();
			if (!exe.empty()) std::filesystem::current_path(std::u8string(exe.begin(), exe.end()), ec);
		}
		Settings& cfg = settings();
		firstRun_ = !cfg.load(kSettingsPath);
		if (auto_.automated()) {
			firstRun_ = false;
			cfg.fullscreen = false;
			cfg.windowW = 1280; cfg.windowH = 720;
			if (auto_.hires || auto_.gallery) { cfg.windowW = 1920; cfg.windowH = 1080; cfg.applyPreset(3); cfg.showFps = false; }
			if (auto_.quality >= 0) cfg.applyPreset(auto_.quality);
			if (auto_.effects >= 0) cfg.lightingEffects = auto_.effects != 0;
		}
		config_.title = "2Fast2Rally";
		config_.version = PE_GAME_VERSION;
		config_.width = cfg.windowW;
		config_.height = cfg.windowH;
		config_.fullscreen = cfg.fullscreen;
		config_.vsync = cfg.vsync;
		config_.msaa = cfg.antiAliasing == 2;
		config_.targetFps = cfg.fpsLimit > 0 ? cfg.fpsLimit : cfg.vsync ? 0 : 240;
		if (auto_.bench) { config_.vsync = false; config_.targetFps = 0; pe::drawStats::start(); }
		config_.hidden = auto_.hidden;
		config_.directInput = !auto_.hidden;   // wheels, pedals and shifters
		config_.f11Fullscreen = false;         // frame() does it, and remembers
		config_.fixedStep = 0.0f;              // the stage keeps its own steps
		config_.iconPath = "res/icon.png";
		// Automated runs log to their own file so several can run side by side.
		config_.logPath = auto_.automated() ? "logs/" + auto_.shotPrefix + ".log" : "logs/rally.log";
	}

	bool Game::onInit() {
		Settings& cfg = settings();
		if (auto_.hidden) audio::mute();
		audio::setMaster(cfg.masterVolume);
		ui::init();
		loadTexture(logo_, "res/logo.png");
		if (!flat::init() || !world_.init()) return false;
		synth::init();
		synth::setPaused(true);
		synth::loadEffects("res/audio/sfx");
		voice_.load("res/audio/notes", "res/audio/codriver");

		// Stages: generate any missing defaults (into the source tree too when
		// running from build/, so the generated layouts can be committed).
		std::string stageDir = "res/data/stages";
		if (auto_.genStages) {
			std::error_code ec;
			for (auto& e : std::filesystem::directory_iterator(stageDir, ec)) std::filesystem::remove(e.path(), ec);
		}
		ensureDefaultStages(stageDir);
		if (std::filesystem::exists("../res/data")) {
			if (auto_.genStages) {
				std::error_code ec;
				for (auto& e : std::filesystem::directory_iterator("../res/data/stages", ec)) std::filesystem::remove(e.path(), ec);
			}
			ensureDefaultStages("../res/data/stages");
		}
		loadContent();
		leaderboard_.load("saves/leaderboard.json");

		sfx_.load("res/audio");
		ui::setSoundHook([this](ui::SoundEvent e) {
			const char* name = e == ui::SoundEvent::Select ? "click" : e == ui::SoundEvent::Move ? "move" : "back";
			sfx_.play(name, settings().effectsVolume * 0.8f, 0.03f);
		});
		if (!cars_.empty()) menuCarRender_.build(cars_[0]);
		if (cfg.lastJoinAddress != "127.0.0.1") joinAddress_ = cfg.lastJoinAddress;
		hostPassword_ = joinPassword_ = auto_.password;
		portText_ = std::to_string(cfg.port);

		stageIndex_ = std::clamp(auto_.stage, 0, std::max(0, (int)stageDefs_.size() - 1));
		carIndex_ = std::clamp(auto_.car, 0, std::max(0, (int)cars_.size() - 1));
		weather_ = (Weather)std::clamp(auto_.weather, 0, 2);
		timeOfDay_ = (TimeOfDay)std::clamp(auto_.timeOfDay, 0, 2);
		arcadeDifficulty_ = std::clamp(auto_.difficulty, 0, (int)ArcadeDifficulty::Count - 1);

		if (firstRun_) openScreen(Screen::HowToPlay);
		if (auto_.gallery) { galleryScene_ = auto_.galleryPart; galleryStartScene(); }
		if (auto_.selfTest) {
			if (auto_.rally) { startRally(std::clamp(auto_.stage, 0, std::max(0, (int)eventNames_.size() - 1))); stageIndex_ = rally_.stageAt(0); }
			if (auto_.career) {
				career_.startNew(cars_, carIndex_);
				for (int e = 0; e < (int)eventStages_.size(); ++e)
					for (int k = 0; k < (int)eventStages_[e].size(); ++k) if (eventStages_[e][k] == stageIndex_) { career_.event = e; career_.eventStage = k; }
				careerStartStage();
			}
			else if (auto_.arcade) startArcade(stageIndex_);
			else startStage(stageIndex_, carIndex_, weather_, timeOfDay_, auto_.asNavigator ? Role::Navigator : Role::Driver, false);
			run_.aiDriver = true;
			if (auto_.audioDump) synth::startCapture();
		}
		else if (auto_.netHost) {
			openScreen(Screen::HostMenu);
			startHosting(auto_.online);
		}
		else if (auto_.netJoin) {
			openScreen(Screen::JoinMenu);
			startJoin(auto_.joinTarget);
		}
		log::info("2Fast2Rally %s ready (%d stages, %d cars)", PE_GAME_VERSION, (int)stageDefs_.size(), (int)cars_.size());
		return true;
	}

	void Game::loadContent() {
		stageDefs_ = loadAllStages("res/data/stages", &stagePaths_);
		// Group stages into rally events, in file order.
		eventNames_.clear();
		eventStages_.clear();
		for (int i = 0; i < (int)stageDefs_.size(); ++i) {
			auto it = std::find(eventNames_.begin(), eventNames_.end(), stageDefs_[i].event);
			if (it == eventNames_.end()) { eventNames_.push_back(stageDefs_[i].event); eventStages_.push_back({ i }); }
			else eventStages_[it - eventNames_.begin()].push_back(i);
		}
		reloadCars();
	}

	void Game::reloadCars() {
		std::vector<CarSpec> c;
		if (loadCarSpecs("res/data/cars.json", c)) cars_ = c;
		if (cars_.empty()) cars_.push_back(CarSpec{});
	}

	std::string Game::stagePath(int i) const {
		return (i >= 0 && i < (int)stagePaths_.size()) ? stagePaths_[i] : std::string();
	}

	void Game::onShutdown() {
		endStage();
		session_.stop();
		if (!auto_.automated()) settings().save(kSettingsPath);   // those bring their own graphics settings
		menuCarRender_.unload();
		dashRT_.destroy();
		logo_.destroy();
		menuGround_.destroy();
		carRender_.unload();
		garageUnload();
		sfx_.unload();
		voice_.unload();
		if (auto_.audioDump) synth::stopCapture("logs/" + auto_.shotPrefix + "_audio.wav");
		synth::shutdown();
		world_.shutdown();
		flat::shutdown();
		shutdownScene();
		ui::shutdown();
	}

	void Game::applyVideoSettings() {
		Settings& cfg = settings();
		setFullscreen(cfg.fullscreen);
		setVsync(cfg.vsync);
		config_.targetFps = cfg.fpsLimit > 0 ? cfg.fpsLimit : cfg.vsync ? 0 : 240;
		if (config_.width != cfg.windowW || config_.height != cfg.windowH) {
			config_.width = cfg.windowW; config_.height = cfg.windowH;
			if (!cfg.fullscreen) window().place(cfg.windowW, cfg.windowH);
		}
		audio::setMaster(cfg.masterVolume);
	}

	// Every frame of a --bench run; a summary goes in the log at the end.
	void Game::benchFrame(float dt, double cpuSeconds) {
		const pe::drawStats::Counts drawn = pe::drawStats::take();
		if (screen_ != Screen::Stage || run_.phase != RunPhase::Running) return;
		benchTimes_.push_back(dt);
		benchCpu_ += cpuSeconds;
		benchCalls_ += drawn.calls;
		benchTriangles_ += (double)drawn.triangles;
	}

	void Game::logBench() {
		if (benchTimes_.empty()) return;
		std::sort(benchTimes_.begin(), benchTimes_.end());
		const double n = (double)benchTimes_.size();
		double total = 0;
		for (float t : benchTimes_) total += t;
		const float slow = benchTimes_[(size_t)((n - 1) * 0.99)];
		log::info("bench: %dx%d frames=%.0f avg=%.1f fps (%.1f ms) slowest1%%=%.1f fps cpu=%.1f ms draws=%.0f triangles=%.0fk",
			width(), height(), n, n / total, total / n * 1000, 1.0 / slow, benchCpu_ / n * 1000, benchCalls_ / n, benchTriangles_ / n / 1000);
	}

	void Game::takeScreenshot(const std::string& name) {
		if (screenshot(name)) log::info("screenshot: %s", name.c_str());
	}

	void Game::openScreen(Screen s) {
		screen_ = s;
		if (s == Screen::MainMenu) cancelOnline();   // nothing there needs a partner
		ui::resetFocus();
	}

	void Game::frame(float dt) {
		Settings& cfg = settings();
		if (!ui::typing()) input::update(dt);
		pollNetwork();
		pumpOnline(dt);

		bool inStage = screen_ == Screen::Stage;
		sfx_.setMusicVolume(cfg.musicVolume * (inStage || screen_ == Screen::Editor ? 0.0f : 1.0f));
		if (!inStage) { sfx_.setAmbience("", 0.0f); sfx_.setCrowd(0.0f); }
		sfx_.update(dt);
		voice_.setVolume(cfg.voiceVolume);
		voice_.update(dt);
		if (!inStage) { synth::setPaused(true); pe::ffb::stopAll(); }
		if (inputs().pressed(pe::Key::F11)) { cfg.fullscreen = !cfg.fullscreen; applyVideoSettings(); }

		ui::beginFrame();
		switch (screen_) {
		case Screen::Stage: stageFrame(dt); break;
		case Screen::Editor: editorFrame(dt); break;
		case Screen::Garage: screenGarage(dt); break;
		default:
			drawMenuBackground(dt);
			{
				const float in = 1.0f - anim::outCubic(ui::sinceOpened() / 0.35f);
				if (in > 0.0f) ui::beginMotion({ -90 * ui::s() * in, 0 });
			}
			switch (screen_) {
			case Screen::MainMenu: screenMainMenu(); break;
			case Screen::SoloSetup: screenSoloSetup(); break;
			case Screen::Arcade: screenArcadeSetup(); break;
			case Screen::HostMenu: screenHostMenu(); break;
			case Screen::JoinMenu: screenJoinMenu(); break;
			case Screen::Lobby: screenLobby(); break;
			case Screen::Settings: screenSettings(); break;
			case Screen::Leaderboard: screenLeaderboard(); break;
			case Screen::HowToPlay: screenHowToPlay(); break;
			case Screen::Credits: screenCredits(); break;
			default: break;
			}
			ui::endMotion();
			break;
		}
		if (cfg.showFps) ui::text(std::to_string(fps()) + " FPS", pe::ui::screenSize().x - 10, 8, 20, ui::kGood, ui::Right);

		// --- Automation ---
		autoTimer_ += dt;
		if (!pendingShot_.empty()) { takeScreenshot(pendingShot_); pendingShot_.clear(); }
		if (auto_.gallery && screen_ == Screen::Stage && run_.phase == RunPhase::Running) {
			// Shots at these stage times; the camera is set up a second before each.
			static const float times[] = { 6, 13, 20, 27, 34, 41 };
			static const int cams[] = { 0, 2, 1, 4, -2, -3 };
			static const char* camNames[] = { "front", "roadside", "side", "lowrear", "hud", "hud2" };
			if (galleryShot_ < 6) {
				float T = times[galleryShot_];
				if (!galleryCamSet_ && run_.stageTime >= T - 1.0f) {
					int cm = cams[galleryShot_];
					galleryCam_ = cm >= 0 ? cm : -1;
					hideHud_ = cm >= 0;
					if (cm == -2) { camMode_ = 0; navView_ = 0; camPos_ = { 1e5f, 1e5f, 1e5f }; }
					if (cm == -3) { camMode_ = 3; navView_ = (galleryScene_ % 2) ? 3 : 2; }
					galleryCamSet_ = true;
				}
				if (galleryCamSet_ && run_.stageTime >= T) {
					char nm[96];
					std::snprintf(nm, sizeof nm, "gallery_%02d_%s_%s.png", galleryScene_, stage_.def.id.c_str(), camNames[galleryShot_]);
					takeScreenshot(nm);
					++galleryShot_;
					galleryCamSet_ = false;
				}
			}
			else {
				galleryScene_ += std::max(1, auto_.galleryParts);
				galleryStartScene();
			}
		}
		if (auto_.carShots) {
			// QA: every car on the turntable, from a fixed 3/4 angle.
			qaTimer_ += dt;
			menuSpin_ = 0.75f;
			if (qaStep_ == 0 && qaTimer_ < 0.1f) menuCarRender_.build(cars_[0]);
			if (qaTimer_ > 0.8f) {
				takeScreenshot("car_" + std::to_string(qaStep_) + ".png");
				qaTimer_ = 0;
				if (++qaStep_ >= (int)cars_.size()) quit();
				else menuCarRender_.build(cars_[qaStep_]);
			}
		}
		if (auto_.screens) {
			// QA: visit every menu screen and screenshot it.
			static const char* names[] = { "main", "solo", "host", "join", "lobby", "set_gfx", "set_audio", "set_controls", "set_game", "board", "howto", "credits", "arcade", "arcade_board", "editor" };
			const int steps = 15;
			qaTimer_ += dt;
			if (qaTimer_ > 0.9f) {
				takeScreenshot("qa_" + std::to_string(qaStep_) + "_" + names[qaStep_] + ".png");
				qaTimer_ = 0;
				if (++qaStep_ >= steps) quit();
				else switch (qaStep_) {
				case 1: openScreen(Screen::SoloSetup); break;
				case 2: openScreen(Screen::HostMenu); break;
				case 3: openScreen(Screen::JoinMenu); break;
				case 4: lobby_ = LobbyState{}; lobby_.hostName = "Host"; lobby_.clientName = "Partner"; lobby_.clientConnected = true; lobby_.clientReady = true; openScreen(Screen::Lobby); break;
				case 5: case 6: case 7: case 8: settingsTab_ = qaStep_ - 5; openScreen(Screen::Settings); break;
				case 9: openScreen(Screen::Leaderboard); break;
				case 10: openScreen(Screen::HowToPlay); break;
				case 11: openScreen(Screen::Credits); break;
				case 12: openScreen(Screen::Arcade); break;
				case 13: boardKind_ = 1; openScreen(Screen::Leaderboard); break;
				case 14: editorOpen(0); break;
				}
			}
		}
		if (screen_ == Screen::Stage && run_.phase == RunPhase::Running) {
			fpsFrames_ += 1; fpsTime_ += dt;
			float inst = 1.0f / std::max(1e-4f, dt);
			if (fpsTime_ > 2.0) fpsMin_ = std::min(fpsMin_, (double)inst);
		}
		if (auto_.menuShot && autoTimer_ > 1.5f && autoShots_ == 0) {
			takeScreenshot(auto_.shotPrefix + "_menu.png");
			++autoShots_;
			quit();
		}
		if (auto_.film && screen_ == Screen::Stage && autoTimer_ >= filmNext_ && filmShots_ < 60) {
			float crowd = 1e9f;
			for (float at : stage_.spectatorS) crowd = std::min(crowd, std::fabs(at - run_.progress - 14.0f));
			const char* what = run_.phase == RunPhase::Countdown ? "start" : run_.phase == RunPhase::Finished ? "finish"
				: run_.stageTime < 1.2 ? "go" : airTime_ > 0.15f ? "jump" : crowd < 8.0f ? "crowd" : nullptr;
			if (what) {
				char nm[96];
				std::snprintf(nm, sizeof nm, "%s_film%02d_%s.png", auto_.shotPrefix.c_str(), filmShots_++, what);
				takeScreenshot(nm);
				filmNext_ = autoTimer_ + 0.35f;
			}
		}
		if (auto_.selfTest && screen_ == Screen::Stage) {
			if (!auto_.bench && run_.phase == RunPhase::Running && autoShots_ < 6 && run_.stageTime > 4.0 + autoShots_ * 18.0) {
				static const int cams[] = { 0, 3, 1, 2, 0, 0 };
				takeScreenshot(auto_.shotPrefix + "_" + std::to_string(autoShots_) + ".png");
				++autoShots_;
				camMode_ = cams[std::min(autoShots_, 5)];
				navView_ = autoShots_ % 4;
			}
			if (autoTimer_ > autoNextLog_) {
				autoNextLog_ += 5.0f;
				pe::Vec3 p = car_.position();
				log::info("selftest: t=%.1f phase=%d s=%.0f/%.0f lat=%.1f speed=%.1f km/h gear=%d rpm=%.0f resets=%d pos=(%.0f,%.1f,%.0f) up=%.2f",
					run_.stageTime, (int)run_.phase, run_.progress, stage_.finishS, run_.lateral, car_.speed() * 3.6f, car_.gear(), car_.rpm(), run_.resets, p.x, p.y, p.z, car_.up().y);
			}
			if (run_.phase == RunPhase::Finished && run_.finishedFor > 5.0f && rally_.active && rally_.index + 1 < rally_.count) {
				log::info("selftest: rally stage %d done time=%.2f total=%.2f resets=%d", rally_.index + 1, run_.finishTime, rally_.total, run_.resets);
				rally_.index++;
				autoShots_ = 0;
				autoTimer_ = 0;
				startStage(rally_.stageAt(rally_.index), carIndex_, weather_, timeOfDay_, auto_.asNavigator ? Role::Navigator : Role::Driver, false);
				run_.aiDriver = true;
			}
			else if ((run_.phase == RunPhase::Finished && run_.finishedFor > 5.0f) || autoTimer_ > auto_.timeLimit) {
				if (run_.phase == RunPhase::Finished) takeScreenshot(auto_.shotPrefix + "_results.png");
				if (careerMode_ && career_.car()) {
					const CarCondition& cc = *career_.car();
					log::info("career: money=%.0f reward=%.0f km=%.1f temp=%.0f fuel=%.1f oil=%.2f/%.2f coolant=%.2f battery=%.2f", career_.money, careerReward_, cc.odometer, cc.engineTemp, cc.fluids.fuel, cc.fluids.oil, cc.fluids.oilQuality, cc.fluids.coolant, cc.fluids.battery);
					std::string worn;
					for (size_t i = 0; i < cc.parts.size(); ++i) { char b[64]; std::snprintf(b, sizeof b, "%s=%.2f%s ", partDefs()[i].id.c_str(), cc.parts[i].condition, cc.parts[i].installed ? "" : "(OFF)"); worn += b; }
					log::info("career: parts %s", worn.c_str());
				}
				if (rally_.active) log::info("selftest: rally done stages=%d total=%.2f", (int)rally_.stageTimes.size(), rally_.total);
				if (arcadeMode_) logArcade();
				if (auto_.hTest) log::info("selftest: htest shifts=%d stalls=%d", hTestShifts_, hTestStalls_);
				log::info("selftest: damage %.0f%% (engine %.2f steer %.2f susp %.2f) lights=%d impacts=%d", car_.visual().damage * 100.0f, car_.engineDamage, car_.steeringDamage, car_.suspensionDamage, car_.lightsBroken, car_.impactCount);
				logBench();
				log::info("selftest: done finished=%d time=%.2f penalties=%.0f resets=%d cuts=%d notes=%d good=%d avgFps=%.0f minFps=%.0f",
					run_.phase == RunPhase::Finished ? 1 : 0, run_.finishTime, run_.penalties, run_.resets, run_.cuts, (int)notes_.size(), run_.goodCalls,
					fpsFrames_ / std::max(0.001, fpsTime_), fpsMin_);
				quit();
			}
		}
		if ((auto_.netHost || auto_.netJoin) && screen_ == Screen::Stage) {
			if (run_.phase == RunPhase::Running && autoShots_ < 2 && run_.stageTime > 10.0 + autoShots_ * 25.0) {
				takeScreenshot(auto_.shotPrefix + (auto_.netHost ? "_host_" : "_join_") + std::to_string(autoShots_) + ".png");
				++autoShots_;
				if (auto_.netJoin) navView_ = (navView_ + 2) % 4;
			}
			if (autoTimer_ > auto_.timeLimit || (run_.phase == RunPhase::Finished && run_.finishedFor > 5.0f)) {
				if (run_.phase == RunPhase::Finished) takeScreenshot(auto_.shotPrefix + (auto_.netHost ? "_host_results.png" : "_join_results.png"));
				log::info("nettest: %s done phase=%d time=%.2f progress=%.0f good=%d late=%d early=%d missed=%d",
					auto_.netHost ? "host" : "join", (int)run_.phase, run_.finishTime, run_.progress, run_.goodCalls, run_.lateCalls, run_.earlyCalls, run_.missedCalls);
				quit();
			}
		}
		if ((auto_.netHost || auto_.netJoin) && screen_ != Screen::Stage) {
			// The lobby while it waits, or why there was no getting in.
			if (auto_.netHost && screen_ == Screen::Lobby && qaStep_ == 0 && autoTimer_ > 1.5f) { qaStep_ = 1; takeScreenshot(auto_.shotPrefix + "_host_lobby.png"); }
			bool gaveUp = !session_.active() && pending_ == Pending::None && autoTimer_ > 1.5f;
			if (gaveUp || autoTimer_ > auto_.timeLimit + 30) {
				log::info("nettest: %s never started: %s", auto_.netHost ? "host" : "join", joinStatus_.c_str());
				takeScreenshot(auto_.shotPrefix + "_failed.png");
				quit();
			}
		}
		if (auto_.garageShots) {
			// Staged garage: a wheel off on the bench, loose bolts, a few inspections.
			static int step = -1;
			if (step < 0) {
				career_.startNew(cars_, carIndex_);
				CarCondition& cc = *career_.car();
				career_.inspect(cc, partIndex("pads_fl"));
				cc.part("wheel_fl").boltsTight = 0;
				career_.remove(cc, partIndex("wheel_fl"));
				career_.inspect(cc, partIndex("spark_plugs"));
				cc.part("front_bumper").boltsTight = 2;
				career_.buy(cc, partIndex("door_l"), true);
				openScreen(Screen::Garage);
				step = 0; autoTimer_ = 0;
			}
			const float at[] = { 1.5f, 3.0f, 4.5f, 6.0f, 7.5f };
			if (step < 5 && autoTimer_ > at[step]) {
				const char* names[] = { "parts", "brakes", "fluids", "rally", "cars" };
				takeScreenshot(auto_.shotPrefix + "_garage_" + names[step] + ".png");
				++step;
				if (step == 1) { garageTab_ = 0; garageCat_ = (int)PartCat::Brakes; garageSel_ = partIndex("pads_fl"); }
				if (step == 2) { garageTab_ = 1; garageSel_ = -1; }
				if (step == 3) garageTab_ = 2;
				if (step == 4) garageTab_ = 3;
			}
			if (step == 0 && garageSel_ < 0) { garageCat_ = (int)PartCat::Engine; garageSel_ = partIndex("spark_plugs"); }
			if (step >= 5) quit();
		}
	}

	void Game::pollNetwork() {
		if (!session_.active()) return;
		std::vector<NetEvent> evs;
		session_.poll(evs);
		for (const NetEvent& e : evs) handleNetEvent(e);
	}

	void Game::lobbyChanged() {
		if (session_.isHost()) session_.sendLobby(lobby_);
	}

	void Game::handleNetEvent(const NetEvent& e) {
		bool host = session_.isHost();
		switch (e.kind) {
		case NetEvent::Connected:
			if (host) {
				lobby_.clientName = e.text;
				lobby_.clientConnected = true;
				lobby_.clientReady = false;
				lobbyChanged();
				if (screen_ == Screen::Stage && run_.online) {
					// Partner rejoined mid-stage: send them straight back in.
					nlohmann::json j = { {"stage", stageIndex_}, {"car", carIndex_}, {"weather", (int)weather_},
						{"timeOfDay", (int)timeOfDay_}, {"driverIsHost", lobby_.driverIsHost},
						{"rally", rally_.active}, {"rallyIndex", rally_.index}, {"rallyCount", rally_.count}, {"rallyTotal", rally_.total}, {"rallyEvent", rally_.event} };
					const CarVisual& v = displayCar();
					j["resume"] = { {"time", run_.stageTime}, {"progress", run_.progress}, {"penalties", run_.penalties},
						{"resets", run_.resets}, {"splitIndex", run_.splitIndex}, {"split0", run_.splitTimes[0]}, {"split1", run_.splitTimes[1]},
						{"pos", {v.position.x, v.position.y, v.position.z}}, {"rot", {v.rotation.x, v.rotation.y, v.rotation.z, v.rotation.w}},
						{"vel", {v.velocity.x, v.velocity.y, v.velocity.z}} };
					session_.sendStart(j);
					run_.partnerLost = false;
					run_.partnerLoaded = false;
					snapshots_.clear();   // their packets may count from one again
					if (run_.role == Role::Driver) { run_.phase = RunPhase::WaitingPartner; run_.waitTimer = 0; }
					run_.paused = false;
					setMessage(e.text + " rejoined", ui::kGood);
				}
				if (auto_.netHost) lobby_.hostReady = true;
			}
			else {
				joinStatus_ = "Connected to " + e.text;
				if (screen_ == Screen::JoinMenu) openScreen(Screen::Lobby);
			}
			break;
		case NetEvent::Disconnected:
			if (host) {
				lobby_.clientConnected = false;
				lobby_.clientName.clear();
				lobby_.clientReady = false;
			}
			else joinStatus_ = e.text;
			if (screen_ == Screen::Stage && run_.online) {
				run_.partnerLost = true;
				run_.paused = run_.phase == RunPhase::Running || run_.phase == RunPhase::Countdown;
				setMessage("Partner disconnected", ui::kBad, 4.0f);
			}
			else if (!host) {
				if (screen_ == Screen::Lobby) openScreen(Screen::JoinMenu);
			}
			break;
		case NetEvent::Rejected:
			joinStatus_ = e.text;
			session_.stop();
			// Turned away while reconnecting: the stage is still there to be finished alone.
			if (screen_ == Screen::Stage && run_.online) run_.partnerLost = true;
			else if (screen_ != Screen::JoinMenu) openScreen(Screen::JoinMenu);
			break;
		case NetEvent::RelayReady:
			if (screen_ == Screen::HostMenu) openHostedLobby();
			break;
		case NetEvent::RelayLost:
			if (screen_ == Screen::HostMenu) { cancelOnline(); joinStatus_ = e.text; }   // never got a room
			else relayLost_ = e.text;
			break;
		case NetEvent::Lobby:
			if (!host) {
				lobby_.fromJson(e.json);
				if (screen_ == Screen::JoinMenu) openScreen(Screen::Lobby);
				if (auto_.netJoin && !lobby_.clientReady) session_.sendLobbyRequest({ {"ready", true} });
			}
			break;
		case NetEvent::LobbyRequest:
			if (host) {
				lobby_.clientReady = e.json.value("ready", false);
				lobbyChanged();
			}
			break;
		case NetEvent::Start:
			if (!host) {
				const auto& j = e.json;
				bool driverIsHost = j.value("driverIsHost", true);
				lobby_.driverIsHost = driverIsHost;
				const nlohmann::json* resume = j.contains("resume") ? &j["resume"] : nullptr;
				rally_ = RallyState{};
				rally_.active = j.value("rally", false);
				if (rally_.active) {
					rally_.index = j.value("rallyIndex", 0);
					rally_.count = j.value("rallyCount", 1);
					rally_.total = j.value("rallyTotal", 0.0);
					rally_.stageTimes.assign(rally_.index, 0.0);
					rally_.event = j.value("rallyEvent", 0);
					if (rally_.event >= 0 && rally_.event < (int)eventStages_.size()) rally_.stages = eventStages_[rally_.event];
				}
				startStage(j.value("stage", 0), j.value("car", 0), (Weather)j.value("weather", 0), (TimeOfDay)j.value("timeOfDay", 0),
					driverIsHost ? Role::Navigator : Role::Driver, true, resume);
			}
			break;
		case NetEvent::CarState:
			if (screen_ == Screen::Stage && run_.role == Role::Navigator) receiveCarState(e.car);
			break;
		case NetEvent::NoteCall:
			if (screen_ == Screen::Stage && run_.role == Role::Driver) callNote(e.value, true);
			break;
		case NetEvent::StageEvent: {
			if (screen_ != Screen::Stage) break;
			std::string kind = e.json.value("kind", "");
			if (kind == "loaded") run_.partnerLoaded = true;
			else if (kind == "countdown" && run_.role == Role::Navigator) {
				run_.phase = RunPhase::Countdown;
				run_.countdown = e.json.value("seconds", 4.0f);
				run_.lastBeep = -1;
			}
			else if (kind == "finish" && run_.role == Role::Navigator) {
				run_.stageTime = e.json.value("stageTime", run_.stageTime);
				run_.penalties = e.json.value("penalties", run_.penalties);
				run_.resets = e.json.value("resets", run_.resets);
				run_.cuts = e.json.value("cuts", run_.cuts);
				run_.splitTimes[0] = e.json.value("split0", run_.splitTimes[0]);
				run_.splitTimes[1] = e.json.value("split1", run_.splitTimes[1]);
				run_.splitIndex = 2;
				finishRun();
			}
			else if (kind == "message") setMessage(e.json.value("text", ""), ui::kAccent);
			break;
		}
		case NetEvent::Pause:
			if (screen_ == Screen::Stage) run_.paused = e.value != 0;
			break;
		case NetEvent::BackToLobby:
			if (screen_ == Screen::Stage) endStage();
			lobby_.clientReady = false;
			openScreen(Screen::Lobby);
			break;
		case NetEvent::Chat:
			setMessage(e.text, ui::kAccent);
			break;
		}
	}
}

namespace rally {
	// Gallery scenes: stage, car, weather, time of day, navigator view.
	namespace {
		struct GalleryScene { int stage, car, weather, tod; bool nav; };
		const GalleryScene kGallery[] = {
			{ 0, 0, 0, 0, false }, { 1, 6, 0, 1, false }, { 2, 4, 0, 0, false }, { 3, 8, 0, 0, true },
			{ 4, 3, 2, 0, false }, { 6, 7, 0, 0, false }, { 10, 1, 0, 1, false }, { 12, 3, 1, 0, false },
			{ 15, 5, 0, 0, true }, { 18, 6, 0, 2, false }, { 21, 8, 0, 1, false }, { 7, 0, 2, 1, false },
			{ 23, 4, 1, 0, true }, { 14, 7, 0, 2, false }, { 19, 2, 2, 0, false }, { 5, 5, 0, 1, false },
		};
	}

	void Game::galleryStartScene() {
		const int n = (int)(sizeof(kGallery) / sizeof(kGallery[0]));
		if (galleryScene_ >= n) { quit(); return; }
		const GalleryScene& g = kGallery[galleryScene_];
		int stage = std::min(g.stage, (int)stageDefs_.size() - 1);
		int car = std::min(g.car, (int)cars_.size() - 1);
		startStage(stage, car, (Weather)g.weather, (TimeOfDay)g.tod, g.nav ? Role::Navigator : Role::Driver, false);
		run_.aiDriver = true;
		galleryShot_ = 0;
		galleryCamSet_ = false;
		galleryCam_ = -1;
		hideHud_ = false;
		autoTimer_ = 0;
	}
}