#include "game/game.h"
#include "game/diagnostics.h"
#include "core/app.h"
#include "core/input.h"
#include "core/ui.h"
#include "core/log.h"
#include "core/anim.h"
#include <pe/input/forceFeedback.h>
#include <cmath>
#include <ctime>
#include <algorithm>
#include <utility>

namespace rally {
	namespace ffb = pe::ffb;

	namespace {
		constexpr float kStep = 1.0f / 120.0f;
		constexpr float kIntro = 2.3f;         // how long the camera circles in before the start
		constexpr float kFinishOrbit = 0.9f;   // after the line, when it goes back out

		CarVisual lerpVisual(const CarVisual& a, const CarVisual& b, float t) {
			CarVisual v = b;
			v.position = glm::mix(a.position, b.position, t);
			v.rotation = glm::slerp(a.rotation, b.rotation, t);
			v.velocity = glm::mix(a.velocity, b.velocity, t);
			for (int i = 0; i < 4; ++i) v.wheelOffset[i] = a.wheelOffset[i] + (b.wheelOffset[i] - a.wheelOffset[i]) * t;
			v.steerAngle = a.steerAngle + (b.steerAngle - a.steerAngle) * t;
			v.steerInput = a.steerInput + (b.steerInput - a.steerInput) * t;
			v.rpm = a.rpm + (b.rpm - a.rpm) * t;
			return v;
		}
	}

	std::string todayString() {
		char buf[32];
		std::time_t t = std::time(nullptr);
		std::strftime(buf, sizeof buf, "%Y-%m-%d", std::localtime(&t));
		return buf;
	}

	void Game::setMessage(const std::string& m, pe::Color c, float t) {
		run_.message = m;
		run_.messageColor = c;
		run_.messageTimer = t;
		run_.messageAge = 0;
	}

	const CarVisual& Game::displayCar() const {
		return run_.role == Role::Driver ? renderVisual_ : remoteVisual_;
	}

	bool Game::startStage(int stageIndex, int carIndex, Weather w, TimeOfDay t, Role role, bool online, const nlohmann::json* resume) {
		endStage();
		arcadeMode_ = std::exchange(arcadeNext_, false);
		if (stageDefs_.empty() || cars_.empty()) return false;
		stageIndex_ = std::clamp(stageIndex, 0, (int)stageDefs_.size() - 1);
		carIndex_ = std::clamp(carIndex, 0, (int)cars_.size() - 1);
		weather_ = w;
		timeOfDay_ = t;

		// Loading frame (building the stage blocks for a moment).
		pe::ui::flush();
		app().window().clear(pe::Color{ 16, 18, 22, 255 });
		float s = ui::s();
		ui::text("LOADING", pe::ui::screenSize().x * 0.5f, pe::ui::screenSize().y * 0.42f, 70 * s, ui::kAccent, ui::Center, true);
		ui::text(stageDefs_[stageIndex_].name + "  -  " + cars_[carIndex_].name, pe::ui::screenSize().x * 0.5f, pe::ui::screenSize().y * 0.52f, 34 * s, ui::kText, ui::Center);
		ui::text(arcadeMode_ ? "Beat the clock!" : role == Role::Driver ? "You are the DRIVER" : "You are the NAVIGATOR", pe::ui::screenSize().x * 0.5f, pe::ui::screenSize().y * 0.58f, 28 * s, ui::kTextDim, ui::Center);
		pe::ui::flush();
		app().window().present();
		app().window().clear(pe::Color{ 0, 0, 0, 255 });

		run_ = RunState{};
		aiReverse_ = aiSlowTimer_ = aiStuckTimer_ = 0;
		run_.role = role;
		run_.online = online;
		run_.aiCodriver = !online && role == Role::Driver;
		run_.aiDriver = (!online && role == Role::Navigator) || auto_.aiDriver || auto_.selfTest || (auto_.netHost && role == Role::Driver) || (auto_.netJoin && role == Role::Driver);

		if (!stage_.build(stageDefs_[stageIndex_], w, t)) {
			log::error("stage build failed");
			return false;
		}
		world_.setStage(&stage_);
		notes_ = generatePaceNotes(stage_);
		run_.calls.assign(notes_.size(), NoteCallState{});
		log::info("stage: %d pace notes", (int)notes_.size());

		physics_.clear();
		physics_.setGravity(9.81f);
		physics_.setTerrain([this](float x, float z) { return stage_.heightAt(x, z); }, true);
		RoadSample s0 = stage_.sampleAt(stage_.startS - 12.0f);
		float yaw = std::atan2(s0.dir.x, s0.dir.y);
		car_.arcade = arcadeMode_;
		car_.nitro = false;
		car_.damageLevel = settings().damage;
		car_.init(physics_, arcadeMode_ ? arcadeSpec(cars_[carIndex_]) : cars_[carIndex_], { s0.pos.x, s0.pos.y + 0.8f, s0.pos.z }, yaw);
		car_.transmission = auto_.hTest ? 2 : ((run_.aiDriver || arcadeMode_ || run_.role != Role::Driver) ? 0 : settings().transmission);
		hTestState_ = 0; hTestTimer_ = 0;
		car_.absEnabled = settings().abs;
		car_.tcsEnabled = settings().tcs || run_.aiDriver;
		car_.antiFlip = settings().antiFlip || arcadeMode_;
		car_.engineEnabled = false;
		carRender_.build(cars_[carIndex_]);
		synth::loadEnginePack("res/audio/cars/" + cars_[carIndex_].soundPack);
		heardEngine_ = false; heardLights_ = 0; stoneTimer_ = 0; cheerCooldown_ = 0;
		headPrevVel_ = headOff_ = headVel_ = headJitter_ = {}; headShake_ = 0; headSeenImpact_ = 0;
		fadeIn_ = 1.3f;
		hud_ = HudMotion{};
		introT_ = resume ? kIntro : 0.0f;
		orbitAngle_ = 0; orbiting_ = false; finishBlend_ = 0;
		soundsFresh_ = true;
		airTime_ = camDip_ = camDipVel_ = camShake_ = camRoll_ = dipSpeed_ = 0;
		if (arcadeMode_) { arcade_.start(stage_, cars_[carIndex_], (ArcadeDifficulty)arcadeDifficulty_); arcadeHud_ = ArcadeHud{}; arcadeHud_.lastTick = (int)std::ceil(arcade_.clock); }
		if (careerMode_ && career_.car()) career_.applyEffects(*career_.car(), car_, cars_[carIndex_]);
		particles_.clear();
		tyreMarks_.clear();
		snapshots_.clear();
		accumulator_ = 0;
		seenBackfire_ = seenShift_ = seenImpact_ = 0;

		if (auto_.damagePercent > 0) {
			const float k = auto_.damagePercent * 0.01f;
			const std::pair<int, float> bent[] = { { dent::Front, 0.8f }, { dent::FrontLeft, 1.0f }, { dent::FrontRight, 0.4f }, { dent::Left, 0.8f }, { dent::RearRight, 0.7f }, { dent::Roof, 0.5f } };
			for (const auto& [zone, much] : bent) car_.dents.atLeast(zone, much * k);
			if (k > 0.6f) car_.lightsBroken |= 1;
		}

		// Settle the suspension before anyone sees it.
		DriveInput hold; hold.brake = 1; hold.handbrake = true;
		for (int i = 0; i < 90; ++i) {
			car_.update(kStep, hold, stage_);
			stage_.nearbyStatics(car_.position(), 30, statics_);
			physics_.step(kStep, statics_);
			car_.postStep(kStep);
		}
		curVisual_ = prevVisual_ = renderVisual_ = remoteVisual_ = car_.visual();
		run_.progress = stage_.project(car_.position(), run_.hint, &run_.lateral);
		run_.lastOnRoadS = run_.progress;
		if (careerMode_) { career_.seenImpacts_ = car_.impactCount; car_.telemetryMut() = VehicleTelemetry{}; careerReward_ = 0; }

		if (resume) {
			const auto& r = *resume;
			run_.stageTime = r.value("time", 0.0);
			run_.progress = r.value("progress", 0.0f);
			run_.penalties = r.value("penalties", 0.0);
			run_.resets = r.value("resets", 0);
			run_.splitIndex = r.value("splitIndex", 0);
			run_.splitTimes[0] = r.value("split0", 0.0f);
			run_.splitTimes[1] = r.value("split1", 0.0f);
			if (role == Role::Driver && r.contains("pos")) {
				auto p = r["pos"]; auto q = r["rot"];
				pe::Quat rot(q[3].get<float>(), q[0].get<float>(), q[1].get<float>(), q[2].get<float>());
				car_.resetTo({ p[0], p[1].get<float>() + 0.3f, p[2] }, yawOf(rot));
			}
			for (size_t i = 0; i < notes_.size(); ++i)
				if (notes_[i].s < run_.progress + 30) { run_.calls[i].called = true; run_.calls[i].passed = notes_[i].s < run_.progress; }
			run_.resumeFromSnapshot = true;
		}

		run_.phase = online ? RunPhase::WaitingPartner : RunPhase::Countdown;
		run_.countdown = resume ? 3.5f : 4.0f;
		if (online) session_.sendStageEvent({ {"kind", "loaded"} });

		camInit_ = false;
		camMode_ = arcadeMode_ ? 0 : settings().defaultCamera;   // arcade is played from behind
		navView_ = auto_.navView >= 0 ? auto_.navView : 0;
		synth::setPaused(false);
		screen_ = Screen::Stage;
		ui::resetFocus();
		if (!resume) voice_.sayOne("goodluck", true);
		return true;
	}

