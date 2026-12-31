#include "core/settings.h"
#include "core/log.h"
#include <pe/input/raylibCodes.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>

namespace rally {
	const char* kSettingsPath = "settings.json";

	const char* actionName(Action a) {
		switch (a) {
		case Action::Throttle: return "Throttle";
		case Action::Brake: return "Brake / Reverse";
		case Action::SteerLeft: return "Steer Left";
		case Action::SteerRight: return "Steer Right";
		case Action::Handbrake: return "Handbrake";
		case Action::ShiftUp: return "Shift Up";
		case Action::ShiftDown: return "Shift Down";
		case Action::Reset: return "Reset to Road";
		case Action::Camera: return "Change Camera";
		case Action::Pause: return "Pause";
		case Action::CallNote: return "Call Next Note (Nav)";
		case Action::NavView: return "Navigator View (Nav)";
		case Action::LookBack: return "Look Back";
		case Action::Debug: return "Debug Overlay";
		case Action::Clutch: return "Clutch (key)";
		case Action::Gear1: return "Gear 1 (H-shifter)";
		case Action::Gear2: return "Gear 2";
		case Action::Gear3: return "Gear 3";
		case Action::Gear4: return "Gear 4";
		case Action::Gear5: return "Gear 5";
		case Action::Gear6: return "Gear 6";
		case Action::GearReverse: return "Reverse gear";
		case Action::GearNeutral: return "Neutral";
		case Action::Ignition: return "Ignition / start engine";
		case Action::Nitro: return "Nitro (Arcade)";
		default: return "?";
		}
	}

	Settings::Settings() {
		applyPreset(1);
		resetControls();
	}

	namespace {
		struct Preset { float renderScale; int antiAliasing; float drawDistance; int trees, crowd, particles; bool ambientLife, lightingEffects; };
		constexpr Preset kPresetValues[Settings::kPresets] = {
			{ 0.7f, 0, 250.0f, 0, 1, 1, false, false },
			{ 1.0f, 1, 400.0f, 1, 2, 2, true, false },
			{ 1.0f, 2, 600.0f, 2, 2, 2, true, true },
			{ 1.0f, 2, 900.0f, 3, 2, 2, true, true },
		};
	}

	void Settings::applyPreset(int i) {
		const Preset& p = kPresetValues[std::clamp(i, 0, kPresets - 1)];
		renderScale = p.renderScale; antiAliasing = p.antiAliasing; drawDistance = p.drawDistance;
		treeDetail = p.trees; crowdDetail = p.crowd; particleQuality = p.particles; ambientLife = p.ambientLife;
		lightingEffects = p.lightingEffects;
	}

	int Settings::preset() const {
		for (int i = 0; i < kPresets; ++i) {
			const Preset& p = kPresetValues[i];
			if (std::fabs(renderScale - p.renderScale) < 0.005f && antiAliasing == p.antiAliasing && std::fabs(drawDistance - p.drawDistance) < 0.5f
				&& treeDetail == p.trees && crowdDetail == p.crowd && particleQuality == p.particles && ambientLife == p.ambientLife
				&& lightingEffects == p.lightingEffects) return i;
		}
		return kPresets;
	}

	void Settings::resetControls() {
		auto set = [&](Action a, pe::Key k, pe::Key alt = pe::Key::None, pe::PadButton p = pe::PadButton::None) {
			keys[(int)a] = k; keysAlt[(int)a] = alt; pad[(int)a] = p; joy[(int)a] = 0;
		};
		set(Action::Throttle, pe::Key::W, pe::Key::Up);
		set(Action::Brake, pe::Key::S, pe::Key::Down);
		set(Action::SteerLeft, pe::Key::A, pe::Key::Left);
		set(Action::SteerRight, pe::Key::D, pe::Key::Right);
		set(Action::Handbrake, pe::Key::Space, pe::Key::None, pe::PadButton::West);
		set(Action::ShiftUp, pe::Key::E, pe::Key::None, pe::PadButton::RightShoulder);
		set(Action::ShiftDown, pe::Key::Q, pe::Key::None, pe::PadButton::LeftShoulder);
		set(Action::Reset, pe::Key::R, pe::Key::None, pe::PadButton::North);
		set(Action::Camera, pe::Key::C, pe::Key::None, pe::PadButton::East);
		set(Action::Pause, pe::Key::Escape, pe::Key::P, pe::PadButton::Start);
		set(Action::CallNote, pe::Key::Space, pe::Key::Enter, pe::PadButton::South);
		set(Action::NavView, pe::Key::Tab, pe::Key::None, pe::PadButton::East);
		set(Action::LookBack, pe::Key::B, pe::Key::None, pe::PadButton::RightStick);
		set(Action::Debug, pe::Key::F3);
		set(Action::Clutch, pe::Key::LeftShift);
		set(Action::Gear1, pe::Key::Num1); set(Action::Gear2, pe::Key::Num2); set(Action::Gear3, pe::Key::Num3);
		set(Action::Gear4, pe::Key::Num4); set(Action::Gear5, pe::Key::Num5); set(Action::Gear6, pe::Key::Num6);
		set(Action::GearReverse, pe::Key::Num0);
		set(Action::GearNeutral, pe::Key::N);
		set(Action::Ignition, pe::Key::I);
		// Shared with the clutch key and the navigator's button: arcade mode has neither.
		set(Action::Nitro, pe::Key::LeftShift, pe::Key::RightCtrl, pe::PadButton::South);
		steerAxis = { (int)pe::PadAxis::LeftX, -1, false, 0 };
		throttleAxis = { (int)pe::PadAxis::RightTrigger, -1, false, 1 };
		brakeAxis = { (int)pe::PadAxis::LeftTrigger, -1, false, 1 };
		clutchAxis = { -1, -1, false, 1 };
	}

