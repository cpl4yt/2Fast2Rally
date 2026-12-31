#include "game/game.h"
#include <pe/net/relayProtocol.h>
#include "core/app.h"
#include "core/input.h"
#include "core/ui.h"
#include "core/audio.h"
#include "core/anim.h"
#include <cmath>
#include <algorithm>
#include <cstdio>

namespace rally {
	namespace {
		pe::Color fade(pe::Color c, float a) { c.a = (unsigned char)(c.a * std::clamp(a, 0.0f, 1.0f)); return c; }

		pe::Color severityColor(const PaceNote& n) {
			if (n.type != NoteType::Corner) return { 120, 180, 255, 255 };
			if (n.severity <= 1) return { 235, 70, 60, 255 };
			if (n.severity <= 3) return { 255, 176, 0, 255 };
			return { 90, 210, 120, 255 };
		}

		// Curved arrow: sweep angle grows as the corner gets tighter.
		void drawCornerArrow(pe::Vec2 c, float size, int dir, int severity, pe::Color col) {
			dir = -dir; // the arc below bends toward -dir; flip so it bends toward the corner
			float sweep = severity == 0 ? 170.0f : 25.0f + (6 - severity) * 22.0f;
			float r = size * 0.42f;
			float startDeg = 90.0f;  // pointing up (screen), start at bottom of arc
			int segs = 18;
			pe::Vec2 prev{};
			pe::Vec2 center = { c.x - dir * r, c.y + size * 0.1f };
			pe::Vec2 last{}, before{};
			for (int i = 0; i <= segs; ++i) {
				float a = (startDeg - 90.0f + (float)i / segs * sweep) * maths::kDegToRad;
				pe::Vec2 p = { center.x + dir * std::cos(a) * r, center.y - std::sin(a) * r };
				if (i == 0) { pe::Vec2 tail = { p.x, p.y + size * 0.3f }; shapes::line(tail, p, size * 0.09f, col); }
				if (i > 0) shapes::line(prev, p, size * 0.09f, col);
				before = prev;
				prev = p;
				last = p;
			}
			pe::Vec2 d = maths::unit(last - before);
			pe::Vec2 n = { -d.y, d.x };
			float h = size * 0.18f;
			pe::Vec2 tip = last + d * h;
			pe::Vec2 b1 = last + n * (h * 0.8f);
			pe::Vec2 b2 = last - n * (h * 0.8f);
			pe::ui::canvas().triangle(tip, b1, b2, col);
			pe::ui::canvas().triangle(tip, b2, b1, col);
		}
	}

	void Game::drawNoteIcon(const PaceNote& n, pe::Rect r, float alpha, bool highlight) {
		float s = r.height;
		shapes::rounded(r, 0.18f, fade(pe::Color{ 20, 22, 26, 215 }, alpha));
		pe::Color col = fade(severityColor(n), alpha);
		if (highlight) shapes::roundedOutline(r, 0.18f, 3.0f, fade(ui::kAccent, alpha));
		std::string big;
		switch (n.type) {
		case NoteType::Corner: {
			drawCornerArrow({ r.x + r.width * 0.32f, r.y + r.height * 0.5f }, s * 0.7f, n.direction, n.severity, col);
			big = n.severity == 0 ? "HP" : (n.mods & MOD_SQUARE) ? "SQ" : std::to_string(n.severity);
			break;
		}
		case NoteType::Crest: {
			pe::Vec2 a = { r.x + r.width * 0.12f, r.y + s * 0.65f }, b = { r.x + r.width * 0.32f, r.y + s * 0.32f }, c = { r.x + r.width * 0.52f, r.y + s * 0.65f };
			shapes::line(a, b, s * 0.07f, col); shapes::line(b, c, s * 0.07f, col);
			big = "CR";
			break;
		}
		case NoteType::Jump: {
			pe::Vec2 a = { r.x + r.width * 0.1f, r.y + s * 0.7f }, b = { r.x + r.width * 0.35f, r.y + s * 0.3f };
			shapes::line(a, b, s * 0.07f, col);
			pe::ui::canvas().circle({ r.x + r.width * 0.45f, r.y + s * 0.25f }, s * 0.06f, col);
			big = "JMP";
			break;
		}
		case NoteType::Bridge: {
			shapes::box({ r.x + r.width * 0.08f, r.y + s * 0.45f }, { r.width * 0.45f, s * 0.07f }, col);
			for (int i = 0; i < 4; ++i) shapes::box({ r.x + r.width * (0.1f + i * 0.13f), r.y + s * 0.5f }, { s * 0.04f, s * 0.2f }, col);
			big = "BR";
			break;
		}
		case NoteType::Finish: {
			for (int y = 0; y < 3; ++y) for (int x = 0; x < 4; ++x)
				if ((x + y) % 2 == 0) shapes::box({ r.x + r.width * 0.1f + x * s * 0.1f, r.y + s * 0.3f + y * s * 0.1f }, { s * 0.1f, s * 0.1f }, fade(pe::Color{}, alpha));
			big = "FIN";
			break;
		}
		}
		float bigSize = big.size() >= 3 ? s * 0.32f : s * 0.5f;
		ui::text(big, r.x + r.width * 0.78f, r.y + s * 0.08f + (s * 0.5f - bigSize) * 0.5f, bigSize, fade(ui::kText, alpha), ui::Center, true);
		std::string mods;
		for (uint32_t b = 1; b < (1u << MOD_COUNT); b <<= 1) {
			if (!(n.mods & b) || b == MOD_SQUARE) continue;
			if (!mods.empty()) mods += " ";
			const char* nm = modName(b);
			mods += nm;
		}
		if (!n.link.empty() && n.type != NoteType::Finish) mods += (mods.empty() ? "" : " | ") + n.link;
		if (!mods.empty()) ui::text(mods, r.x + r.width * 0.5f, r.y + s * 0.74f, s * 0.15f, fade(ui::kAccent, alpha), ui::Center);
	}

	// Once a frame while a stage is open, before anything of the HUD is drawn.
	void Game::updateHudMotion(float dt) {
		const CarVisual& v = displayCar();
		HudMotion& h = hud_;
		h.age += dt;
		run_.messageAge += dt;
		if (v.gear != h.gear) { h.gear = v.gear; h.gearPop = 1.0f; }
		h.gearPop = std::max(0.0f, h.gearPop - dt * 4.0f);
		if (run_.penalties > h.penalties) h.penaltyFlash = 1.0f;
		h.penalties = run_.penalties;
		h.penaltyFlash = std::max(0.0f, h.penaltyFlash - dt * 0.9f);
		if (run_.impactSeq != h.seenImpact) { h.seenImpact = run_.impactSeq; h.hit = std::max(h.hit, run_.impactStrength); }
		h.hit = std::max(0.0f, h.hit - dt * 1.8f);
		h.speedLines = anim::follow(h.speedLines, std::max(arcadeMode_ ? arcadeHud_.boost : 0.0f, anim::unit((glm::length(v.velocity) - 27.0f) / 20.0f)), 3.0f, dt);
		if (run_.phase == RunPhase::Running) h.goAge = h.goAge < 0 ? 0.0f : h.goAge + dt;

		// Notes glide along the row as the ones before them go.
		int slot = 0;
		for (int idx : run_.hudNotes) {
			if (slot >= 3) break;
			auto it = std::find_if(h.notes.begin(), h.notes.end(), [&](const auto& n) { return n.first == idx; });
			if (it == h.notes.end()) { h.notes.push_back({ idx, NoteMotion{ slot + 1.0f, 0, 0 } }); it = h.notes.end() - 1; }
			it->second.slot = anim::follow(it->second.slot, (float)slot, 12.0f, dt);
			it->second.age += dt;
			++slot;
		}
		for (auto& [idx, m] : h.notes) if (std::find(run_.hudNotes.begin(), run_.hudNotes.end(), idx) == run_.hudNotes.end()) m.leave += dt * 4.0f;
		h.notes.erase(std::remove_if(h.notes.begin(), h.notes.end(), [](const auto& n) { return n.second.leave >= 1.0f; }), h.notes.end());
	}