	void Game::endStage() {
		if (!stage_.loaded()) return;
		car_.destroy();
		physics_.clear();
		world_.setStage(nullptr);
		stage_.unload();
		carRender_.unload();
		particles_.clear();
		voice_.clear();
		synth::setPaused(true);
		notes_.clear();
	}

	// ------------------------------------------------------------------
	// Per-frame
	// ------------------------------------------------------------------
	void Game::stageFrame(float dt) {
		Settings& cfg = settings();
		bool driver = run_.role == Role::Driver;

		// --- UI-level inputs ---
		bool overlay = run_.paused || (run_.phase == RunPhase::Finished && run_.finishedFor > 2.5f);
		if (input::pressed(Action::Pause) && run_.phase != RunPhase::Finished && !run_.partnerLost) {
			run_.paused = !run_.paused;
			if (run_.online) session_.sendPause(run_.paused);
			ui::resetFocus();
		}
		if (!overlay) {
			if (driver && input::pressed(Action::Camera)) camMode_ = (camMode_ + 1) % 4;
			if (!driver && input::pressed(Action::NavView)) navView_ = (navView_ + 1) % 4;
			if (!driver && run_.aiDriver && input::pressed(Action::Camera)) navView_ = (navView_ + 1) % 4;
		}
		if (input::pressed(Action::Debug)) debugOverlay_ = !debugOverlay_;
		if (inputs().pressed(pe::Key::F5) && driver) {
			reloadCars();
			if (carIndex_ < (int)cars_.size()) { car_.applySpec(arcadeMode_ ? arcadeSpec(cars_[carIndex_]) : cars_[carIndex_]); setMessage("Car tuning reloaded", ui::kAccent); }
		}

		// --- Phases ---
		if (!run_.paused) {
			switch (run_.phase) {
			case RunPhase::WaitingPartner:
				run_.waitTimer += dt;
				if (driver && (run_.partnerLoaded || run_.waitTimer > 25.0f || !run_.online)) {
					run_.phase = RunPhase::Countdown;
					if (run_.online) session_.sendStageEvent({ {"kind", "countdown"}, {"seconds", run_.countdown} });
				}
				break;
			case RunPhase::Countdown: {
				run_.countdown -= dt;
				int sec = (int)std::ceil(run_.countdown);
				if (sec != run_.lastBeep && sec <= 3 && sec >= 1) { cue("beep", [&] { voice_.beep(false); }); run_.lastBeep = sec; }
				if (run_.countdown <= 0.0f) {
					run_.phase = RunPhase::Running;
					cue("go", [&] { voice_.beep(true); });
					car_.engineEnabled = true;
					setMessage("GO!", ui::kGood, 1.2f);
				}
				break;
			}
			case RunPhase::Finished:
				run_.finishedFor += dt;
				break;
			default: break;
			}
		}
		if (run_.messageTimer > 0) run_.messageTimer -= dt;

		// --- Simulation (driver owns the car) ---
		if (driver) {
			if (!run_.paused) {
				accumulator_ += dt;
				edgesConsumed_ = false;
				int guard = 0;
				while (accumulator_ >= kStep && guard++ < 12) {
					prevVisual_ = curVisual_;
					simStep(kStep);
					curVisual_ = car_.visual();
					accumulator_ -= kStep;
				}
				if (guard >= 12) accumulator_ = 0;
				renderVisual_ = lerpVisual(prevVisual_, curVisual_, (float)(accumulator_ / kStep));
			}
			if (run_.online) {
				sendTimer_ += dt;
				if (sendTimer_ >= 1.0f / 30.0f) { sendTimer_ = 0; sendCarState(); }
			}
			if (run_.aiCodriver && !run_.paused && (run_.phase == RunPhase::Running || run_.phase == RunPhase::Countdown)) aiCodriver();
		}
		else {
			// Navigator: interpolate the driver's snapshots ~100 ms in the past.
			double now = pe::Window::time();
			double renderTime = now - 0.1;
			if (snapshots_.size() >= 2) {
				size_t i = 0;
				while (i + 2 < snapshots_.size() && snapshots_[i + 1].recvTime < renderTime) ++i;
				const Snapshot& a = snapshots_[i];
				const Snapshot& b = snapshots_[i + 1];
				float t = (float)std::clamp((renderTime - a.recvTime) / std::max(1e-3, b.recvTime - a.recvTime), 0.0, 1.0);
				CarVisual va, vb;
				unpackCar(a.pkt, va);
				unpackCar(b.pkt, vb);
				remoteVisual_ = lerpVisual(va, vb, t);
			}
			else if (!snapshots_.empty()) unpackCar(snapshots_.back().pkt, remoteVisual_);

			if (!run_.paused && run_.phase == RunPhase::Running) {
				// Human navigator calls.
				if (!run_.aiDriver || true) {
					if (input::pressed(Action::CallNote)) {
						for (int i = 0; i < (int)notes_.size(); ++i) {
							if (run_.calls[i].called || notes_[i].sEnd < run_.progress - 5) continue;
							callNote(i, false);
							break;
						}
					}
				}
				if (run_.aiDriver) {
					// Navigator practice: AI drives locally (solo), human calls.
					accumulator_ += dt;
					int guard = 0;
					while (accumulator_ >= kStep && guard++ < 12) {
						prevVisual_ = curVisual_;
						simStep(kStep);
						curVisual_ = car_.visual();
						accumulator_ -= kStep;
					}
					if (guard >= 12) accumulator_ = 0;
					remoteVisual_ = lerpVisual(prevVisual_, curVisual_, (float)(accumulator_ / kStep));
				}
			}
			// Navigator auto-test: call notes like the AI would.
			if ((auto_.netJoin || auto_.selfTest || auto_.gallery) && run_.phase == RunPhase::Running && !run_.paused) aiCodriver();
			if (!run_.online && run_.aiDriver && (run_.phase == RunPhase::Countdown) && !run_.paused) {
				// keep the practice car still during the countdown
				accumulator_ = 0;
			}
		}
		if (run_.partnerLost && run_.online) run_.paused = true;

		updateAudio(dt);
		updateForceFeedback(dt);
		const CarVisual& dv = displayCar();
		if (!run_.paused) {
			bool backfire = false;
			if (driver) { if (run_.backfireSeq != seenBackfire_) { backfire = true; } }
			particles_.emitForCar(dv, cars_[carIndex_], dt, cfg.particleQuality, backfire, world_.env().wetness);
			particles_.emitEngineSmoke(dv, cars_[carIndex_], dt, cfg.particleQuality);
			if (careerMode_ && career_.car() && run_.role == Role::Driver && car_.engineRunning()) {
				const CarCondition& cc = *career_.car();
				const int n = cars_[carIndex_].cylinders;
				particles_.emitExhaust(dv, cars_[carIndex_], pe::Color{ 120, 135, 175, 130 }, blueSmoke(cc, n), dt, cfg.particleQuality);
				particles_.emitExhaust(dv, cars_[carIndex_], pe::Color{ 35, 32, 30, 150 }, blackSmoke(cc, n), dt, cfg.particleQuality);
			}
			updateEffects(dt);
			if (arcadeMode_) arcadeFrame(dt);
			particles_.update(dt);
			tyreMarks_.update(dv, cars_[carIndex_], [this](float x, float z) { return stage_.visualHeightAt(x, z); });
		}
		updateHudMotion(run_.paused ? 0.0f : dt);
		updateCamera(dt);
		if (cockpitCluster()) {
			// Gauges into a texture for the 3D instrument cluster behind the wheel.
			dashRT_.fit(1024, 512);
			beginPicture(dashRT_, pe::Color{ 8, 9, 12, 255 });
			drawDashboard(displayCar(), cars_[carIndex_], { 0, 0, 1024, 512 }, 1.2f);
			endPicture();
		}
		drawStage3D(run_.paused ? 0.0f : dt);
		{
			// Cuts between the outside and the car's inside go through black.
			const bool inCar = (run_.role == Role::Driver && camMode_ >= 2) || (run_.role == Role::Navigator && navView_ != 1);
			float cut = 1.0f;
			if (run_.phase == RunPhase::Countdown || run_.phase == RunPhase::Running) cut = std::fabs(introT_ - kIntro);
			else if (run_.phase == RunPhase::Finished) cut = std::fabs(run_.finishedFor - kFinishOrbit);
			if (inCar && galleryCam_ < 0 && introT_ < kIntro + 0.5f && cut < 0.2f)
				pe::ui::canvas().rect({ 0, 0, pe::ui::screenSize().x, pe::ui::screenSize().y }, maths::fade(pe::Color{ 0, 0, 0, 255 }, 1.0f - cut / 0.2f));
		}
		if (!hideHud_) drawHud();
		if (fadeIn_ > 0.0f) {
			pe::ui::canvas().rect({ 0, 0, pe::ui::screenSize().x, pe::ui::screenSize().y }, maths::fade(pe::Color{ 0, 0, 0, 255 }, std::min(1.0f, fadeIn_)));
			fadeIn_ -= dt * 1.4f;
		}
	}