	static nlohmann::json axisToJson(const AxisBinding& a) {
		return { {"axis", a.axis}, {"invert", a.invert}, {"mode", a.mode}, {"device", a.device} };
	}
	static void axisFromJson(const nlohmann::json& j, AxisBinding& a) {
		if (!j.is_object()) return;
		// Versions up to 1.3 saved scrambled defaults, with a mode that does not
		// exist: those keep ours.
		if (j.value("mode", a.mode) < 0) return;
		a.axis = j.value("axis", a.axis);
		a.device = j.value("device", a.device);
		a.invert = j.value("invert", a.invert);
		a.mode = j.value("mode", a.mode);
	}

	// The file holds the key and button numbers of raylib, which versions up to
	// 1.3 were built on, so they and this one can read each other's settings.
	static int savedPad(pe::PadButton b) {
		for (int code = 1; code <= 17; ++code) if (b != pe::PadButton::None && pe::fromRaylibPad(code) == b) return code;
		return 0;   // unbound
	}

	bool Settings::load(const std::string& path) {
		std::ifstream in(path);
		if (!in) return false;
		try {
			nlohmann::json j = nlohmann::json::parse(in);
			fullscreen = j.value("fullscreen", fullscreen);
			vsync = j.value("vsync", vsync);
			windowW = j.value("windowW", windowW);
			windowH = j.value("windowH", windowH);
			fov = j.value("fov", fov);
			seatHeight = j.value("seatHeight", seatHeight); seatForward = j.value("seatForward", seatForward);
			headMovement = j.value("headMovement", headMovement);
			drawDistance = j.value("drawDistance", drawDistance);
			particleQuality = j.value("particleQuality", particleQuality);
			showFps = j.value("showFps", showFps);
			damage = std::clamp(j.value("damage", damage), 0, 2);
			// Versions up to 1.3 only had MSAA, on or off.
			if (j.contains("msaa")) antiAliasing = (j["msaa"].is_boolean() ? j["msaa"].get<bool>() : (j["msaa"].is_number() && j["msaa"].get<int>() != 0)) ? 2 : 0;
			antiAliasing = std::clamp(j.value("antiAliasing", antiAliasing), 0, 2);
			renderScale = std::clamp(j.value("renderScale", renderScale), 0.5f, 1.0f);
			fpsLimit = std::max(0, j.value("fpsLimit", fpsLimit));
			treeDetail = std::clamp(j.value("treeDetail", treeDetail), 0, 3);
			crowdDetail = std::clamp(j.value("crowdDetail", crowdDetail), 0, 2);
			ambientLife = j.value("ambientLife", ambientLife);
			lightingEffects = j.value("lightingEffects", lightingEffects);
			masterVolume = j.value("masterVolume", masterVolume);
			engineVolume = j.value("engineVolume", engineVolume);
			effectsVolume = j.value("effectsVolume", effectsVolume);
			voiceVolume = j.value("voiceVolume", voiceVolume);
			musicVolume = j.value("musicVolume", musicVolume);
			useMph = j.value("useMph", useMph);
			manualGearbox = j.value("manualGearbox", manualGearbox);
			transmission = j.value("transmission", manualGearbox ? 1 : 0);
			abs = j.value("abs", abs);
			tcs = j.value("tcs", tcs);
			antiFlip = j.value("antiFlip", antiFlip);
			defaultCamera = j.value("defaultCamera", defaultCamera);
			playerName = j.value("playerName", playerName);
			lastJoinAddress = j.value("lastJoinAddress", lastJoinAddress);
			port = j.value("port", port);
			hostOnline = j.value("hostOnline", hostOnline);
			listOnline = j.value("listOnline", listOnline);
			relayAddress = j.value("relayAddress", relayAddress);
			listUrl = j.value("listUrl", listUrl);
			aiCodriverVoice = j.value("aiCodriverVoice", aiCodriverVoice);
			gamepadIndex = j.value("gamepadIndex", gamepadIndex);
			steerDeadzone = j.value("steerDeadzone", steerDeadzone);
			steerLinearity = j.value("steerLinearity", steerLinearity);
			keyboardSteerSpeed = j.value("keyboardSteerSpeed", keyboardSteerSpeed);
			ffbStrength = j.value("ffbStrength", ffbStrength); wheelRotation = j.value("wheelRotation", wheelRotation); ffbInvert = j.value("ffbInvert", ffbInvert); rumble = j.value("rumble", rumble);
			if (j.contains("keys")) for (int i = 0; i < (int)Action::Count && i < (int)j["keys"].size(); ++i) keys[i] = pe::fromRaylibKey(j["keys"][i].get<int>());
			if (j.contains("keysAlt")) for (int i = 0; i < (int)Action::Count && i < (int)j["keysAlt"].size(); ++i) keysAlt[i] = pe::fromRaylibKey(j["keysAlt"][i].get<int>());
			if (j.contains("pad")) for (int i = 0; i < (int)Action::Count && i < (int)j["pad"].size(); ++i) pad[i] = pe::fromRaylibPad(j["pad"][i].get<int>());
			if (j.contains("joy")) for (int i = 0; i < (int)Action::Count && i < (int)j["joy"].size(); ++i) joy[i] = j["joy"][i];
			if (j.contains("steerAxis")) axisFromJson(j["steerAxis"], steerAxis);
			if (j.contains("throttleAxis")) axisFromJson(j["throttleAxis"], throttleAxis);
			if (j.contains("brakeAxis")) axisFromJson(j["brakeAxis"], brakeAxis);
			if (j.contains("clutchAxis")) axisFromJson(j["clutchAxis"], clutchAxis);
		}
		catch (const std::exception& e) {
			log::warn("settings: failed to parse %s: %s", path.c_str(), e.what());
			return false;
		}
		return true;
	}