	// Three reds come on one by one, then all go green.
	void Game::drawStartLights() {
		const bool counting = run_.phase == RunPhase::Countdown;
		if (!counting && (hud_.goAge < 0 || hud_.goAge > 1.1f)) return;
		const float s = ui::s();
		const pe::Vec2 screen = pe::ui::screenSize();
		const float drop = counting ? anim::outBack((3.6f - run_.countdown) / 0.4f) : 1.0f - anim::smooth((hud_.goAge - 0.6f) / 0.5f);
		if (drop <= 0.0f) return;
		const float r = 24 * s, gap = 70 * s, y = screen.y * 0.5f + 10 * s - (1.0f - drop) * 60 * s;
		shapes::rounded({ screen.x * 0.5f - gap - r - 16 * s, y - r - 12 * s, (gap + r + 16 * s) * 2, (r + 12 * s) * 2 }, 0.5f, fade(pe::Color{ 12, 13, 16, 230 }, drop));
		for (int i = 0; i < 3; ++i) {
			const pe::Vec2 c = { screen.x * 0.5f + (i - 1) * gap, y };
			const float since = counting ? (3 - i) - run_.countdown : hud_.goAge;
			const bool lit = since >= 0.0f;
			const pe::Color on = counting ? pe::Color{ 255, 45, 35, 255 } : pe::Color{ 60, 235, 100, 255 };
			if (lit) for (int k = 3; k > 0; --k) pe::ui::canvas().circle(c, r * (1.0f + k * 0.22f * (1.0f + anim::unit(1.0f - since * 3.0f))), fade(pe::Color{ on.r, on.g, on.b, 38 }, drop));
			pe::ui::canvas().circle(c, r, fade(lit ? on : pe::Color{ 52, 24, 24, 255 }, drop));
			if (lit) pe::ui::canvas().circle(c - pe::Vec2(r * 0.3f), r * 0.24f, fade(pe::Color{ 255, 255, 255, 130 }, drop));
		}
	}

	void Game::drawHud() {
		Settings& cfg = settings();
		(void)cfg;
		float s = ui::s();
		int W = pe::ui::screenSize().x, H = pe::ui::screenSize().y;
		const float motion = cfg.headMovement;   // people who turned that down don't want these either
		if (hud_.speedLines * motion > 0.02f && !cockpitCluster() && !run_.paused && run_.phase == RunPhase::Running) {
			// Streaks rushing outward at the edges of the screen.
			const pe::Vec2 c = { W * 0.5f, H * 0.5f };
			const float half = glm::length(c);
			for (int i = 0; i < 34; ++i) {
				const float a = i * 2.39996f, speed = 1.3f + (i * 7 % 11) * 0.11f;
				const float t = std::fmod(hud_.age * speed + i * 0.37f, 1.0f);
				const pe::Vec2 way = { std::cos(a), std::sin(a) };
				const float from = half * (0.62f + 0.4f * t), len = half * (0.05f + 0.1f * t);
				shapes::line(c + way * from, c + way * (from + len), (1.0f + 1.5f * t) * s, pe::Color{ 255, 255, 255, (unsigned char)(70 * std::min(1.0f, motion) * hud_.speedLines * std::sin(t * maths::kPi)) });
			}
		}
		if (hud_.hit > 0.0f) {
			const pe::Color red = { 230, 40, 30, (unsigned char)(170 * hud_.hit) }, none = { 230, 40, 30, 0 };
			const float e = H * 0.16f;
			shapes::gradientV({ 0, 0, (float)W, e }, red, none);
			shapes::gradientV({ 0, H - e, (float)W, e }, none, red);
			shapes::gradientH({ 0, 0, e, (float)H }, red, none);
			shapes::gradientH({ W - e, 0, e, (float)H }, none, red);
		}

		if (run_.role == Role::Driver) drawDriverHud();
		else drawNavigatorHud();
		if (run_.messageTimer > 0) {
			// Opens out from the middle, the words pop, then it lifts away.
			float a = std::min(1.0f, run_.messageTimer * 2.0f);
			const float open = anim::outCubic(run_.messageAge / 0.22f), size = 40 * s * (0.6f + 0.4f * anim::outBack(run_.messageAge / 0.35f));
			const float y = H * 0.22f - (1.0f - a) * 24 * s;
			pe::Vec2 sz = ui::measure(run_.message, 40 * s);
			const float bw = (sz.x + 40 * s) * open;
			pe::ui::canvas().rect(shapes::pixels(W * 0.5f - bw * 0.5f, y - 8 * s, bw, sz.y + 16 * s), fade(pe::Color{ 15, 15, 18, 200 }, a));
			pe::ui::canvas().rect(shapes::pixels(W * 0.5f - bw * 0.5f, y + sz.y + 8 * s, bw, 3 * s), fade(run_.messageColor, a));
			ui::text(run_.message, W * 0.5f, y + (40 * s - size) * 0.5f, size, fade(run_.messageColor, a * open), ui::Center);
		}
		if (run_.phase == RunPhase::Countdown || run_.phase == RunPhase::WaitingPartner) drawCountdown();
		drawStartLights();
		if (run_.online) {
			char buf[96];
			std::snprintf(buf, sizeof buf, "%s  %s  |  %s", run_.role == Role::Driver ? "Navigator:" : "Driver:", session_.partnerName().c_str(), session_.pingText().c_str());
			ui::text(buf, W - 16 * s, H - 34 * s, 22 * s, run_.partnerLost ? ui::kBad : ui::kTextDim, ui::Right);
		}
		if (debugOverlay_) drawDebug();
		if (run_.phase == RunPhase::Finished && run_.finishedFor > 2.5f) {
			const float t = run_.finishedFor - 2.5f;
			pe::ui::canvas().rect({ 0, 0, (float)W, (float)H }, pe::Color{ 0, 0, 0, (unsigned char)(150 * anim::unit(t / 0.4f)) });
			ui::beginMotion({ 0, (1.0f - anim::outCubic(t / 0.5f)) * H * 0.5f }, 0.8f + 0.2f * anim::outBack(t / 0.5f), { W * 0.5f, H * 0.5f });
			if (arcadeMode_) drawArcadeResults();
			else drawResults();
			ui::endMotion();
		}
		else if (run_.paused) {
			const float t = ui::sinceOpened();
			pe::ui::canvas().rect({ 0, 0, (float)W, (float)H }, pe::Color{ 0, 0, 0, (unsigned char)(140 * anim::unit(t / 0.2f)) });
			ui::beginMotion({ 0, 0 }, 0.75f + 0.25f * anim::outBack(t / 0.3f), { W * 0.5f, H * 0.5f });
			drawPauseMenu();
			ui::endMotion();
		}
	}