	// ------------------------------------------------------------------
	// Fixed step
	// ------------------------------------------------------------------
	void Game::driverInput(DriveInput& in, float dt) {
		if (auto_.idle && run_.phase == RunPhase::Running) return;
		if (auto_.hTest && run_.phase == RunPhase::Running) {
			// Scripted H-pattern driver for testing: AI steers and picks the
			// speed, this works clutch, gears and throttle like a person would.
			aiDrive(in);
			float aiThrottle = in.throttle;
			hTestTimer_ += dt;
			in.hGear = -2;
			switch (hTestState_) {
			case 0: // clutch in, first gear
				in.clutch = 1.0f; in.throttle = 0.0f; in.hGear = 1;
				if (hTestTimer_ > 0.6f) { hTestState_ = 1; hTestTimer_ = 0; }
				break;
			case 1: // launch: some revs, let the clutch out over 1.4 s
				in.throttle = 0.5f;
				in.clutch = std::max(0.0f, 1.0f - hTestTimer_ / 1.4f);
				if (hTestTimer_ > 1.5f) { hTestState_ = 2; hTestTimer_ = 0; }
				break;
			case 2: // driving
				in.clutch = 0.0f; in.throttle = aiThrottle;
				if (car_.rpm() > cars_[carIndex_].redline * 0.88f && car_.gear() < (int)cars_[carIndex_].gears.size()) { hTestState_ = 3; hTestTimer_ = 0; hTestTarget_ = car_.gear() + 1; }
				else if (car_.rpm() < cars_[carIndex_].idleRpm * 1.6f && car_.gear() > 1) { hTestState_ = 3; hTestTimer_ = 0; hTestTarget_ = car_.gear() - 1; }
				break;
			case 3: // shift: clutch in, lift, select, then ease the clutch out
				in.throttle = hTestTimer_ < 0.15f ? 0.0f : aiThrottle * 0.6f;
				in.clutch = hTestTimer_ < 0.2f ? 1.0f : std::max(0.0f, 1.0f - (hTestTimer_ - 0.2f) / 0.35f);
				if (hTestTimer_ > 0.12f) in.hGear = hTestTarget_;
				if (hTestTimer_ > 0.6f) { hTestState_ = 2; hTestTimer_ = 0; ++hTestShifts_; }
				break;
			}
			if (!car_.engineRunning()) { in.clutch = 1.0f; in.hGear = 0; in.ignition = true; hTestState_ = 0; hTestTimer_ = 0; ++hTestStalls_; }
			return;
		}
		if (run_.aiDriver) {
			aiDrive(in);
			if (auto_.wild && run_.phase == RunPhase::Running && aiReverse_ <= 0.0f) {
				// Test driver: along the verge on the straights, handbrake turns in the corners.
				const float bend = stage_.sampleAt(run_.progress + 12.0f).curvature, speed = car_.speed();
				if (std::fabs(bend) > 0.02f && speed > 10.0f) {
					in.handbrake = std::fmod(run_.stageTime, 1.6) < 0.35;
					in.throttle = 1.0f; in.brake = 0.0f;
					in.steer = std::clamp(in.steer * 1.5f, -1.0f, 1.0f);
				}
				else if (std::fabs(bend) < 0.006f) in.steer = std::clamp(in.steer + (stage_.halfWidth() - 0.9f - run_.lateral) * 0.06f, -1.0f, 1.0f);
			}
		}
		else in = input::drive();
		// Button presses are edges: the fixed-step loop can run several
		// physics steps per frame, but a press must only count once.
		if (edgesConsumed_) { in.shiftUp = in.shiftDown = in.ignition = false; if (!input::shifterHeld()) in.hGear = -2; }
		edgesConsumed_ = true;
	}

	void Game::simStep(float h) {
		DriveInput in;
		driverInput(in, h);
		if (run_.phase != RunPhase::Running && run_.phase != RunPhase::Finished) {
			in.brake = 1.0f;
			in.handbrake = true;
		}
		if (run_.phase == RunPhase::Finished) {
			// Roll to a stop after the finish line.
			DriveInput ai; aiDrive(ai);
			in.steer = ai.steer;
			in.throttle = 0;
			in.brake = 1.0f;
			in.handbrake = car_.speed() < 1.0f;
		}

		stage_.nearbyStatics(car_.position(), 30.0f, statics_);
		car_.nitro = arcadeMode_ && arcade_.boosting && run_.phase == RunPhase::Running;
		car_.damageLevel = settings().damage;
		car_.update(h, in, stage_);
		physics_.step(h, statics_);
		car_.postStep(h);

		if (car_.pendingShift) { car_.pendingShift = false; ++run_.shiftSeq; synth::triggerShift(); }
		if (car_.pendingBackfires > 0) { synth::triggerBackfire(car_.pendingBackfires); car_.pendingBackfires = 0; ++run_.backfireSeq; }
		if (car_.pendingBlowOff) { car_.pendingBlowOff = false; synth::triggerBlowOff(); }
		if (car_.pendingGrind) { car_.pendingGrind = false; synth::playEffect("grind", 0.8f); setMessage("Crunch! Press the clutch to change gear", ui::kBad, 1.5f); }
		if (car_.pendingStall) { car_.pendingStall = false; synth::triggerShift(); setMessage("STALLED - clutch in or neutral, then Ignition (I)", ui::kBad, 3.0f); }
		if (car_.pendingShifterOff) {
			car_.pendingShifterOff = false;
			synth::playEffect("part_fall");
			setMessage(car_.transmission == 0 ? "The gear lever came off!" : "The gear lever came off! Stuck in this gear", ui::kBad, 4.0f);
		}
		float crash = 0.0f;   // into the bodywork, not a landing
		if (car_.lastImpact > 0.0f) {
			crash = std::hypot(car_.lastImpactLocal.x, car_.lastImpactLocal.z);
			float strength = std::clamp((car_.lastImpact - 2.5f) / 10.0f, 0.15f, 1.0f);
			synth::triggerImpact(strength);
			if (crash > 2.0f) hitSound(car_.position() + car_.rotation() * car_.lastImpactAt, strength);
			run_.impactStrength = strength;
			++run_.impactSeq;
			const pe::Vec3 at = car_.position() + car_.rotation() * car_.lastImpactAt;
			particles_.emitImpact(at, pe::Color{ 150, 140, 120, 180 }, 10);
			if (settings().particleQuality > 0) {
				particles_.emitSparks(at, car_.velocity(), (int)(8 + 40 * strength));
				if (car_.damageLevel > 0 && crash > 4.0f) particles_.emitDebris(at, car_.velocity(), cars_[carIndex_].bodyColor, (int)(4 + 30 * strength));
			}
			car_.lastImpact = 0.0f;
		}
		if (careerMode_ && career_.car() && run_.role == Role::Driver) {
			bool rough = false;
			for (int i = 0; i < 4; ++i) if (car_.wheel(i).contact && surfaceProps(car_.wheel(i).surface).loose) rough = true;
			bool running = run_.phase == RunPhase::Running || run_.phase == RunPhase::Finished;
			for (const std::string& m : career_.simulate(*career_.car(), car_, cars_[carIndex_], h, running, rough)) {
				setMessage(m, ui::kBad, 3.0f);
				const auto says = [&](const char* word) { return m.find(word) != std::string::npos; };
				if (says("Puncture")) synth::playEffect("puncture");
				else if (says("fell off")) synth::playEffect("part_fall");
				else if (says("Timing belt")) synth::playEffect("belt_snap");
				else if (says("seized") || says("threw a rod")) synth::playEffect("engine_seize");
			}
		}

		if (run_.phase == RunPhase::Running) {
			run_.stageTime += h;
		}
		run_.simClock += h;
		updateProgress();
		if (arcadeMode_ && run_.phase == RunPhase::Running) arcadeStep(h, in, crash);

		if (run_.phase == RunPhase::Running && !run_.aiDriver && input::pressed(Action::Reset)) resetToRoad(true, "Reset");
		// The AI can't reverse out of trouble: if it's been stuck, put it back.
		if (run_.phase == RunPhase::Running && run_.aiDriver && !auto_.idle) {
			bool slow = std::fabs(car_.speed()) < 1.0f;
			aiStuckTimer_ = slow ? aiStuckTimer_ + h : (aiReverse_ > 0.0f ? aiStuckTimer_ : 0.0f);
			// After a moment stuck, try reversing out before giving up.
			if (slow && aiReverse_ <= 0.0f) {
				aiSlowTimer_ += h;
				if (aiSlowTimer_ > 1.2f) { aiReverse_ = 1.6f; aiSlowTimer_ = 0; }
			}
			else if (!slow) aiSlowTimer_ = 0;
			if (auto_.selfTest && aiStuckTimer_ > 5.0f && !stuckShotTaken_ && resetShots_ < 4) {
				pendingShot_ = auto_.shotPrefix + "_stuck" + std::to_string(resetShots_++) + ".png";
				stuckShotTaken_ = true;
			}
			if (aiStuckTimer_ > 6.0f) {
				stuckShotTaken_ = false;
				aiStuckTimer_ = 0;
				// Stuck at the same place again: move on a little further.
				bool repeat = std::fabs(run_.progress - aiLastStuckS_) < 25.0f;
				aiLastStuckS_ = run_.progress;
				if (repeat) run_.progress += 20.0f;
				resetToRoad(true, "Stuck");
			}
		}
	}