	bool Settings::save(const std::string& path) const {
		nlohmann::json j;
		j["fullscreen"] = fullscreen; j["vsync"] = vsync;
		j["windowW"] = windowW; j["windowH"] = windowH;
		j["fov"] = fov; j["drawDistance"] = drawDistance;
		j["seatHeight"] = seatHeight; j["seatForward"] = seatForward; j["headMovement"] = headMovement;
		j["particleQuality"] = particleQuality; j["showFps"] = showFps; j["msaa"] = antiAliasing == 2;
		j["antiAliasing"] = antiAliasing; j["renderScale"] = renderScale; j["fpsLimit"] = fpsLimit;
		j["treeDetail"] = treeDetail; j["crowdDetail"] = crowdDetail; j["ambientLife"] = ambientLife;
		j["lightingEffects"] = lightingEffects;
		j["damage"] = damage;
		j["masterVolume"] = masterVolume; j["engineVolume"] = engineVolume;
		j["effectsVolume"] = effectsVolume; j["voiceVolume"] = voiceVolume; j["musicVolume"] = musicVolume;
		j["useMph"] = useMph; j["manualGearbox"] = manualGearbox; j["abs"] = abs; j["tcs"] = tcs; j["antiFlip"] = antiFlip;
		j["defaultCamera"] = defaultCamera; j["playerName"] = playerName;
		j["lastJoinAddress"] = lastJoinAddress; j["port"] = port; j["aiCodriverVoice"] = aiCodriverVoice;
		j["hostOnline"] = hostOnline; j["listOnline"] = listOnline; j["relayAddress"] = relayAddress; j["listUrl"] = listUrl;
		j["gamepadIndex"] = gamepadIndex; j["steerDeadzone"] = steerDeadzone;
		j["steerLinearity"] = steerLinearity; j["keyboardSteerSpeed"] = keyboardSteerSpeed;
		j["ffbStrength"] = ffbStrength; j["wheelRotation"] = wheelRotation; j["ffbInvert"] = ffbInvert; j["rumble"] = rumble;
		for (int i = 0; i < (int)Action::Count; ++i) {
			j["keys"].push_back(pe::toRaylibKey(keys[i]));
			j["keysAlt"].push_back(pe::toRaylibKey(keysAlt[i]));
			j["pad"].push_back(savedPad(pad[i]));
		}
		j["joy"] = joy;
		j["clutchAxis"] = axisToJson(clutchAxis); j["transmission"] = transmission;
		j["steerAxis"] = axisToJson(steerAxis);
		j["throttleAxis"] = axisToJson(throttleAxis);
		j["brakeAxis"] = axisToJson(brakeAxis);
		std::ofstream out(path);
		if (!out) return false;
		out << j.dump(2);
		return true;
	}

	Settings& settings() {
		static Settings s;
		return s;
	}
}