	void Game::drawCountdown() {
		float s = ui::s();
		int W = pe::ui::screenSize().x, H = pe::ui::screenSize().y;
		if (run_.phase == RunPhase::WaitingPartner) {
			ui::text(run_.role == Role::Driver ? "Waiting for navigator to load..." : "Waiting for driver...", W * 0.5f, H * 0.3f, 36 * s, ui::kText, ui::Center);
			return;
		}
		int sec = (int)std::ceil(run_.countdown);
		std::string t = sec > 3 ? "READY" : std::to_string(sec);
		float frac = run_.countdown - std::floor(run_.countdown);
		// Each number lands with a bounce, sending a ring outward.
		float size = (sec > 3 ? 90 : 160) * s * (1.9f - 0.9f * anim::outBack((1.0f - frac) / 0.35f));
		if (sec <= 3) {
			const float out = anim::outCubic((1.0f - frac) / 0.8f), r = (70 + 130 * out) * s;
			shapes::ring({ W * 0.5f, H * 0.3f }, r - 7 * s * (1.0f - out) - 1, r, fade(ui::kAccent, 0.8f * (1.0f - out)));
		}
		ui::text(t, W * 0.5f, H * 0.3f - 12 * s - size * 0.5f, size, fade(sec > 3 ? ui::kText : ui::kAccent, std::min(1.0f, frac * 4.0f + (sec > 3 ? 1.0f : 0.0f))), ui::Center, true);
		ui::text(stage_.def.name, W * 0.5f, H * 0.3f + 90 * s, 34 * s, ui::kText, ui::Center);
		std::string sub = std::string(weatherName(weather_)) + "  |  " + timeOfDayName(timeOfDay_) + "  |  " + cars_[carIndex_].name;
		ui::text(sub, W * 0.5f, H * 0.3f + 132 * s, 24 * s, ui::kTextDim, ui::Center);
		if (arcadeMode_)
			ui::text("Drive: W A S D   Nitro: Left Shift   Drift: Space   Reset: R   Camera: C", W * 0.5f, H * 0.9f, 22 * s, ui::kTextDim, ui::Center);
		else if (run_.role == Role::Driver)
			ui::text("Throttle/Brake: W/S   Steer: A/D   Handbrake: Space   Reset: R   Camera: C", W * 0.5f, H * 0.9f, 22 * s, ui::kTextDim, ui::Center);
		else
			ui::text("Call the next note: SPACE / A button   Change view: TAB   Click a note to call it", W * 0.5f, H * 0.9f, 22 * s, ui::kTextDim, ui::Center);
	}

	namespace {
		// Analog gauge: 270 degrees of sweep, from bottom-left clockwise to
		// bottom-right (degrees: 0 = right, increasing clockwise).
		float dialAngle(float t) { return 135.0f + 270.0f * std::clamp(t, 0.0f, 1.04f); }
		pe::Vec2 dialPoint(pe::Vec2 c, float r, float deg) { return { c.x + std::cos(deg * maths::kDegToRad) * r, c.y + std::sin(deg * maths::kDegToRad) * r }; }

		void drawDial(pe::Vec2 c, float r, float value, float maxV, float major, int minorPer, float redFrom,
			float labelDiv, const char* unit, pe::Color needle, float s) {
			pe::ui::canvas().circle(c, r, pe::Color{ 10, 11, 14, 225 });
			shapes::ring(c, r - 4 * s, r, pe::Color{ 70, 74, 84, 255 });
			if (redFrom < maxV) shapes::ring(c, r * 0.80f, r * 0.89f, pe::Color{ 210, 40, 40, 230 }, dialAngle(redFrom / maxV), dialAngle(1.0f));
			float step = major / minorPer;
			int idx = 0;
			for (float t = 0; t <= maxV + step * 0.5f; t += step, ++idx) {
				float a = dialAngle(t / maxV);
				bool isMajor = idx % minorPer == 0;
				float len = isMajor ? 0.15f : 0.07f;
				pe::Color tc = (t >= redFrom) ? pe::Color{ 255, 90, 80, 255 } : (isMajor ? pe::Color{ 235, 235, 240, 255 } : pe::Color{ 140, 145, 155, 255 });
				shapes::line(dialPoint(c, r * (0.93f - len), a), dialPoint(c, r * 0.93f, a), isMajor ? 3.0f * s : 1.5f * s, tc);
				if (isMajor) {
					char nb[16];
					if (labelDiv < 1.0f) std::snprintf(nb, sizeof nb, "%.1f", t);
					else std::snprintf(nb, sizeof nb, "%d", (int)std::round(t / labelDiv));
					pe::Vec2 p = dialPoint(c, r * 0.64f, a);
					float fs = r * 0.15f;
					ui::text(nb, p.x, p.y - fs * 0.5f, fs, tc, ui::Center);
				}
			}
			ui::text(unit, c.x, c.y + r * 0.62f, std::max(13.0f * s, r * 0.12f), pe::Color{ 140, 145, 155, 255 }, ui::Center);
			float a = dialAngle(value / maxV);
			pe::Vec2 tip = dialPoint(c, r * 0.86f, a), tail = dialPoint(c, -r * 0.14f, a);
			shapes::line(tail, tip, 4.0f * s, needle);
			pe::ui::canvas().circle(c, r * 0.07f, pe::Color{ 40, 42, 48, 255 });
			pe::ui::canvas().circle(c, r * 0.04f, needle);
		}

		void lamp(float x, float y, float s, const char* txt, bool on, pe::Color col) {
			pe::Color bg = on ? col : pe::Color{ 35, 37, 44, 230 };
			pe::Rect r = { x, y, 52 * s, 24 * s };
			shapes::rounded(r, 0.3f, bg);
			ui::text(txt, x + r.width * 0.5f, y + 3 * s, 17 * s, on ? pe::Color{ 15, 15, 18, 255 } : pe::Color{ 90, 94, 104, 255 }, ui::Center);
		}
	}