	void Game::updateProgress() {
		float prev = run_.progress;
		run_.progress = stage_.project(car_.position(), run_.hint, &run_.lateral);
		const float hw = stage_.halfWidth();
		RoadSample rs = stage_.sampleAt(run_.progress);
		pe::Vec3 p = car_.position();

		if (run_.phase == RunPhase::Running) {
			// Splits.
			if (!arcadeMode_ && run_.splitIndex < 2 && run_.progress >= stage_.splitS[run_.splitIndex] && prev < stage_.splitS[run_.splitIndex] + 50) {
				run_.splitTimes[run_.splitIndex] = (float)(run_.stageTime + run_.penalties);
				auto best = leaderboard_.bestSplits(stage_.def.id);
				std::string msg = "SPLIT " + std::to_string(run_.splitIndex + 1) + "  " + ui::formatTime(run_.splitTimes[run_.splitIndex]);
				pe::Color c = ui::kAccent;
				if ((int)best.size() > run_.splitIndex) {
					double d = run_.splitTimes[run_.splitIndex] - best[run_.splitIndex];
					msg += "   " + ui::formatTime(d, true);
					c = d <= 0 ? ui::kGood : ui::kBad;
				}
				// Split deltas go to the navigator in co-op (they relay them).
				if (!run_.online || run_.role == Role::Navigator) setMessage(msg, c, 3.0f);
				else setMessage("SPLIT " + std::to_string(run_.splitIndex + 1), ui::kAccent, 2.0f);
				run_.splitIndex++;
				cue("split");
			}
			// Finish.
			if (run_.progress >= stage_.finishS && std::fabs(run_.lateral) < hw + 15.0f) {
				if (arcadeMode_) { arcadeEnd(); return; }
				finishRun();
			}

			// Off-road / cut tracking.
			bool onRoad = std::fabs(run_.lateral) < hw + 1.2f;
			if (onRoad) {
				// Rejoined much further along the road than the distance we
				// actually drove off it: that's a cut corner.
				float gain = run_.progress - run_.lastOnRoadS;
				if (!arcadeMode_ && run_.offRoadTimer > 0.0f && gain > 25.0f && gain > run_.offRoadDist * 1.3f) {
					run_.cuts++;
					run_.penalties += 2.0;
					setMessage("Corner cut  +2s", ui::kBad, 2.0f);
					cue("penalty");
				}
				run_.lastOnRoadS = run_.progress;
				run_.offRoadTimer = 0.0f;
				run_.offRoadDist = 0.0f;
			}
			else {
				run_.offRoadTimer += kStep;
				run_.offRoadDist += glm::length(car_.velocity()) * kStep;
			}
			bool lost = std::fabs(run_.lateral) > hw + 28.0f || p.y < rs.pos.y - 7.0f;
			run_.lostTimer = lost ? run_.lostTimer + kStep : 0.0f;
			if (auto_.selfTest && run_.lostTimer > 2.0f && run_.lostTimer < 2.0f + kStep * 1.5f && resetShots_ < 4)
				pendingShot_ = auto_.shotPrefix + "_lost" + std::to_string(resetShots_++) + ".png";
			// Arcade mode doesn't leave anyone sitting in a ditch.
			if (run_.lostTimer > (arcadeMode_ ? 1.0f : 2.5f)) { run_.lostTimer = 0; resetToRoad(true, "Off course"); }
			if (car_.timeUpsideDown > (arcadeMode_ ? 0.8f : 3.0f)) resetToRoad(true, "Rolled");
		}

		// Notes: passed / missed, HUD queue cleanup.
		for (size_t i = 0; i < notes_.size(); ++i) {
			NoteCallState& c = run_.calls[i];
			if (!c.passed && notes_[i].s < run_.progress - 3.0f) {
				c.passed = true;
				if (!c.called && run_.phase == RunPhase::Running && (run_.role == Role::Navigator || run_.online)) ++run_.missedCalls;
				if (!c.called) c.called = true; // too late now
			}
		}
		while (!run_.hudNotes.empty() && notes_[run_.hudNotes.front()].sEnd < run_.progress - 8.0f) run_.hudNotes.pop_front();
	}

	void Game::resetToRoad(bool penalty, const char* why) {
		pe::Vec3 cp = car_.position();
		log::info("reset: %s at s=%.0f lat=%.1f speed=%.1f pos=(%.0f,%.1f,%.0f) up=%.2f", why, run_.progress, run_.lateral, car_.speed() * 3.6f, cp.x, cp.y, cp.z, car_.up().y);
		float s = std::max(stage_.startS - 10.0f, run_.progress - 6.0f);
		RoadSample rs = stage_.sampleAt(s);
		float yaw = std::atan2(rs.dir.x, rs.dir.y);
		car_.resetTo({ rs.pos.x, rs.pos.y + 0.9f, rs.pos.z }, yaw, arcadeMode_ ? 9.0f : 0.0f);
		run_.hint = -1;
		run_.offRoadTimer = 0;
		run_.offRoadDist = 0;
		run_.lostTimer = 0;
		run_.lastOnRoadS = s;
		if (arcadeMode_) {
			// It costs the combo and the time it took, nothing more.
			arcade_.reset();
			run_.resets++;
		}
		else if (penalty && run_.phase == RunPhase::Running) {
			cue("penalty");
			run_.penalties += 5.0;
			run_.resets++;
			setMessage(std::string(why) + "  +5s", ui::kBad, 2.5f);
			if (run_.online) session_.sendStageEvent({ {"kind", "message"}, {"text", std::string(why) + "  +5s"} });
		}
		prevVisual_ = curVisual_ = car_.visual();
	}

	void Game::finishRun() {
		if (run_.phase == RunPhase::Finished) return;
		run_.phase = RunPhase::Finished;
		run_.finishedFor = 0;
		run_.finishTime = run_.stageTime + run_.penalties;
		setMessage("FINISH  " + ui::formatTime(run_.finishTime), ui::kAccent, 4.0f);
		voice_.sayOne("finished");
		cue("finish");
		if (run_.online && run_.role == Role::Driver) {
			session_.sendStageEvent({ {"kind", "finish"}, {"stageTime", run_.stageTime}, {"penalties", run_.penalties},
				{"resets", run_.resets}, {"cuts", run_.cuts}, {"split0", run_.splitTimes[0]}, {"split1", run_.splitTimes[1]} });
		}
		rallyRecordStage();
		if (!run_.recorded && !auto_.selfTest) {
			RunRecord r;
			r.time = run_.finishTime;
			r.penalties = run_.penalties;
			r.resets = run_.resets;
			std::string me = settings().playerName;
			std::string partner = run_.online ? session_.partnerName() : (run_.aiDriver ? "AI" : "AI co-driver");
			r.driver = run_.role == Role::Driver ? me : partner;
			r.navigator = run_.role == Role::Driver ? partner : me;
			r.car = cars_[carIndex_].name;
			r.date = todayString();
			r.splits = { run_.splitTimes[0], run_.splitTimes[1] };
			run_.rank = leaderboard_.add(stage_.def.id, r);
			run_.recorded = true;
		}
		if (careerMode_) careerStageDone(true);
	}

	void Game::startRally(int event) {
		rally_ = RallyState{};
		if (eventStages_.empty()) return;
		rally_.active = true;
		rally_.event = std::clamp(event, 0, (int)eventStages_.size() - 1);
		rally_.stages = eventStages_[rally_.event];
		rally_.count = (int)rally_.stages.size();
	}

	std::string Game::rallyBoardId(int event) const {
		return "rally_" + ((event >= 0 && event < (int)eventNames_.size()) ? eventNames_[event] : std::string("all"));
	}

	void Game::rallyRecordStage() {
		if (!rally_.active) return;
		if ((int)rally_.stageTimes.size() > rally_.index) return; // already counted
		rally_.stageTimes.push_back(run_.finishTime);
		rally_.total += run_.finishTime;
		bool last = rally_.index + 1 >= rally_.count;
		if (last && !rally_.recorded && !auto_.selfTest) {
			RunRecord r;
			r.time = rally_.total;
			std::string me = settings().playerName;
			std::string partner = run_.online ? session_.partnerName() : (run_.aiDriver ? "AI" : "AI co-driver");
			r.driver = run_.role == Role::Driver ? me : partner;
			r.navigator = run_.role == Role::Driver ? partner : me;
			r.car = cars_[carIndex_].name;
			r.date = todayString();
			r.splits = rally_.stageTimes;
			run_.rank = leaderboard_.add(rallyBoardId(rally_.event), r);
			rally_.recorded = true;
		}
	}

	// ------------------------------------------------------------------
	// AI
	// ------------------------------------------------------------------
	void Game::aiDrive(DriveInput& in) {
		const CarSpec& spec = cars_[carIndex_];
		float speed = car_.speed();
		pe::Vec3 pos = car_.position();
		// Shorter look-ahead in tight corners so the AI doesn't cut the inside,
		// and aim a little wide of the centre line.
		float kHere = std::fabs(stage_.sampleAt(run_.progress + 6.0f).curvature);
		float look = std::clamp(3.5f + speed * 0.45f, 4.5f, 26.0f) / (1.0f + kHere * 25.0f);
		look = std::max(look, 3.0f);
		RoadSample t = stage_.sampleAt(run_.progress + look);
		float wide = std::clamp(kHere * 40.0f, 0.0f, 1.2f) * (t.curvature > 0 ? 1.0f : -1.0f); // + = toward the right
		pe::Vec3 aim = { t.pos.x + t.right.x * wide, t.pos.y, t.pos.z + t.right.y * wide };
		pe::Vec3 local = glm::inverse(car_.rotation()) * (aim - pos);
		float angle = std::atan2(-local.x, std::max(0.5f, local.z));
		float maxSteer = spec.maxSteerDeg * maths::kDegToRad;
		in.steer = std::clamp(angle * 1.6f / maxSteer, -1.0f, 1.0f);

		// Target speed from upcoming curvature and grip.
		float vmax = 55.0f;
		float horizon = std::max(50.0f, speed * 3.5f);
		for (float d = 0; d < horizon; d += 4.0f) {
			RoadSample q = stage_.sampleAt(run_.progress + d);
			int idx = std::clamp((int)(run_.progress + d), 0, (int)stage_.samples.size() - 1);
			float k = 0;
			for (int j = std::max(0, idx - 6); j <= std::min((int)stage_.samples.size() - 1, idx + 6); ++j) k = std::max(k, std::fabs(stage_.samples[j].curvature));
			float mu = surfaceProps(q.surface).friction * spec.grip * stage_.gripMultiplier(q.surface);
			float vc = std::sqrt(mu * 9.81f * 0.6f / std::max(k, 1e-4f));
			float decel = mu * 9.81f * 0.42f;
			float allowed = std::sqrt(vc * vc + 2.0f * decel * d);
			vmax = std::min(vmax, allowed);
		}
		for (auto& j : stage_.def.jumps) {
			float d = j.at - run_.progress;
			if (d > 0 && d < 80) vmax = std::min(vmax, 24.0f);
		}
		in.throttle = std::clamp((vmax - speed) * 0.35f, 0.0f, 1.0f);
		in.brake = std::clamp((speed - vmax) * 0.25f, 0.0f, 1.0f);
		if (speed < 3.0f && run_.phase == RunPhase::Running) { in.throttle = std::max(in.throttle, 0.6f); in.brake = 0; }
		in.handbrake = false;
		in.nitro = arcadeMode_ && speed > 8.0f && vmax - speed > 4.0f && std::fabs(in.steer) < 0.25f && arcade_.nitro > (arcade_.boosting ? 0.0f : 0.35f);
		// Backing out of trouble: reverse with opposite lock.
		if (aiReverse_ > 0.0f && run_.phase == RunPhase::Running) {
			aiReverse_ -= 1.0f / 120.0f;
			in.throttle = 0.0f;
			in.brake = 0.8f;
			in.steer = -in.steer;
		}
	}

	void Game::aiCodriver() {
		float speed = std::max(6.0f, std::fabs(displayCar().speed));
		float lead = std::clamp(speed * 4.0f, 70.0f, 250.0f);
		if (voice_.busy()) return;
		for (int i = 0; i < (int)notes_.size(); ++i) {
			if (run_.calls[i].called) continue;
			if (notes_[i].sEnd < run_.progress - 3) continue;
			if (notes_[i].s - run_.progress <= lead) {
				callNote(i, false);
				// Chain "into"/"and" calls like a real co-driver.
				if ((notes_[i].link == "into" || notes_[i].link == "and") && i + 1 < (int)notes_.size()) callNote(i + 1, false);
			}
			break;
		}
	}

	void Game::callNote(int idx, bool fromNetwork) {
		if (idx < 0 || idx >= (int)notes_.size()) return;
		NoteCallState& c = run_.calls[idx];
		if (c.called && !(fromNetwork && !c.passed)) return;
		bool alreadyCalled = c.called;
		c.called = true;
		if (!alreadyCalled) carRender_.turnPage();
		const PaceNote& n = notes_[idx];
		float dist = n.s - run_.progress;
		float speed = std::max(4.0f, std::fabs(displayCar().speed));
		c.callDistance = dist;
		c.callTime = dist / speed;
		bool human = (run_.role == Role::Navigator && !run_.aiCodriver && !auto_.netJoin) || (run_.role == Role::Driver && fromNetwork);
		if (human || run_.role == Role::Navigator || fromNetwork) {
			if (dist < 0 || c.callTime < 1.5f) ++run_.lateCalls;
			else if (c.callTime > 7.0f && dist > 120.0f) ++run_.earlyCalls;
			else ++run_.goodCalls;
		}
		else ++run_.goodCalls;
		// Only the AI co-driver speaks. With a human co-driver (co-op, or
		// navigator practice) the driver gets the icons and the humans talk.
		bool aiCalling = run_.aiCodriver && run_.role == Role::Driver && !fromNetwork;
		if (aiCalling && settings().aiCodriverVoice && !alreadyCalled) voice_.say(noteWords(n));
		if (std::find(run_.hudNotes.begin(), run_.hudNotes.end(), idx) == run_.hudNotes.end()) {
			run_.hudNotes.push_back(idx);
			std::sort(run_.hudNotes.begin(), run_.hudNotes.end());
		}
		if (run_.role == Role::Navigator && run_.online && !fromNetwork) session_.sendNoteCall(idx);
		run_.navCursor = std::max(run_.navCursor, idx + 1);
	}

	// ------------------------------------------------------------------
	// Network sync
	// ------------------------------------------------------------------
	void Game::sendCarState() {
		CarStatePacket p{};
		p.seq = ++sendSeq_;
		p.simTime = run_.simClock;
		p.stageTime = (float)run_.stageTime;
		p.progress = run_.progress;
		p.phase = (uint8_t)run_.phase;
		p.paused = run_.paused ? 1 : 0;
		packCar(curVisual_, p);
		p.resets = (uint8_t)std::min(255, run_.resets);
		p.splitIndex = (uint8_t)run_.splitIndex;
		p.penalties = (float)run_.penalties;
		p.splitTimes[0] = run_.splitTimes[0];
		p.splitTimes[1] = run_.splitTimes[1];
		p.backfireSeq = run_.backfireSeq;
		p.shiftSeq = run_.shiftSeq;
		p.impactSeq = run_.impactSeq;
		p.impactStrength = run_.impactStrength;
		p.cuts = (uint16_t)run_.cuts;
		session_.sendCarState(p);
	}

	void Game::receiveCarState(const CarStatePacket& p) {
		if (!snapshots_.empty() && p.seq <= snapshots_.back().pkt.seq) return;
		snapshots_.push_back({ p, pe::Window::time() });
		while (snapshots_.size() > 12) snapshots_.pop_front();

		if (run_.phase != RunPhase::Finished) {
			run_.stageTime = p.stageTime;
			RunPhase dp = (RunPhase)p.phase;
			if (dp == RunPhase::Running && (run_.phase == RunPhase::Countdown || run_.phase == RunPhase::WaitingPartner)) run_.phase = RunPhase::Running;
		}
		float prevProgress = run_.progress;
		run_.progress = p.progress;
		if (p.splitIndex > run_.splitIndex) {
			int idx = p.splitIndex - 1;
			run_.splitIndex = p.splitIndex;
			cue("split");
			run_.splitTimes[0] = p.splitTimes[0];
			run_.splitTimes[1] = p.splitTimes[1];
			auto best = leaderboard_.bestSplits(stage_.def.id);
			std::string msg = "SPLIT " + std::to_string(idx + 1) + "  " + ui::formatTime(run_.splitTimes[idx]);
			pe::Color c = ui::kAccent;
			if ((int)best.size() > idx) {
				double d = run_.splitTimes[idx] - best[idx];
				msg += "   " + ui::formatTime(d, true);
				c = d <= 0 ? ui::kGood : ui::kBad;
			}
			setMessage(msg, c, 3.5f);
		}
		run_.penalties = p.penalties;
		run_.resets = p.resets;
		run_.cuts = p.cuts;
		(void)prevProgress;
		// Mark passed/missed notes on the navigator side too.
		for (size_t i = 0; i < notes_.size(); ++i) {
			NoteCallState& c = run_.calls[i];
			if (!c.passed && notes_[i].s < run_.progress - 3.0f) {
				c.passed = true;
				if (!c.called && run_.phase == RunPhase::Running) ++run_.missedCalls;
				c.called = true;
			}
		}
		while (!run_.hudNotes.empty() && notes_[run_.hudNotes.front()].sEnd < run_.progress - 8.0f) run_.hudNotes.pop_front();
	}