	void Game::drawDashboard(const CarVisual& v, const CarSpec& spec, pe::Rect area, float s) {
		Settings& cfg = settings();
		float W = area.x + area.width, H = area.y + area.height;
		float t = (float)pe::Window::time();
		// Ignition on: every needle goes round to the end and back.
		const float sweep = hud_.age < 1.6f ? anim::smooth(1.0f - std::fabs(hud_.age - 0.8f) / 0.8f) : 0.0f;

		// Tachometer (right) with the gear in the middle.
		pe::Vec2 tc = { W - 250 * s, H - 185 * s };
		float tr = 160 * s;
		float tachMax = std::ceil((spec.redline + 600.0f) / 1000.0f) * 1000.0f;
		drawDial(tc, tr, std::max(v.rpm, sweep * tachMax), tachMax, 1000.0f, 4, spec.redline, 1000.0f, "x1000 rpm", pe::Color{ 255, 120, 30, 255 }, s);
		std::string g = !car_.engineRunning() && run_.role == Role::Driver ? "-" : v.gear < 0 ? "R" : v.gear == 0 ? "N" : std::to_string(v.gear);
		// Digital gear window below the hub.
		pe::Rect gw = { tc.x - 34 * s, tc.y + tr * 0.14f, 68 * s, 62 * s };
		shapes::rounded(gw, 0.2f, pe::Color{ 25, 27, 32, 240 });
		shapes::roundedOutline(gw, 0.2f, 1.5f * s, pe::Color{ 70, 74, 84, 255 });
		const float gs = 54 * s * (1.0f + 0.5f * hud_.gearPop * hud_.gearPop);   // jumps at a gear change
		ui::text(g, gw.x + gw.width * 0.5f, gw.y + 31 * s - gs * 0.5f, gs, hud_.gearPop > 0.6f ? ui::kText : ui::kAccent, ui::Center, true);

		// Shift lights over the tach.
		float rpmT = std::max(v.rpm / spec.redline, sweep * 0.98f);
		bool limiter = rpmT >= 0.985f;
		for (int i = 0; i < 9; ++i) {
			float on = 0.74f + i * 0.028f;
			pe::Color c = i < 4 ? pe::Color{ 60, 220, 90, 255 } : i < 7 ? pe::Color{ 255, 200, 40, 255 } : pe::Color{ 240, 50, 40, 255 };
			bool lit = rpmT >= on;
			if (limiter) { lit = std::fmod(t, 0.16f) < 0.08f; c = pe::Color{ 80, 140, 255, 255 }; }
			pe::Vec2 p = { tc.x - 96 * s + i * 24 * s, tc.y - tr - 20 * s };
			pe::ui::canvas().circle(p, 8 * s, lit ? c : pe::Color{ 30, 32, 38, 230 });
		}

		// Speedometer (left) with digital readout.
		bool mph = cfg.useMph;
		float spd = std::fabs(v.speed) * (mph ? 2.23694f : 3.6f);
		pe::Vec2 sc = { tc.x - tr - 135 * s, H - 140 * s };
		float sr = 118 * s;
		drawDial(sc, sr, std::max(spd, sweep * (mph ? 140.0f : 220.0f)), mph ? 140.0f : 220.0f, 20.0f, 2, 1e9f, 1.0f, mph ? "mph" : "km/h", pe::Color{ 255, 120, 30, 255 }, s);
		char buf[32];
		std::snprintf(buf, sizeof buf, "%d", (int)spd);
		pe::Rect sw = { sc.x - 40 * s, sc.y + sr * 0.16f, 80 * s, 36 * s };
		shapes::rounded(sw, 0.2f, pe::Color{ 25, 27, 32, 240 });
		ui::text(buf, sc.x, sw.y + 2 * s, 32 * s, ui::kText, ui::Center);

		// Turbo boost gauge.
		if (spec.turbo) {
			pe::Vec2 bc = { sc.x + 30 * s, sc.y - sr - 82 * s };
			drawDial(bc, 74 * s, std::max(v.boost * 1.2f, sweep * 1.5f), 1.5f, 0.5f, 5, 1.3f, 0.5f, "BOOST bar", pe::Color{ 120, 180, 255, 255 }, s);
		}

		// Pedals: throttle, brake, clutch.
		float px = tc.x + tr + 18 * s, ph = 150 * s, py = tc.y + tr - ph - 6 * s;
		struct P { const char* l; float v; pe::Color c; } pedals[] = {
			{ "T", v.throttle, pe::Color{ 60, 220, 90, 255 } },
			{ "B", v.brake, pe::Color{ 240, 60, 50, 255 } },
			{ "C", run_.role == Role::Driver ? car_.clutchPedal() : 0.0f, pe::Color{ 90, 160, 255, 255 } },
		};
		if (px + 3 * 18 * s > W) px = W - 3 * 18 * s - 4 * s;
		for (int i = 0; i < 3; ++i) {
			pe::Rect r = { px + i * 18 * s, py, 12 * s, ph };
			pe::ui::canvas().rect(r, pe::Color{ 15, 16, 20, 210 });
			float val = std::clamp(pedals[i].v, 0.0f, 1.0f);
			pe::ui::canvas().rect({ r.x, r.y + r.height * (1 - val), r.width, r.height * val }, pedals[i].c);
			ui::text(pedals[i].l, r.x + r.width * 0.5f, r.y + r.height + 3 * s, 16 * s, ui::kTextDim, ui::Center);
		}

		// Warning lamps under the speedo.
		float lx = sc.x - 2.2f * 56 * s, ly = H - 22 * s - 6 * s;
		bool engineBad = !car_.engineRunning() || v.damage > 0.3f;
		lamp(lx, ly, s, "ENG", engineBad, pe::Color{ 240, 60, 50, 255 });
		lamp(lx + 56 * s, ly, s, "HB", v.handbrake, pe::Color{ 240, 60, 50, 255 });
		lamp(lx + 112 * s, ly, s, "ABS", cfg.abs && v.brake > 0.5f && std::fabs(v.speed) > 3.0f, pe::Color{ 255, 190, 40, 255 });
		lamp(lx + 168 * s, ly, s, "LIGHT", world_.env().lampIntensity > 0.0f, pe::Color{ 80, 200, 110, 255 });

		// Messages above the cluster.
		if (!car_.engineRunning() && run_.role == Role::Driver) {
			float a = 0.5f + 0.5f * std::sin(t * 6.0f);
			ui::text("ENGINE OFF - press I", tc.x, tc.y - tr - 70 * s, 26 * s, fade(ui::kBad, 0.4f + 0.6f * a), ui::Center);
		}
		if (v.damage > 0.05f) {
			std::snprintf(buf, sizeof buf, "DAMAGE %d%%", (int)(v.damage * 100));
			ui::text(buf, sc.x, sc.y - sr - 34 * s, 22 * s, v.damage > 0.5f ? ui::kBad : ui::kAccent, ui::Center);
		}
		if (v.dents.any()) {
			// The car from above, each corner and side coloured by how bent it is.
			const float cx = sc.x - sr - 46 * s, cy = sc.y + 34 * s;
			const auto panel = [&](int zone, float x, float y, float w, float h) {
				const float d = std::min(1.0f, v.dents.at(zone) * 1.25f);
				const pe::Color fine = { 70, 76, 88, 235 }, hurt = d < 0.5f ? pe::Color{ 255, 200, 40, 255 } : pe::Color{ 240, 55, 45, 255 };
				pe::ui::canvas().rect({ cx + x * s, cy + y * s, w * s, h * s }, d < 0.08f ? fine : hurt);
			};
			panel(dent::FrontLeft, -25, -44, 15, 22); panel(dent::Front, -8, -44, 16, 14); panel(dent::FrontRight, 10, -44, 15, 22);
			panel(dent::Left, -25, -20, 10, 40); panel(dent::Roof, -11, -14, 22, 28); panel(dent::Right, 15, -20, 10, 40);
			panel(dent::RearLeft, -25, 22, 15, 22); panel(dent::Rear, -8, 30, 16, 14); panel(dent::RearRight, 10, 22, 15, 22);
		}
	}