	// ------------------------------------------------------------------
	// Camera & audio
	// ------------------------------------------------------------------
	void Game::updateEffects(float dt) {
		const CarVisual& v = displayCar();
		const int quality = settings().particleQuality;
		// Landing after a jump: a ring of dust, and the camera sinks.
		if (v.wheelContact == 0) { airTime_ += dt; dipSpeed_ = std::max(dipSpeed_, -v.velocity.y); }
		else {
			if (airTime_ > 0.25f && dipSpeed_ > 1.0f) {
				const float hard = std::min(1.0f, dipSpeed_ / 8.0f);
				camDipVel_ -= 3.2f * hard;
				headVel_.y -= 0.7f * hard;
				camShake_ = std::max(camShake_, 0.10f * hard);
				synth::playEffect("landing", 0.3f + 0.7f * hard);
				bumpCooldown_ = 0.4f;
				const Surface under = (Surface)v.wheelSurface[0];
				if (quality > 0) particles_.emitLanding(v.position - pe::Vec3{ 0, cars_[carIndex_].halfExtents.y, 0 }, v.velocity, surfaceProps(under).dust, hard * (quality > 1 ? 1.0f : 0.4f));
			}
			airTime_ = dipSpeed_ = 0;
		}
		// Confetti cannons for the first seconds after the finish.
		if (run_.phase == RunPhase::Finished && run_.finishedFor < 3.5f && quality > 0 && !(arcadeMode_ && arcade_.timeUp)) {
			const float before = run_.finishedFor - dt;
			for (float at : { 0.0f, 0.7f, 1.3f, 2.1f, 2.9f }) {
				if (before >= at || run_.finishedFor < at) continue;
				const pe::Vec3 side = maths::at(glm::mat4_cast(v.rotation), pe::Vec3{ 1, 0, 0 });
				for (float s : { -1.0f, 1.0f }) particles_.emitConfetti(v.position + side * (4.0f * s) + pe::Vec3{ 0, 0.5f, 0 }, v.velocity * 0.8f + side * (-2.5f * s) + pe::Vec3{ 0, 9, 0 }, quality > 1 ? 70 : 25);
			}
		}
	}

	// Before the start the camera flies round the car and settles behind it (or
	// cuts to the inside); after the finish it goes round it once more.
	void Game::orbitCamera(float dt, bool inCar) {
		const CarVisual& v = displayCar();
		const bool waiting = run_.phase == RunPhase::WaitingPartner && introT_ < kIntro;
		if (waiting) orbitAngle_ += dt * 0.15f;
		if (!run_.paused && run_.phase == RunPhase::Countdown) introT_ += dt;
		if (run_.phase == RunPhase::Running && introT_ < kIntro + 1.0f) introT_ += dt;
		const bool intro = waiting || (run_.phase == RunPhase::Countdown && introT_ < kIntro);
		const float after = run_.phase == RunPhase::Finished ? run_.finishedFor - kFinishOrbit : -1.0f;
		orbiting_ = intro || after >= 0.0f;
		if (!orbiting_) return;

		float angle, back, height, own;   // own: how much of the usual camera is left
		if (intro) {
			const float t = anim::smooth(introT_ / kIntro);
			angle = (2.7f + orbitAngle_) * (1.0f - t);
			back = 8.0f - 1.6f * t; height = 1.1f + 1.2f * t;
			own = inCar ? 0.0f : anim::smooth((introT_ / kIntro - 0.6f) / 0.4f);
		}
		else {
			angle = 0.6f + 0.32f * after;
			back = 6.6f; height = 1.7f;
			own = inCar ? 0.0f : 1.0f - anim::smooth(after / 1.2f);
		}
		// A long narrow loop rather than a circle: it stays over the road, clear of the trees.
		const pe::Vec3 ahead = { std::sin(camYaw_), 0, std::cos(camYaw_) }, side = { ahead.z, 0, -ahead.x };
		const float wide = std::min(back, stage_.halfWidth() + 1.0f);
		pe::Vec3 at = v.position - ahead * (std::cos(angle) * back) - side * (std::sin(angle) * wide) + pe::Vec3{ 0, height, 0 };
		at.y = std::max(at.y, stage_.heightAt(at.x, at.z) + 0.5f);
		cam_.position = glm::mix(at, cam_.position, own);
		cam_.target = glm::mix(v.position + pe::Vec3{ 0, 0.6f, 0 }, cam_.target, own);
		cam_.up = { 0, 1, 0 };
		cam_.fovY = 55.0f + (cam_.fovY - 55.0f) * own;
	}

	void Game::updateCamera(float dt) {
		const CarVisual& v = displayCar();
		pe::Mat4 rot = glm::mat4_cast(v.rotation);
		pe::Vec3 fwd = maths::at(rot, pe::Vec3{ 0, 0, 1 });
		pe::Vec3 up = maths::at(rot, pe::Vec3{ 0, 1, 0 });
		float carYaw = std::atan2(fwd.x, fwd.z);
		if (!camInit_) { camYaw_ = carYaw; camInit_ = true; camPos_ = v.position; }
		float dy = carYaw - camYaw_;
		while (dy > maths::kPi) dy -= 2 * maths::kPi;
		while (dy < -maths::kPi) dy += 2 * maths::kPi;
		camYaw_ += dy * std::min(1.0f, dt * 5.0f);
		pe::Vec3 flat = { std::sin(camYaw_), 0, std::cos(camYaw_) };
		bool lookBack = input::down(Action::LookBack) && run_.role == Role::Driver;
		if (lookBack) flat = -flat;

		int mode;
		if (run_.role == Role::Driver) mode = camMode_;
		else mode = navView_ == 1 ? 0 : 4; // navigator: chase or co-driver seat
		float speed = glm::length(v.velocity);
		float fov = settings().fov + std::clamp(speed - 15.0f, 0.0f, 30.0f) * 0.2f;
		if (arcadeMode_) fov += 12.0f * arcadeHud_.boost;

		// Gallery / photo cameras (marketing screenshots).
		if (galleryCam_ >= 0) {
			orbiting_ = false;
			pe::Vec3 f = maths::unit(pe::Vec3{ fwd.x, 0, fwd.z });
			pe::Vec3 rt = { -f.z, 0, f.x }; // car's right, flattened
			pe::Vec3 c = v.position;
			pe::Vec3 pos = c, look = c + pe::Vec3{ 0, 0.5f, 0 };
			float gf = 45.0f;
			switch (galleryCam_) {
			case 0: pos = (c + f * 7.5f) + (rt * 3.2f) + pe::Vec3{ 0, 0.9f, 0 }; break;           // low front three-quarter
			case 1: pos = (c + rt * (-7.5f)) + (f * 1.5f) + pe::Vec3{ 0, 1.3f, 0 }; break;         // side
			case 2: { RoadSample rs = stage_.sampleAt(run_.progress + 24.0f);                                                              // roadside, car approaching
				pos = { rs.pos.x + rs.right.x * (stage_.halfWidth() + 3.5f), rs.pos.y + 1.5f, rs.pos.z + rs.right.y * (stage_.halfWidth() + 3.5f) }; gf = 38.0f; } break;
			case 3: pos = (c - f * 15.0f) + pe::Vec3{ 0, 8.0f, 0 }; look = c + f * 8.0f; gf = 55.0f; break; // helicopter
			default: pos = (c - f * 5.5f) + (rt * 1.6f) + pe::Vec3{ 0, 0.45f, 0 }; look = (c + f * 12.0f) + pe::Vec3{ 0, 0.6f, 0 }; gf = 60.0f; break; // low rear
			}
			pos.y = std::max(pos.y, stage_.heightAt(pos.x, pos.z) + 0.4f);
			cam_.position = pos; cam_.target = look; cam_.up = { 0, 1, 0 }; cam_.fovY = gf;
			return;
		}

		// Head movement for the in-car views: the head lags the car's
		// acceleration (spring-damper), jiggles on rough ground and jolts on impacts.
		{
			float k = settings().headMovement;
			pe::Vec3 accel = dt > 1e-4f ? ((v.velocity - headPrevVel_) * (1.0f / dt)) : pe::Vec3{};
			headPrevVel_ = v.velocity;
			if (glm::length(accel) > 120.0f) accel = {};   // resets / teleports
			pe::Mat4 inv = glm::transpose(rot);
			pe::Vec3 la = maths::at(inv, accel);         // car-local acceleration
			pe::Vec3 target = { std::clamp(-la.x * 0.004f, -0.05f, 0.05f), std::clamp(-la.y * 0.002f, -0.03f, 0.03f), std::clamp(-la.z * 0.004f, -0.05f, 0.05f) };
			float st = std::min(dt, 0.05f);
			pe::Vec3 force = ((target - headOff_) * 90.0f) - headVel_ * 12.0f;
			headVel_ = headVel_ + force * st;
			headOff_ = headOff_ + headVel_ * st;
			if (run_.impactSeq != headSeenImpact_) { headSeenImpact_ = run_.impactSeq; headShake_ = std::max(headShake_, run_.impactStrength * 0.05f); camShake_ = std::max(camShake_, run_.impactStrength * 0.28f); }
			int loose = 0;
			for (int i = 0; i < 4; ++i) if ((v.wheelContact & (1 << i)) && surfaceProps((Surface)v.wheelSurface[i]).loose) ++loose;
			float rough = (loose / 4.0f) * std::min(1.0f, speed / 30.0f) * 0.004f;
			float sh = headShake_ + rough;
			headJitter_ = { (randomInt(-100, 100) / 100.0f) * sh, (randomInt(-100, 100) / 100.0f) * sh, 0 };
			headShake_ *= std::max(0.0f, 1.0f - dt * 6.0f);
			if (k <= 0.0f) { headOff_ = headVel_ = headJitter_ = {}; }
		}
		auto attach = [&](pe::Vec3 local, float pitchDown) {
			float k = settings().headMovement;
			local = local + (headOff_ + headJitter_) * k;
			pe::Vec3 eye = v.position + maths::at(rot, local);
			pe::Vec3 dir = maths::unit(fwd - up * pitchDown);
			if (lookBack) dir = -dir;
			cam_.position = eye;
			cam_.target = eye + dir;
			cam_.up = maths::unit(glm::mix(pe::Vec3{ 0, 1, 0 }, up, 0.6f));
		};

		switch (mode) {
		case 0:
		case 1: {
			float back = mode == 0 ? 6.4f : 4.4f, height = mode == 0 ? 2.3f : 1.65f;
			pe::Vec3 desired = (v.position - flat * back) + pe::Vec3{ 0, height, 0 };
			float k = std::min(1.0f, dt * 9.0f);
			camPos_ = glm::mix(camPos_, desired, k);
			// Snap if far away (resets / teleports).
			if (glm::distance(camPos_, desired) > 25.0f) camPos_ = desired;
			float ground = stage_.heightAt(camPos_.x, camPos_.z) + 0.5f;
			if (camPos_.y < ground) camPos_.y = ground;
			cam_.position = camPos_;
			cam_.target = (v.position + pe::Vec3{ 0, 0.9f, 0 }) + flat * 2.5f;
			// It leans into corners, sinks on landings and shakes on hits.
			const float amount = settings().headMovement, st = std::min(dt, 0.05f);
			camDipVel_ += (-camDip_ * 120.0f - camDipVel_ * 10.0f) * st;
			camDip_ += camDipVel_ * st;
			camRoll_ = anim::follow(camRoll_, std::clamp(dy * 0.28f, -0.07f, 0.07f), 5.0f, dt);
			camShake_ = anim::follow(camShake_, 0.0f, 6.0f, dt);
			const pe::Vec3 shake = pe::Vec3{ randomInt(-100, 100), randomInt(-100, 100), randomInt(-100, 100) } * (0.01f * camShake_ * (run_.paused ? 0.0f : 1.0f));
			cam_.position += (shake + pe::Vec3{ 0, camDip_, 0 }) * amount;
			cam_.target += (shake * 0.6f + pe::Vec3{ 0, camDip_ * 0.5f, 0 }) * amount;
			cam_.up = maths::at(maths::turn(flat, camRoll_ * amount), pe::Vec3{ 0, 1, 0 });
			break;
		}
		case 2: attach(carRender_.bonnetEye(), 0.04f); fov -= 4; break;
		case 3: attach(carRender_.driverEye() + pe::Vec3{ 0, settings().seatHeight, settings().seatForward }, 0.1f); fov -= 8; break;
		case 4: attach(carRender_.codriverEye(), 0.1f); fov -= 6; break;
		}
		cam_.fovY = fov;
		orbitCamera(dt, mode >= 2);
	}

	void Game::updateAudio(float dt) {
		const CarVisual& v = displayCar();
		const CarSpec& spec = cars_[carIndex_];
		Settings& cfg = settings();
		synth::CarAudioParams p;
		p.rpm = v.rpm;
		p.idleRpm = spec.idleRpm;
		p.redline = spec.redline;
		p.cylinders = spec.cylinders;
		p.throttle = v.throttle;
		p.boost = spec.turbo ? v.boost : 0.0f;
		p.speed = glm::length(v.velocity);
		float gravel = 0, skid = 0, snow = 0, grass = 0;
		int contact = 0;
		for (int i = 0; i < 4; ++i) {
			if (!(v.wheelContact & (1 << i))) continue;
			++contact;
			Surface s = (Surface)v.wheelSurface[i];
			float slip = v.wheelSlip[i];
			if (s == Surface::Gravel || s == Surface::Dirt || s == Surface::Mud) gravel += 0.5f + slip;
			else if (s == Surface::Tarmac) skid = std::max(skid, std::max(0.0f, slip - 0.2f) * 1.3f);
			else if (s == Surface::Snow) snow += 0.4f + slip;
			else if (s == Surface::Grass) grass += 0.5f + slip;
		}
		if (contact) { gravel /= contact; snow /= contact; grass /= contact; }
		p.gravel = std::clamp(gravel, 0.0f, 1.0f);
		p.tarmacSkid = std::clamp(skid, 0.0f, 1.0f);
		p.snow = std::clamp(snow, 0.0f, 1.0f);
		p.grass = std::clamp(grass, 0.0f, 1.0f);
		p.rain = (world_.env().precipitation && !world_.env().snowfall) ? 1.0f : 0.0f;
		int onTarmac = 0;
		for (int i = 0; i < 4; ++i) if ((v.wheelContact & (1 << i)) && (Surface)v.wheelSurface[i] == Surface::Tarmac) ++onTarmac;
		p.tarmac = onTarmac / 4.0f;
		p.engineVolume = cfg.engineVolume;
		p.effectsVolume = cfg.effectsVolume;
		bool localCar = run_.role == Role::Driver || run_.aiDriver;
		bool engineOn = localCar ? car_.engineRunning() : true;
		p.engineOn = engineOn;
		p.interior = (run_.role == Role::Driver && camMode_ >= 2) || (run_.role == Role::Navigator && navView_ != 1);
		const Environment& weather = world_.env();
		p.wet = contact && weather.wetness > 0.3f && !weather.snowfall ? std::min(1.0f, weather.wetness) * contact / 4.0f : 0.0f;
		p.bridge = contact && stage_.sampleAt(run_.progress).bridge ? 1.0f : 0.0f;
		p.drag = contact && v.wheelMissing ? 1.0f : 0.0f;
		p.brakeSqueal = contact && v.brake > 0.4f && p.speed > 0.8f && p.speed < 9.0f ? v.brake : 0.0f;
		if (localCar && careerMode_ && career_.car()) p.steam = std::clamp((career_.car()->engineTemp - 108.0f) / 20.0f, 0.0f, 1.0f);

		// The stage around the car: its own ambience and the crowd, unless recorded ones exist.
		const bool recordedAmbience = sfx_.hasLoop("day") || sfx_.hasLoop("night") || sfx_.hasLoop(stage_.def.environment)
			|| sfx_.hasLoop(stage_.def.environment + (weather.night ? "_night" : "_day"));
		if (!recordedAmbience) {
			const std::string& setting = stage_.def.environment;
			p.ambience = setting == "snow" ? 4 : weather.night ? 2 : setting == "mountain" ? 3 : 1;
			p.ambienceGain = cfg.effectsVolume * (weather.precipitation ? 0.25f : 0.5f);
		}
		float nearest = 1e9f;
		for (float s : stage_.spectatorS) nearest = std::min(nearest, std::fabs(s - run_.progress));
		const float near = std::clamp(1.0f - nearest / 140.0f, 0.0f, 1.0f);
		if (!sfx_.hasLoop("crowd")) p.crowd = near * near * cfg.effectsVolume * 0.7f;
		if (localCar && careerMode_ && career_.car()) {
			p.deadCylinders = car_.silentCylinders();
			p.knock = std::max(0.0f, knockLevel(*career_.car(), cars_[carIndex_].cylinders));
		}
		synth::setParams(p);

		// --- One-off noises the car makes: heard from what changed since last frame ---
		const float shattered = std::max(v.dents.front(), v.dents.at(dent::Roof) * 1.5f);
		const int cracks = shattered > 0.81f ? 3 : shattered > 0.53f ? 2 : shattered > 0.25f ? 1 : 0;
		bumpCooldown_ -= dt;
		hitCooldown_ -= dt;
		if (!soundsFresh_ && !run_.paused && dt > 0.0f) {
			if (v.wheelMissing & ~heardWheels_) synth::playEffect("wheel_off");
			if (cracks > heardCracks_) synth::playEffect("windscreen", 0.8f);
			if (v.handbrake && !heardHandbrake_) synth::playEffect("handbrake", 0.45f);
			float jolt = 0.0f;   // fastest a wheel is being shoved up into its arch, m/s
			for (int i = 0; i < 4; ++i)
				if (v.wheelContact & (1 << i)) jolt = std::max(jolt, (heardOffset_[i] - v.wheelOffset[i]) / dt);
			if (jolt > 0.9f && p.speed > 4.0f && bumpCooldown_ <= 0.0f) {
				synth::playEffect("bump", std::min(0.8f, 0.15f + (jolt - 0.9f) * 0.3f));
				bumpCooldown_ = 0.14f;
			}
		}
		for (int i = 0; i < 4; ++i) heardOffset_[i] = v.wheelOffset[i];
		heardWheels_ = v.wheelMissing;
		heardCracks_ = cracks;
		heardHandbrake_ = v.handbrake;
		soundsFresh_ = false;

		// Recorded one-shots for events the synth has no sound for.
		if (localCar && engineOn != heardEngine_) synth::playEffect(engineOn ? "starter" : "stall");
		heardEngine_ = engineOn;
		if (v.lightsBroken & ~heardLights_) synth::playEffect("glass", 0.9f);
		heardLights_ = v.lightsBroken;
		if (p.gravel > 0.2f && p.speed > 8.0f) {
			stoneTimer_ -= dt;
			if (stoneTimer_ <= 0.0f) {
				synth::playEffect("stones", 0.25f + 0.5f * std::min(1.0f, p.speed / 35.0f));
				stoneTimer_ = randomInt(8, 60) / 100.0f / (0.5f + p.gravel);
			}
		}

		// Ambience bed for the stage's setting, and the crowd near spectator corners.
		{
			const Environment& env = world_.env();
			std::string base = stage_.def.environment;
			const char* tod = env.night ? "_night" : "_day";
			std::string amb;
			for (std::string c : { base + tod, base, std::string(tod + 1) }) if (sfx_.hasLoop(c)) { amb = c; break; }
			float muffle = p.interior ? 0.55f : 1.0f;
			sfx_.setAmbience(amb, cfg.effectsVolume * 0.5f * muffle * (run_.paused ? 0.0f : 1.0f));
			sfx_.setCrowd(near * near * cfg.effectsVolume * 0.8f * muffle * (run_.paused ? 0.0f : 1.0f));
			if (nearest < 25.0f && p.speed > 12.0f && cheerCooldown_ <= 0.0f) {
				sfx_.play("cheer", cfg.effectsVolume * 0.8f * muffle, 0.05f);
				if (randomInt(0, 2) == 0) synth::playEffect("horn", 0.3f);
				cheerCooldown_ = 8.0f;
			}
			cheerCooldown_ = std::max(0.0f, cheerCooldown_ - dt);
		}
		bool overlayPause = run_.paused;
		synth::setPaused(overlayPause);

		if (run_.role == Role::Navigator && !snapshots_.empty() && !run_.aiDriver) {
			const CarStatePacket& last = snapshots_.back().pkt;
			if (last.backfireSeq != seenBackfire_) { seenBackfire_ = last.backfireSeq; synth::triggerBackfire(3); }
			if (last.shiftSeq != seenShift_) { seenShift_ = last.shiftSeq; synth::triggerShift(); }
			if (last.impactSeq != seenImpact_) { seenImpact_ = last.impactSeq; synth::triggerImpact(last.impactStrength); hitSound(v.position, last.impactStrength); }
		}
		else {
			seenBackfire_ = run_.backfireSeq;
		}
	}