	void Game::drawDriverHud() {
		Settings& cfg = settings();
		float s = ui::s();
		int W = pe::ui::screenSize().x, H = pe::ui::screenSize().y;
		const CarVisual& v = displayCar();
		const CarSpec& spec = cars_[carIndex_];

		// --- Instrument cluster (bottom right) ---
		char buf[64];
		// In the cockpit the gauges are on the dashboard behind the wheel instead.
		if (arcadeMode_) drawArcadeHud();
		else if (!cockpitCluster()) drawDashboard(v, spec, { 0, 0, (float)W, (float)H }, ui::s());

		// --- Stage time (top centre) ---
		if (!arcadeMode_) {
		std::string tt = ui::formatTime(run_.stageTime + run_.penalties);
		// A penalty shakes the clock and turns it red for a moment.
		const float pf = hud_.penaltyFlash, shake = std::sin(hud_.age * 60.0f) * 9 * s * pf * pf;
		shapes::rounded({ W * 0.5f - 130 * s + shake, 10 * s, 260 * s, 58 * s }, 0.2f, pe::Color{ (unsigned char)(15 + 150 * pf), 16, 20, 180 });
		ui::text(tt, W * 0.5f + shake, 16 * s - 4 * s * pf, 44 * s * (1.0f + 0.18f * pf), ui::kText, ui::Center);
		if (run_.penalties > 0) {
			std::snprintf(buf, sizeof buf, "incl. +%.0fs penalties", run_.penalties);
			ui::text(buf, W * 0.5f, 70 * s, 20 * s, ui::kBad, ui::Center);
		}
		}

		// --- Career: temperature, fuel and warning lamps (bottom left) ---
		if (careerMode_ && career_.car()) {
			const CarCondition& cc = *career_.car();
			float bx = 60 * s, byy = H - 150 * s;
			shapes::rounded({ bx - 14 * s, byy - 12 * s, 330 * s, 128 * s }, 0.15f, pe::Color{ 15, 16, 20, 180 });
			auto bar = [&](const char* label, float t, pe::Color c, const char* val) {
				ui::text(label, bx, byy, 20 * s, ui::kTextDim);
				pe::Rect r = { bx + 70 * s, byy + 5 * s, 160 * s, 12 * s };
				pe::ui::canvas().rect(r, pe::Color{ 50, 54, 62, 255 });
				pe::ui::canvas().rect({ r.x, r.y, r.width * std::clamp(t, 0.0f, 1.0f), r.height }, c);
				ui::text(val, bx + 300 * s, byy, 20 * s, ui::kText, ui::Right);
				byy += 28 * s;
			};
			float temp = cc.engineTemp;
			std::snprintf(buf, sizeof buf, "%.0f C", temp);
			bar("TEMP", (temp - 40.0f) / 100.0f, temp > 112 ? ui::kBad : temp > 100 ? ui::kAccent : ui::kGood, buf);
			std::snprintf(buf, sizeof buf, "%.0f L", cc.fluids.fuel);
			bar("FUEL", cc.fluids.fuel / Fluids::kFuelCap, cc.fluids.fuel < 6 ? ui::kBad : ui::kGood, buf);
			// Lamps: oil pressure, battery, brakes - lit when something's wrong.
			float lx = bx;
			auto lamp = [&](const char* name, bool on) {
				pe::Color c = on ? ((int)(pe::Window::time() * 3) % 2 ? ui::kBad : pe::Color{ 120, 30, 25, 255 }) : pe::Color{ 45, 48, 55, 255 };
				shapes::rounded({ lx, byy, 66 * s, 26 * s }, 0.3f, c);
				ui::text(name, lx + 33 * s, byy + 3 * s, 18 * s, on ? pe::Color{} : ui::kTextDim, ui::Center);
				lx += 74 * s;
			};
			lamp("OIL", cc.fluids.oil < 1.5f);
			lamp("BATT", cc.fluids.battery < 0.25f || cc.health("alternator") < 0.15f);
			lamp("BRAKE", cc.fluids.brakeFluid < 0.3f || cc.health("pads_fl") < 0.08f || cc.health("pads_fr") < 0.08f);
			lamp("ENG", !car_.engineRunning() || cc.health("engine_block") < 0.25f || !cc.codes.empty());
		}

		// --- Progress bar (left) ---
		float L = stage_.finishS;
		pe::Rect pb = { 24 * s, H * 0.25f, 10 * s, H * 0.5f };
		pe::ui::canvas().rect(pb, pe::Color{ 30, 32, 38, 200 });
		float t = std::clamp(run_.progress / L, 0.0f, 1.0f);
		pe::ui::canvas().rect({ pb.x, pb.y + pb.height * (1 - t), pb.width, pb.height * t }, ui::kAccent);
		{
			const pe::Vec2 head = { pb.x + pb.width * 0.5f, pb.y + pb.height * (1 - t) };
			const float beat = 0.5f + 0.5f * std::sin(hud_.age * 4.0f);
			pe::ui::canvas().circle(head, (11 + 5 * beat) * s, fade(ui::kAccent, 0.35f - 0.2f * beat));
			pe::ui::canvas().circle(head, 8 * s, ui::kText);
		}
		std::vector<float> marks = stage_.splitS;
		if (arcadeMode_) { marks.clear(); for (const ArcadeGate& g : arcade_.gates) marks.push_back(g.s); }
		for (float sp : marks) pe::ui::canvas().rect(shapes::pixels(pb.x - 4 * s, pb.y + pb.height * (1 - sp / L), pb.width + 8 * s, 3 * s), pe::Color{});
		ui::text("FIN", pb.x - 2 * s, pb.y - 26 * s, 18 * s, ui::kTextDim);

		// --- Called pace notes (top centre, below the clock) ---
		float iconW = 190 * s, iconH = 110 * s;
		float x0 = W * 0.5f - (iconW * 1.5f + 12 * s);
		for (const auto& [idx, m] : hud_.notes) {
			if (idx < 0 || idx >= (int)notes_.size()) continue;
			const PaceNote& n = notes_[idx];
			float dist = n.s - run_.progress;
			// New ones pop in, done ones lift off; the next one beats faster as it nears.
			const float in = m.leave > 0 ? 1.0f : anim::outBack(m.age / 0.3f);
			const bool next = !run_.hudNotes.empty() && run_.hudNotes.front() == idx;
			const float close = next && m.leave <= 0 ? anim::unit(1.0f - dist / 60.0f) * (dist > -5 ? 1.0f : 0.0f) : 0.0f;
			const float k = (0.5f + 0.5f * in) * (1.0f + 0.05f * close * (0.5f + 0.5f * std::sin(hud_.age * 14.0f)));
			float a = (dist < -5 ? 0.4f : 1.0f) * std::min(1.0f, m.age / 0.15f + (m.leave > 0 ? 1.0f : 0.0f)) * (1.0f - m.leave);
			pe::Rect r = { x0 + m.slot * (iconW + 12 * s) + iconW * (1 - k) * 0.5f, 96 * s + iconH * (1 - k) * 0.5f - m.leave * 50 * s, iconW * k, iconH * k };
			drawNoteIcon(n, r, a, next);
		}
		if (!run_.online && run_.aiCodriver && cfg.showFps) ui::text("AI co-driver", 24 * s, 20 * s, 20 * s, ui::kTextDim);
	}

	void Game::drawNoteTimeline(pe::Rect r) {
		float s = ui::s();
		pe::ui::canvas().rect(r, pe::Color{ 14, 15, 19, 215 });
		pe::ui::canvas().rect(shapes::pixels(r.x, r.y, r.width, 3 * s), ui::kAccent);
		ui::text("PACE NOTES", r.x + 14 * s, r.y + 10 * s, 24 * s, ui::kAccent, ui::Left, true);
		float y = r.y + 50 * s;
		float rowH = 64 * s;
		int first = 0;
		for (int i = 0; i < (int)notes_.size(); ++i) if (notes_[i].sEnd >= run_.progress - 5) { first = i; break; }
		int nextToCall = -1;
		for (int i = first; i < (int)notes_.size(); ++i) if (!run_.calls[i].called) { nextToCall = i; break; }
		for (int i = first; i < (int)notes_.size() && y + rowH < r.y + r.height; ++i) {
			const PaceNote& n = notes_[i];
			float dist = n.s - run_.progress;
			bool called = run_.calls[i].called;
			pe::Rect row = { r.x + 8 * s, y, r.width - 16 * s, rowH - 6 * s };
			bool hover = row.contains(inputs().mousePosition());
			pe::Color bg = i == nextToCall ? pe::Color{ 60, 50, 20, 230 } : hover ? pe::Color{ 40, 42, 50, 230 } : pe::Color{ 28, 30, 36, 220 };
			pe::ui::canvas().rect(row, bg);
			pe::Rect icon = { row.x + 4 * s, row.y + 4 * s, 90 * s, row.height - 8 * s };
			drawNoteIcon(n, icon, called ? 0.45f : 1.0f, false);
			ui::text(noteText(n, false), row.x + 104 * s, row.y + 6 * s, 24 * s, called ? ui::kTextDim : ui::kText);
			char buf[48];
			std::snprintf(buf, sizeof buf, "%s%.0f m%s", dist < 0 ? "" : "in ", std::max(0.0f, dist), n.link.empty() ? "" : ("   then " + n.link).c_str());
			ui::text(buf, row.x + 104 * s, row.y + 32 * s, 19 * s, ui::kTextDim);
			if (called) ui::text("CALLED", row.x + row.width - 10 * s, row.y + 8 * s, 18 * s, ui::kGood, ui::Right);
			else if (i == nextToCall) {
				// Timing hint: when this note should be called.
				float speed = std::max(5.0f, std::fabs(displayCar().speed));
				float tt = dist / speed;
				pe::Color c = tt > 7 ? ui::kTextDim : tt > 2.5f ? ui::kGood : ui::kBad;
				ui::text(tt > 7 ? "wait" : tt > 2.5f ? "CALL NOW" : "LATE!", row.x + row.width - 10 * s, row.y + 8 * s, 20 * s, c, ui::Right);
			}
			if (hover && !called && inputs().pressed(pe::MouseButton::Left) && run_.phase == RunPhase::Running && !run_.paused) callNote(i, false);
			y += rowH;
		}
	}

	void Game::drawPaceBook(pe::Rect r) {
		float s = ui::s();
		shapes::rounded(r, 0.03f, pe::Color{ 246, 242, 228, 245 });
		for (float ly = r.y + 70 * s; ly < r.y + r.height - 10; ly += 46 * s) shapes::line({ (r.x + 20 * s), ly }, { (r.x + r.width - 20 * s), ly }, 1, pe::Color{ 180, 200, 230, 255 });
		shapes::line({ (r.x + 70 * s), r.y }, { (r.x + 70 * s), (r.y + r.height) }, 1, pe::Color{ 230, 120, 120, 255 });
		ui::text(stage_.def.name, r.x + 90 * s, r.y + 18 * s, 32 * s, pe::Color{ 40, 40, 60, 255 }, ui::Left, true);
		int first = 0;
		for (int i = 0; i < (int)notes_.size(); ++i) if (notes_[i].sEnd >= run_.progress - 5) { first = i; break; }
		float y = r.y + 76 * s;
		for (int i = first; i < (int)notes_.size() && y < r.y + r.height - 40 * s; ++i) {
			const PaceNote& n = notes_[i];
			pe::Color ink = run_.calls[i].called ? pe::Color{ 150, 150, 160, 255 } : pe::Color{ 20, 30, 90, 255 };
			char num[16];
			std::snprintf(num, sizeof num, "%d", i + 1);
			ui::text(num, r.x + 60 * s, y, 26 * s, pe::Color{ 200, 90, 90, 255 }, ui::Right);
			ui::text(noteText(n, true), r.x + 90 * s, y, 32 * s, ink);
			y += 46 * s;
		}
	}

	void Game::drawNavigatorHud() {
		float s = ui::s();
		int W = pe::ui::screenSize().x, H = pe::ui::screenSize().y;
		const CarVisual& v = displayCar();

		// Stage clock + splits (navigator sees the deltas).
		shapes::rounded({ 16 * s, 12 * s, 330 * s, 128 * s }, 0.12f, pe::Color{ 15, 16, 20, 190 });
		ui::text(ui::formatTime(run_.stageTime + run_.penalties), 32 * s, 18 * s, 44 * s, ui::kText);
		auto best = leaderboard_.bestSplits(stage_.def.id);
		for (int i = 0; i < 2; ++i) {
			std::string line = "Split " + std::to_string(i + 1) + ": ";
			pe::Color c = ui::kTextDim;
			if (run_.splitIndex > i) {
				line += ui::formatTime(run_.splitTimes[i]);
				if ((int)best.size() > i) {
					double d = run_.splitTimes[i] - best[i];
					line += "  " + ui::formatTime(d, true);
					c = d <= 0 ? ui::kGood : ui::kBad;
				}
				else c = ui::kText;
			}
			else line += "--";
			ui::text(line, 32 * s, 70 * s + i * 30 * s, 24 * s, c);
		}
		char buf[64];
		std::snprintf(buf, sizeof buf, "%d km/h   gear %d   %.0f m to go", (int)(std::fabs(v.speed) * 3.6f), v.gear, std::max(0.0f, stage_.finishS - run_.progress));
		ui::text(buf, 16 * s, 150 * s, 22 * s, ui::kTextDim);

		// Right panel: note timeline (or full map / pace book views).
		pe::Rect side = { W - 470 * s, 12 * s, 458 * s, H - 24 * s };
		if (navView_ == 2) {
			pe::Rect mr = { W * 0.08f, H * 0.08f, W * 0.84f - 470 * s, H * 0.84f };
			pe::ui::canvas().rect(mr, pe::Color{ 12, 14, 18, 225 });
			pe::Mat4 rot = glm::mat4_cast(v.rotation);
			pe::Vec3 f = maths::at(rot, pe::Vec3{ 0, 0, 1 });
			drawStageMap(stage_, mr, run_.progress, v.position, std::atan2(f.x, f.z), true);
			ui::text("STAGE MAP", mr.x + 14 * s, mr.y + 10 * s, 26 * s, ui::kAccent, ui::Left, true);
		}
		if (navView_ == 3) {
			drawPaceBook({ W * 0.06f, H * 0.06f, W * 0.88f - 470 * s, H * 0.88f });
		}
		else if (navView_ != 2) {
			// Mini map bottom-left.
			pe::Rect mm = { 16 * s, H - 276 * s, 260 * s, 260 * s };
			pe::ui::canvas().rect(mm, pe::Color{ 12, 14, 18, 200 });
			pe::Mat4 rot = glm::mat4_cast(v.rotation);
			pe::Vec3 f = maths::at(rot, pe::Vec3{ 0, 0, 1 });
			drawStageMap(stage_, mm, run_.progress, v.position, std::atan2(f.x, f.z), true);
		}
		drawNoteTimeline(side);

		// Call stats + hint.
		std::snprintf(buf, sizeof buf, "Calls  good %d   early %d   late %d   missed %d", run_.goodCalls, run_.earlyCalls, run_.lateCalls, run_.missedCalls);
		ui::text(buf, W * 0.5f - 235 * s, H - 64 * s, 22 * s, ui::kTextDim, ui::Center);
		const char* views[] = { "Co-driver seat", "Chase cam", "Stage map", "Pace-note book" };
		ui::text(std::string("[TAB] View: ") + views[navView_] + "     [SPACE] Call next note", W * 0.5f - 235 * s, H - 34 * s, 22 * s, ui::kTextDim, ui::Center);
	}