	void Game::hitSound(pe::Vec3 at, float strength) {
		if (hitCooldown_ > 0.0f) return;   // one crash is many physics hits
		hitCooldown_ = 0.15f;
		const float gain = 0.35f + 0.65f * strength;
		const char* sound = "hit_ground";
		PropKind kind;
		if (stage_.nearestProp(at, 1.6f, kind)) {
			if (kind >= PropKind::Rock1 && kind <= PropKind::Rock4) sound = "hit_rock";
			else if (kind == PropKind::Post || kind == PropKind::Flag || kind == PropKind::FlagFinish) sound = "hit_post";
			else if (kind == PropKind::BarrierRed || kind == PropKind::BarrierWhite) sound = "hit_barrier";
			else if (kind == PropKind::Tent || kind == PropKind::Billboard) sound = "hit_canvas";
			else if (kind != PropKind::Spectator && kind != PropKind::Marshal) sound = "hit_wood";
		}
		synth::playEffect(sound, gain);
		if (settings().damage > 0 && strength > 0.3f) synth::playEffect("crunch", strength);
		else if (displayCar().speed > 8.0f) synth::playEffect("scrape", gain * 0.7f);
	}

	void Game::updateForceFeedback(float dt) {
		Settings& cfg = settings();
		bool active = run_.role == Role::Driver && !run_.aiDriver && !run_.paused &&
			(run_.phase == RunPhase::Running || run_.phase == RunPhase::Countdown || run_.phase == RunPhase::Finished);
		if (!active) { ffb::stopAll(); return; }
		const CarVisual& v = displayCar();
		float speed = std::fabs(v.speed);

		// Self-aligning torque from the front tyres' lateral force: the wheel
		// goes light when the fronts slide (understeer), heavy when they bite.
		float lat = car_.wheel(0).latForce + car_.wheel(1).latForce;
		float norm = car_.spec().mass * 9.81f * 0.5f;
		float align = std::clamp(lat / norm, -1.0f, 1.0f) * std::min(1.0f, speed / 6.0f);

		// Road texture on loose surfaces, scaled with speed.
		int loose = 0, contact = 0;
		float slip = 0;
		for (int i = 0; i < 4; ++i) {
			if (!(v.wheelContact & (1 << i))) continue;
			++contact;
			if (surfaceProps((Surface)v.wheelSurface[i]).loose) ++loose;
			slip = std::max(slip, v.wheelSlip[i]);
		}
		float speedN = std::min(1.0f, speed / 25.0f);
		float rough = contact ? (float)loose / contact : 0.0f;
		ffbNoise_ += dt;
		float texture = rough * speedN * 0.12f * std::sin(ffbNoise_ * 83.0f) * std::sin(ffbNoise_ * 37.0f + 1.3f);

		// Kick on impacts.
		if (run_.impactSeq != ffbSeenImpact_) {
			ffbSeenImpact_ = run_.impactSeq;
			ffbKick_ = run_.impactStrength * ((run_.impactSeq & 1) ? 1.0f : -1.0f);
		}
		ffbKick_ *= std::max(0.0f, 1.0f - dt * 12.0f);

		float sign = cfg.ffbInvert ? -1.0f : 1.0f;
		float constant = (align * 0.85f + texture + ffbKick_ * 0.7f) * cfg.ffbStrength * sign;
		float spring = (0.06f + 0.3f * std::min(1.0f, speed / 30.0f)) * cfg.ffbStrength;
		float damper = 0.1f + 0.12f * cfg.ffbStrength;
		ffb::setWheel(constant, spring, damper);

		if (cfg.rumble && input::usingGamepad())
			ffb::setRumble(std::min(1.0f, slip * 0.35f + std::fabs(ffbKick_)), std::min(1.0f, rough * speedN * 0.25f + slip * 0.15f));
		else ffb::setRumble(0, 0);
	}

	void Game::drawStage3D(float dt) {
		const CarVisual& v = displayCar();
		const CarLights lights = carRender_.lights(v);
		world_.setCar(v.position);
		world_.beginFrame(cam_, &lights);
		// Before the picture: the shadow maps have targets of their own.
		world_.drawShadows(v.position, [&] { carRender_.draw(world_, v, 0.0f, false, CarView::Exterior); });
		beginScene();
		world_.drawSky(cam_);
		begin3D(cam_);
		bool interior = galleryCam_ < 0 && !orbiting_ && ((run_.role == Role::Driver && camMode_ >= 2) || (run_.role == Role::Navigator && navView_ != 1));
		const auto drawCar = [&] {
			// The roof would put the whole cabin in shadow.
			if (interior) world_.setShadowed(false);
			carRender_.draw(world_, v, dt, world_.env().lampIntensity > 0.0f, interior ? CarView::Interior : CarView::Exterior,
				!interior || camMode_ == 2 && run_.role == Role::Driver ? -1 : run_.role == Role::Driver ? 0 : 1);
			if (cockpitCluster() && dashRT_) carRender_.drawCluster(world_, v, dashRT_.color());
			world_.setShadowed(settings().lightingEffects);
		};
		// From inside, the cockpit fills much of the picture: what it hides needn't be drawn.
		if (interior) drawCar();
		world_.drawStage(cam_, settings().drawDistance);
		const Environment& envL = world_.env();
		float sceneLight = std::clamp(0.3f * (envL.ambient.x + envL.ambient.y + envL.ambient.z) + 0.25f * (envL.sunColor.x + envL.sunColor.y + envL.sunColor.z), 0.12f, 1.0f);
		tyreMarks_.draw(cam_, world_.textures()[Tex::TyreMark], sceneLight);
		if (!interior) drawCar();
		world_.drawWater();
		if (arcadeMode_) drawArcade3D();
		{
			const Environment& e = world_.env();
			float light = std::clamp(0.3f * (e.ambient.x + e.ambient.y + e.ambient.z) + 0.25f * (e.sunColor.x + e.sunColor.y + e.sunColor.z), 0.12f, 1.0f);
			world_.drawAmbient(cam_, light);
			if (!interior) carRender_.drawGlow(world_, v, cam_);
			particles_.draw(cam_, world_.particleTexture(), light);
			particles_.drawWeather(cam_, dt, e.precipitation && !e.snowfall, e.snowfall, v.velocity, std::max(0.35f, light));
		}
		endScene();
	}
}