	void Game::drawPauseMenu() {
		float s = ui::s();
		int W = pe::ui::screenSize().x, H = pe::ui::screenSize().y;
		pe::Rect p = { W * 0.5f - 260 * s, H * 0.5f - 280 * s, 520 * s, 560 * s };
		ui::panel(p, ui::kBg);
		if (run_.partnerLost) {
			ui::text("PARTNER DISCONNECTED", W * 0.5f, p.y + 26 * s, 34 * s, ui::kBad, ui::Center, true);
			float y = p.y + 110 * s;
			// The host keeps the lobby open and waits; the other one does the reconnecting.
			if (session_.isHost()) {
				std::string wait = !relayLost_.empty() ? "The relay is gone, so they can't rejoin." : "Waiting for them to rejoin...";
				if (relayLost_.empty() && !session_.roomCode().empty()) wait += "  (code " + pe::relay::prettyCode(session_.roomCode()) + ")";
				ui::text(wait, W * 0.5f, p.y + 70 * s, 22 * s, ui::kTextDim, ui::Center);
			}
			else {
				ui::text(joinStatus_, W * 0.5f, p.y + 70 * s, 20 * s, ui::kTextDim, ui::Center);
				if (ui::button({ p.x + 40 * s, y, p.width - 80 * s, 60 * s }, session_.active() ? "Reconnecting..." : "Reconnect", !session_.active())) {
					connectTimer_ = 0;
					joinStatus_ = session_.rejoin() ? "Reconnecting..." : "Couldn't reach the server.";
				}
				y += 76 * s;
			}
			if (run_.role == Role::Driver) {
				if (ui::button({ p.x + 40 * s, y, p.width - 80 * s, 60 * s }, "Continue with AI co-driver")) {
					cancelOnline();   // on your own from here
					run_.online = false; run_.partnerLost = false; run_.paused = false; run_.aiCodriver = true;
				}
				y += 76 * s;
			}
			if (ui::button({ p.x + 40 * s, y, p.width - 80 * s, 60 * s }, "Quit to Menu")) {
				endStage(); session_.stop(); openScreen(Screen::MainMenu);
			}
			return;
		}
		ui::text("PAUSED", W * 0.5f, p.y + 26 * s, 50 * s, ui::kAccent, ui::Center, true);
		float y = p.y + 120 * s;
		if (ui::button({ p.x + 40 * s, y, p.width - 80 * s, 60 * s }, "Resume")) {
			run_.paused = false;
			if (run_.online) session_.sendPause(false);
		}
		y += 76 * s;
		if (!run_.online && !rally_.active && !careerMode_) {
			if (ui::button({ p.x + 40 * s, y, p.width - 80 * s, 60 * s }, "Restart Stage")) {
				if (arcadeMode_) startArcade(stageIndex_);
				else startStage(stageIndex_, carIndex_, weather_, timeOfDay_, run_.role, false);
				return;
			}
			y += 76 * s;
		}
		// Volume can be changed without leaving the stage.
		Settings& cfg = settings();
		if (ui::slider({ p.x + 40 * s, y, p.width - 80 * s, 44 * s }, "Master", cfg.masterVolume, 0, 1)) audio::setMaster(cfg.masterVolume);
		y += 52 * s;
		ui::slider({ p.x + 40 * s, y, p.width - 80 * s, 44 * s }, "Engine", cfg.engineVolume, 0, 1); y += 52 * s;
		ui::slider({ p.x + 40 * s, y, p.width - 80 * s, 44 * s }, "Co-driver", cfg.voiceVolume, 0, 1); y += 64 * s;
		if (careerMode_) {
			if (ui::button({ p.x + 40 * s, y, p.width - 80 * s, 60 * s }, "Retire to the Garage")) {
				cfg.save(kSettingsPath);
				careerStageDone(false);
				careerMode_ = false; endStage(); garageSel_ = -1; garageTab_ = 0; openScreen(Screen::Garage);
			}
			return;
		}
		if (ui::button({ p.x + 40 * s, y, p.width - 80 * s, 60 * s }, run_.online ? (session_.isHost() ? "Back to Lobby" : "Leave Rally") : "Quit to Menu")) {
			bool online = run_.online;
			cfg.save(kSettingsPath);
			rally_ = RallyState{};
			endStage();
			if (online && session_.isHost()) { session_.sendBackToLobby(); openScreen(Screen::Lobby); }
			else if (online) { session_.stop(); openScreen(Screen::MainMenu); }
			else openScreen(Screen::MainMenu);
		}
	}

	void Game::drawResults() {
		float s = ui::s();
		int W = pe::ui::screenSize().x, H = pe::ui::screenSize().y;
		const float age = run_.finishedFor - 2.5f;
		pe::Rect p = { W * 0.5f - 420 * s, H * 0.5f - 330 * s, 840 * s, 660 * s };
		ui::panel(p, ui::kBg);
		ui::text("STAGE COMPLETE", W * 0.5f, p.y + 20 * s, 46 * s, ui::kAccent, ui::Center, true);
		ui::text(stage_.def.name + "  -  " + cars_[carIndex_].name, W * 0.5f, p.y + 78 * s, 24 * s, ui::kTextDim, ui::Center);
		// The time runs up to what it was, then the lines below appear one by one.
		const float counted = anim::outCubic((age - 0.25f) / 1.0f);
		ui::text(ui::formatTime(run_.finishTime * counted), W * 0.5f, p.y + 112 * s, 72 * s, counted < 1.0f ? ui::kAccent : ui::kText, ui::Center);
		const float ranked = anim::unit((age - 1.25f) / 0.35f), stamp = 26 * s * (2.2f - 1.2f * anim::outBack(ranked)) * (run_.rank == 1 ? 1.0f + 0.05f * std::sin(age * 6.0f) : 1.0f);
		if (run_.rank > 0 && ranked > 0) ui::text(run_.rank == 1 ? "NEW STAGE RECORD!" : "Leaderboard position #" + std::to_string(run_.rank), W * 0.5f, p.y + 203 * s - stamp * 0.5f, stamp, fade(run_.rank == 1 ? ui::kGood : ui::kAccent, ranked), ui::Center);

		float y = p.y + 240 * s;
		float lx = p.x + 60 * s, rx = p.x + p.width * 0.5f + 20 * s;
		char buf[96];
		auto row = [&](float x, const std::string& a, const std::string& b, pe::Color c = ui::kText) {
			const float in = anim::outCubic((age - 0.4f - (y - p.y - 240 * s) / (600 * s)) / 0.35f);
			ui::text(a, x - (1 - in) * 40 * s, y, 24 * s, fade(ui::kTextDim, in));
			ui::text(b, x + 330 * s + (1 - in) * 40 * s, y, 24 * s, fade(c, in), ui::Right);
		};
		row(lx, "Stage time", ui::formatTime(run_.stageTime));
		row(rx, "Split 1", ui::formatTime(run_.splitTimes[0])); y += 36 * s;
		std::snprintf(buf, sizeof buf, "+%.0fs", run_.penalties);
		row(lx, "Penalties", buf, run_.penalties > 0 ? ui::kBad : ui::kGood);
		row(rx, "Split 2", ui::formatTime(run_.splitTimes[1])); y += 36 * s;
		row(lx, "Resets", std::to_string(run_.resets));
		row(rx, "Corner cuts", std::to_string(run_.cuts)); y += 50 * s;

		ui::text("Pace-note calls", lx, y, 26 * s, ui::kAccent); y += 38 * s;
		bool humanNav = run_.online || run_.role == Role::Navigator;
		if (humanNav) {
			row(lx, "On time", std::to_string(run_.goodCalls), ui::kGood);
			row(rx, "Early", std::to_string(run_.earlyCalls), run_.earlyCalls ? ui::kAccent : ui::kText); y += 36 * s;
			row(lx, "Late", std::to_string(run_.lateCalls), run_.lateCalls ? ui::kBad : ui::kText);
			row(rx, "Missed", std::to_string(run_.missedCalls), run_.missedCalls ? ui::kBad : ui::kText); y += 36 * s;
			int total = run_.goodCalls + run_.earlyCalls + run_.lateCalls + run_.missedCalls;
			std::snprintf(buf, sizeof buf, "Timing score: %d%%", total ? (int)(100.0f * run_.goodCalls / total) : 0);
			ui::text(buf, lx, y, 24 * s, ui::kText);
		}
		else ui::text("AI co-driver called " + std::to_string((int)notes_.size()) + " notes.", lx, y, 24 * s, ui::kTextDim);

		float by = p.y + p.height - 90 * s;
		float bw = (p.width - 100 * s) / 3.0f;

		// --- Career: prize money, then back to the garage ---
		if (careerMode_) {
			char cb[96];
			const float paid = anim::outCubic((age - 1.0f) / 1.2f);   // the money rolls in
			std::snprintf(cb, sizeof cb, "Prize money: $%.0f   -   bank $%.0f", careerReward_ * paid, career_.money - careerReward_ * (1.0f - paid));
			ui::text(cb, W * 0.5f, by - 44 * s, 28 * s, ui::kGood, ui::Center);
			if (ui::button({ p.x + p.width * 0.5f - bw * 0.75f, by, bw * 1.5f, 60 * s }, "Back to the Garage")) {
				careerMode_ = false; endStage(); garageSel_ = -1; garageTab_ = 0; openScreen(Screen::Garage);
			}
			return;
		}

		// --- Rally mode: running total and the next stage ---
		if (rally_.active) {
			bool last = rally_.index + 1 >= rally_.count;
			char rb[128];
			std::string evName = rally_.event < (int)eventNames_.size() ? eventNames_[rally_.event] : std::string("RALLY");
			std::snprintf(rb, sizeof rb, "%s  stage %d of %d   total %s", evName.c_str(), rally_.index + 1, rally_.count, ui::formatTime(rally_.total).c_str());
			ui::text(last ? "RALLY COMPLETE  -  total " + ui::formatTime(rally_.total) : std::string(rb), W * 0.5f, by - 44 * s, 28 * s, last ? ui::kGood : ui::kAccent, ui::Center);
			bool canDrive = !run_.online || session_.isHost();
			if (!last && canDrive) {
				if (ui::button({ p.x + 30 * s, by, bw * 1.6f, 60 * s }, "Next Stage (" + std::to_string(rally_.index + 2) + "/" + std::to_string(rally_.count) + ")")) {
					rally_.index++;
					if (run_.online) { endStage(); hostStartStage(); }
					else startStage(rally_.stageAt(rally_.index), carIndex_, weather_, timeOfDay_, run_.role, false);
					return;
				}
			}
			else if (!canDrive) ui::text("Waiting for the host...", p.x + 30 * s, by + 16 * s, 22 * s, ui::kTextDim);
			if (ui::button({ p.x + p.width - 30 * s - bw * 1.2f, by, bw * 1.2f, 60 * s }, last ? (run_.online && session_.isHost() ? "Back to Lobby" : "Finish") : "Abandon Rally")) {
				bool online = run_.online;
				rally_ = RallyState{};
				endStage();
				if (online && session_.isHost()) { session_.sendBackToLobby(); lobby_.clientReady = false; lobbyChanged(); openScreen(Screen::Lobby); }
				else if (online) { session_.stop(); openScreen(Screen::MainMenu); }
				else openScreen(Screen::MainMenu);
			}
			return;
		}

		if (!run_.online) {
			if (ui::button({ p.x + 30 * s, by, bw, 60 * s }, "Retry")) { startStage(stageIndex_, carIndex_, weather_, timeOfDay_, run_.role, false); return; }
			if (ui::button({ p.x + 50 * s + bw, by, bw, 60 * s }, "Next Stage")) {
				int next = (stageIndex_ + 1) % std::max(1, (int)stageDefs_.size());
				startStage(next, carIndex_, weather_, timeOfDay_, run_.role, false);
				return;
			}
			if (ui::button({ p.x + 70 * s + 2 * bw, by, bw, 60 * s }, "Main Menu")) { endStage(); openScreen(Screen::MainMenu); }
		}
		else if (session_.isHost()) {
			if (ui::button({ p.x + 30 * s, by, bw * 1.5f, 60 * s }, "Back to Lobby")) {
				endStage(); session_.sendBackToLobby(); lobby_.clientReady = false; lobbyChanged(); openScreen(Screen::Lobby);
			}
			if (ui::button({ p.x + 70 * s + bw * 1.5f, by, bw * 1.5f - 40 * s, 60 * s }, "Swap Roles & Lobby")) {
				endStage(); lobby_.driverIsHost = !lobby_.driverIsHost; lobby_.clientReady = false;
				session_.sendBackToLobby(); lobbyChanged(); openScreen(Screen::Lobby);
			}
		}
		else {
			ui::text("Waiting for the host to continue...", W * 0.5f, by - 30 * s, 22 * s, ui::kTextDim, ui::Center);
			if (ui::button({ p.x + p.width * 0.5f - bw * 0.5f, by, bw, 60 * s }, "Leave")) { endStage(); session_.stop(); openScreen(Screen::MainMenu); }
		}
	}

	void Game::drawDebug() {
		float s = ui::s();
		const VehicleTelemetry& t = car_.telemetry();
		const CarVisual& v = displayCar();
		pe::Rect r = { 300 * s, 12 * s, 560 * s, 300 * s };
		pe::ui::canvas().rect(r, pe::Color{ 0, 0, 0, 170 });
		char buf[160];
		float y = r.y + 8 * s;
		auto line = [&](const char* txt) { ui::text(txt, r.x + 10 * s, y, 19 * s, ui::kText); y += 22 * s; };
		std::snprintf(buf, sizeof buf, "FPS %d   speed %.1f km/h   rpm %.0f   gear %d   boost %.2f", app().fps(), v.speed * 3.6f, v.rpm, v.gear, v.boost); line(buf);
		std::snprintf(buf, sizeof buf, "latG %.2f  longG %.2f  drive %.0f N  wheels %d  slip F %.2f R %.2f", t.lateralG, t.longG, t.driveForce, t.wheelsOnGround, t.frontSlip, t.rearSlip); line(buf);
		std::snprintf(buf, sizeof buf, "progress %.1f / %.0f   lateral %.2f   hint %d", run_.progress, stage_.finishS, run_.lateral, run_.hint); line(buf);
		std::snprintf(buf, sizeof buf, "damage eng %.2f steer %.2f susp %.2f  dirt %.2f  lights %d", car_.engineDamage, car_.steeringDamage, car_.suspensionDamage, car_.dirt, car_.lightsBroken); line(buf);
		const char* names[] = { "FL", "FR", "RL", "RR" };
		for (int i = 0; i < 4; ++i) {
			const Wheel& w = car_.wheel(i);
			std::snprintf(buf, sizeof buf, "%s  load %5.0f  comp %.3f  slipA %+.3f  slip %.2f  %s%s%s  %s", names[i], w.load, w.compression, w.slipAngle, w.slipRatio,
				w.contact ? "" : "AIR ", w.spinning ? "SPIN " : "", w.locked ? "LOCK " : "", surfaceProps(w.surface).name);
			line(buf);
		}
		line("F5: reload res/data/cars.json   F3: hide");
	}
}
