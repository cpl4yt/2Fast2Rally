#include "game/game.h"
#include "core/app.h"
#include "core/anim.h"
#include "core/flat.h"
#include "core/input.h"
#include "core/log.h"
#include "core/ui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

// Arcade mode: the menu, the run, the HUD and what it adds to the stage. The
// rules themselves are in arcade.cpp.
namespace rally {
	namespace {
		const pe::Color kStarColor = { 255, 205, 50, 255 }, kNitroColor = { 70, 170, 255, 255 }, kClockColor = { 90, 235, 130, 255 };
		const pe::Color kMedals[] = { { 150, 155, 165, 255 }, { 205, 127, 60, 255 }, { 205, 215, 225, 255 }, { 255, 205, 50, 255 } };
		const char* kMedalNames[] = { "NO MEDAL", "BRONZE", "SILVER", "GOLD" };

		pe::Color dim(pe::Color c, float a) { c.a = (unsigned char)(c.a * anim::unit(a)); return c; }
		pe::Color shade(pe::Color c, float k) { return { (unsigned char)(c.r * k), (unsigned char)(c.g * k), (unsigned char)(c.b * k), c.a }; }

		// 1234567 -> "1,234,567"
		std::string grouped(int n) {
			std::string t = std::to_string(std::max(0, n));
			for (int i = (int)t.size() - 3; i > 0; i -= 3) t.insert(i, ",");
			return t;
		}

		// A flat shape with some thickness, standing up and facing local z.
		void slab(const pe::Mat4& m, const std::vector<pe::Vec2>& outline, float half, pe::Color face, pe::Color rim) {
			const auto at = [&](pe::Vec2 p, float z) { return maths::at(m, pe::Vec3{ p.x, p.y, z }); };
			for (size_t i = 0; i < outline.size(); ++i) {
				const pe::Vec2 a = outline[i], b = outline[(i + 1) % outline.size()];
				for (float z : { -half, half }) flat::quad(at({ 0, 0 }, z * 1.6f), at(a, z), at(b, z), at(b, z), face, shade(face, 0.86f));
				flat::quad(at(a, -half), at(b, -half), at(b, half), at(a, half), rim);
			}
		}
		std::vector<pe::Vec2> ringOf(int points, float outer, float inner) {
			std::vector<pe::Vec2> out;
			for (int i = 0; i < points; ++i) {
				const float a = i * 2 * maths::kPi / points, r = i % 2 ? inner : outer;
				out.push_back({ std::sin(a) * r, std::cos(a) * r });
			}
			return out;
		}
	}

	std::string Game::arcadeBoardId(int stage) const {
		return "arcade_" + ((stage >= 0 && stage < (int)stageDefs_.size()) ? stageDefs_[stage].id : std::string());
	}

	// ------------------------------------------------------------------
	// Menu
	// ------------------------------------------------------------------
	void Game::screenArcadeSetup() {
		const float s = ui::s();
		const float x = 90 * s, w = 640 * s, h = 56 * s, g = 12 * s;
		float y = pe::ui::screenSize().y * 0.08f;
		ui::text("ARCADE", x, y, 70 * s, ui::kAccent, ui::Left, true);
		y += 88 * s;
		ui::text("Beat the clock. Drift, jump and scrape past trees for points.", x, y, 24 * s, ui::kText);
		y += 46 * s;

		std::vector<std::string> stages, carNames, levels;
		for (auto& d : stageDefs_) stages.push_back(d.name);
		for (auto& c : cars_) carNames.push_back(c.name);
		for (int i = 0; i < (int)ArcadeDifficulty::Count; ++i) levels.push_back(arcadeDifficultyName((ArcadeDifficulty)i));
		ui::choice({ x, y, w, h }, "Stage", stageIndex_, stages); y += h + g;
		if (ui::choice({ x, y, w, h }, "Car", carIndex_, carNames)) menuCarRender_.build(cars_[carIndex_]);
		y += h + g;
		ui::choice({ x, y, w, h }, "Difficulty", arcadeDifficulty_, levels); y += h + g;
		int wi = (int)weather_, ti = (int)timeOfDay_;
		if (ui::choice({ x, y, w, h }, "Weather", wi, { "Clear", "Overcast", "Rain" })) weather_ = (Weather)wi;
		y += h + g;
		if (ui::choice({ x, y, w, h }, "Time of day", ti, { "Day", "Dusk", "Night" })) timeOfDay_ = (TimeOfDay)ti;
		y += h + g * 2;

		const auto& top = leaderboard_.top(arcadeBoardId(stageIndex_));
		ui::text(top.empty() ? "No score set yet" : "Best: " + grouped(top.front().score) + "  (" + top.front().driver + ", " + top.front().car + ")", x, y, 24 * s, ui::kAccent);
		y += 44 * s;

		const auto tip = [&](pe::Color c, const char* name, const char* what) {
			pe::ui::canvas().circle({ x + 10 * s, y + 13 * s }, 8 * s, c);
			ui::text(name, x + 30 * s, y, 22 * s, ui::kText);
			ui::text(what, x + 170 * s, y, 22 * s, ui::kTextDim);
			y += 31 * s;
		};
		tip(ui::kText, "Checkpoints", "put seconds back on the clock");
		tip(ui::kAccent, "Tricks", "chain them to raise the multiplier - a crash loses it all");
		tip(kStarColor, "Stars", "points, and they keep a combo going");
		tip(kNitroColor, "Nitro", "Left Shift, or A / Cross. Slides, jumps and cans fill it");
		tip(kClockColor, "Clocks", "three more seconds");
		y += 20 * s;

		if (ui::button({ x, y, w * 0.6f, 66 * s }, "GO!", !stageDefs_.empty())) { startArcade(stageIndex_); return; }
		if (ui::button({ x + w * 0.64f, y, w * 0.36f, 66 * s }, "Back") || ui::back()) openScreen(Screen::MainMenu);
	}

	// ------------------------------------------------------------------
	// The run
	// ------------------------------------------------------------------
	void Game::startArcade(int stage) {
		rally_ = RallyState{};
		arcadeNext_ = true;   // startStage() takes it: any other way into a stage is a normal one
		startStage(stage, carIndex_, weather_, timeOfDay_, Role::Driver, false);
	}

	void Game::arcadeStep(float h, const DriveInput& in, float crash) {
		ArcadeCar c;
		c.position = car_.position();
		c.velocity = car_.velocity();
		c.forward = car_.forward();
		c.progress = run_.progress;
		c.halfWidth = car_.spec().halfExtents.x;
		c.wheelsOnGround = car_.telemetry().wheelsOnGround;
		c.upright = car_.up().y > 0.5f;
		c.crash = crash;
		c.nitroHeld = in.nitro;
		arcade_.step(h, c, statics_);
		if (arcade_.timeUp) arcadeEnd();
	}

	// The clock ran out, or the car crossed the line.
	void Game::arcadeEnd() {
		if (run_.phase == RunPhase::Finished) return;
		run_.phase = RunPhase::Finished;
		run_.finishedFor = 0;
		run_.finishTime = run_.stageTime;
		car_.nitro = false;
		if (arcade_.timeUp) { setMessage("TIME UP!", ui::kBad, 4.0f); cue("timeup", [&] { voice_.beep(false); }); return; }
		arcade_.finish();
		setMessage("FINISH!", ui::kAccent, 4.0f);
		voice_.sayOne("finished");
		cue("finish");
		if (run_.recorded || auto_.selfTest) return;
		RunRecord r;
		r.time = run_.finishTime;
		r.score = arcade_.score;
		r.resets = run_.resets;
		r.driver = settings().playerName;
		r.navigator = arcadeDifficultyName(arcade_.difficulty);   // there is no co-driver: the board shows this instead
		r.car = cars_[carIndex_].name;
		r.date = todayString();
		run_.rank = leaderboard_.add(arcadeBoardId(stageIndex_), r);
		run_.recorded = true;
	}

	// Once a frame: what happened in the steps, and everything that moves for show.
	void Game::arcadeFrame(float dt) {
		ArcadeHud& a = arcadeHud_;
		const CarVisual& v = displayCar();
		const int quality = settings().particleQuality;
		for (const ArcadeEvent& e : arcade_.events) {
			switch (e.kind) {
			case ArcadeEvent::Trick:
				a.popups.push_back({ e.text, "+" + grouped(e.points), ui::kText, 0 });
				a.comboPop = 1.0f;
				break;
			case ArcadeEvent::Pickup: {
				const pe::Color c = e.points > 0 ? kStarColor : e.text == "NITRO" ? kNitroColor : kClockColor;
				if (!e.text.empty()) a.popups.push_back({ e.text, "", c, 0 });
				if (quality > 0) particles_.emitSparkle(e.pos, v.velocity, c, quality > 1 ? 16 : 7);
				cue("pickup", [&] { sfx_.play("click", settings().effectsVolume, 0.08f); });
				break;
			}
			case ArcadeEvent::Banked:
				a.popups.push_back({ "BANKED", grouped(e.points), ui::kGood, 0 });
				a.scorePop = 1.0f;
				if (e.points >= 1000) cue("combo", [&] { sfx_.play("split", settings().effectsVolume * 0.7f); });
				break;
			case ArcadeEvent::Lost:
				a.popups.push_back({ "COMBO LOST", "", ui::kBad, 0 });
				cue("penalty");
				break;
			case ArcadeEvent::Gate:
				setMessage("CHECKPOINT  +" + std::to_string(e.points) + "s", ui::kGood, 1.8f);
				a.clockPop = 1.0f;
				cue("split");
				break;
			case ArcadeEvent::TimeUp: break;
			}
		}
		arcade_.events.clear();
		while (a.popups.size() > 5) a.popups.erase(a.popups.begin());

		for (auto& p : a.popups) p.age += dt;
		a.popups.erase(std::remove_if(a.popups.begin(), a.popups.end(), [](const auto& p) { return p.age > 1.8f; }), a.popups.end());
		a.age += dt;
		a.comboPop = std::max(0.0f, a.comboPop - dt * 4.0f);
		a.scorePop = std::max(0.0f, a.scorePop - dt * 2.5f);
		a.clockPop = std::max(0.0f, a.clockPop - dt * 1.5f);
		a.score = arcade_.score - a.score < 1.0f ? (float)arcade_.score : anim::follow(a.score, (float)arcade_.score, 7.0f, dt);

		// The last seconds tick.
		const int left = (int)std::ceil(arcade_.clock);
		if (run_.phase == RunPhase::Running && left != a.lastTick) {
			if (left <= 5 && left > 0 && left < a.lastTick) cue("beep", [&] { voice_.beep(false); });
			a.lastTick = left;
		}

		const bool on = arcade_.boosting && run_.phase == RunPhase::Running;
		if (on && !a.wasOn) cue("nitro", [] { synth::triggerBackfire(3); });
		if (!on && a.wasOn) synth::triggerBlowOff();
		a.wasOn = on;
		a.boost = anim::follow(a.boost, on ? 1.0f : 0.0f, on ? 7.0f : 4.0f, dt);
		if (on) particles_.emitNitro(v, cars_[carIndex_], dt, quality);
	}

	// ------------------------------------------------------------------
	// On the stage
	// ------------------------------------------------------------------
	void Game::drawArcade3D() {
		static const std::vector<pe::Vec2> star = ringOf(10, 0.62f, 0.27f), disc = ringOf(16, 0.55f, 0.55f), bottle = {
			{ -0.24f, -0.55f }, { 0.24f, -0.55f }, { 0.24f, 0.25f }, { 0.1f, 0.42f }, { 0.1f, 0.58f }, { -0.1f, 0.58f }, { -0.1f, 0.42f }, { -0.24f, 0.25f } };
		const float t = arcadeHud_.age;
		constexpr float kSee = 190.0f;
		const auto shows = [&](const ArcadePickup& p, float& size) {
			if (p.taken || p.s < run_.progress - 20.0f || p.s > run_.progress + kSee + 40.0f) return false;
			size = anim::unit((kSee - glm::distance(p.pos, cam_.position)) / 25.0f);   // grows out of nothing far off
			return size > 0.0f;
		};
		float size = 0;
		for (const ArcadePickup& p : arcade_.pickups) {
			if (!shows(p, size)) continue;
			const float turn = t * 2.6f + p.s * 0.12f;
			const pe::Mat4 m = maths::move(p.pos + pe::Vec3{ 0, 0.1f * std::sin(t * 3.0f + p.s * 0.3f), 0 }) * maths::turnY(turn) * maths::size(pe::Vec3(size));
			const float shine = 0.8f + 0.2f * std::fabs(std::cos(turn));
			switch (p.kind) {
			case ArcadePickup::Star: slab(m, star, 0.09f, shade(kStarColor, shine), { 205, 130, 20, 255 }); break;
			case ArcadePickup::Nitro:
				slab(m * maths::turnZ(0.35f), bottle, 0.16f, shade(kNitroColor, shine), { 25, 80, 190, 255 });
				break;
			case ArcadePickup::Clock:
				slab(m, disc, 0.1f, shade(kClockColor, shine), { 30, 130, 65, 255 });
				for (float z : { -0.18f, 0.18f }) {
					const auto at = [&](float x, float y) { return maths::at(m, pe::Vec3{ x, y, z }); };
					flat::quad(at(-0.04f, 0), at(0.04f, 0), at(0.04f, 0.42f), at(-0.04f, 0.42f), { 15, 50, 28, 255 });
					flat::quad(at(0, -0.04f), at(0, 0.04f), at(0.3f, 0.04f), at(0.3f, -0.04f), { 15, 50, 28, 255 });
				}
				break;
			}
		}
		flat::draw();

		// A halo behind each.
		const pe::Vec3 right = maths::unit(glm::cross(cam_.target - cam_.position, cam_.up)), up(0, 1, 0);
		for (const ArcadePickup& p : arcade_.pickups) {
			if (!shows(p, size)) continue;
			const pe::Color c = dim(p.kind == ArcadePickup::Star ? kStarColor : p.kind == ArcadePickup::Nitro ? kNitroColor : kClockColor, 0.35f);
			const float r = size * (p.kind == ArcadePickup::Star ? 0.95f : 1.35f);
			flat::quad(p.pos - (right + up) * r, p.pos + (right - up) * r, p.pos + (right + up) * r, p.pos - (right - up) * r, c);
		}
		flat::draw(&world_.particleTexture(), true, false);

		// The next checkpoint: pillars of light on both sides, and a line across the road.
		if (arcade_.nextGate < (int)arcade_.gates.size() && run_.phase != RunPhase::Finished) {
			const ArcadeGate& g = arcade_.gates[arcade_.nextGate];
			const float near = anim::unit((g.s - run_.progress > 0 ? 320.0f - (g.s - run_.progress) : 0.0f) / 80.0f);
			if (near > 0) {
				const bool last = arcade_.nextGate + 1 == (int)arcade_.gates.size();
				const RoadSample r = stage_.sampleAt(g.s);
				const pe::Vec3 across = { r.right.x, 0, r.right.y }, ahead = { r.dir.x, 0, r.dir.y };
				const float hw = stage_.halfWidth() + 0.6f, beat = 0.75f + 0.25f * std::sin(t * 5.0f);
				const pe::Color c = last ? kStarColor : pe::Color{ 60, 225, 255, 255 };
				const pe::Color bright = dim(c, 0.75f * near * beat), none = dim(c, 0.0f);
				for (float side : { -1.0f, 1.0f }) {
					const pe::Vec3 foot = r.pos + across * (side * hw) - up * 0.4f, top = foot + up * 9.0f;
					for (const pe::Vec3& w : { across * 0.45f, ahead * 0.45f }) flat::quad(foot - w, top - w, top + w, foot + w, bright, none);
				}
				const pe::Vec3 l = r.pos - across * hw + up * 0.09f, e = r.pos + across * hw + up * 0.09f;
				flat::quad(l - ahead * 0.6f, l + ahead * 0.6f, e + ahead * 0.6f, e - ahead * 0.6f, dim(c, 0.5f * near * beat));
				flat::draw(nullptr, true, false);
			}
		}
	}

	// ------------------------------------------------------------------
	// HUD
	// ------------------------------------------------------------------
	void Game::drawArcadeHud() {
		const float s = ui::s();
		const float W = pe::ui::screenSize().x, H = pe::ui::screenSize().y;
		const ArcadeHud& a = arcadeHud_;
		const pe::Color back = { 15, 16, 20, 180 };
		char buf[64];

		// --- Clock (top centre): jumps at a checkpoint, throbs when it runs low ---
		{
			const float left = arcade_.clock;
			const bool low = left < 10.0f && run_.phase == RunPhase::Running;
			const float beat = low ? 1.0f - (left - std::floor(left)) : 0.0f;
			const float size = 62 * s * (1.0f + 0.3f * a.clockPop * a.clockPop + (low ? 0.16f * (1.0f - beat) : 0.0f));
			shapes::rounded({ W * 0.5f - 110 * s, 8 * s, 220 * s, 62 * s }, 0.25f, low ? pe::Color{ 120, 20, 18, 210 } : back);
			std::snprintf(buf, sizeof buf, low ? "%.1f" : "%.0f", low ? left : std::ceil(left));
			ui::text(buf, W * 0.5f, 39 * s - size * 0.5f, size, a.clockPop > 0.1f ? ui::kGood : ui::kText, ui::Center, true);
			if (arcade_.nextGate < (int)arcade_.gates.size()) {
				const bool last = arcade_.nextGate + 1 == (int)arcade_.gates.size();
				std::snprintf(buf, sizeof buf, "%s in %.0f m", last ? "Finish" : "Checkpoint", std::max(0.0f, arcade_.gates[arcade_.nextGate].s - run_.progress));
				ui::text(buf, W * 0.5f, 72 * s, 19 * s, ui::kTextDim, ui::Center);
			}
		}

		// --- Score (top left) ---
		shapes::rounded({ 16 * s, 12 * s, 300 * s, 92 * s }, 0.15f, back);
		ui::text("SCORE", 32 * s, 20 * s, 20 * s, ui::kTextDim);
		ui::text(grouped((int)a.score), 32 * s, 42 * s - 5 * s * a.scorePop, 46 * s * (1.0f + 0.2f * a.scorePop), a.scorePop > 0.1f ? ui::kGood : ui::kText);
		std::snprintf(buf, sizeof buf, "%d / %d", arcade_.stars, arcade_.starCount);
		ui::text(buf, 302 * s, 20 * s, 20 * s, kStarColor, ui::Right);

		// --- Combo (top right), with what just happened below it ---
		float y = 20 * s;
		const float right = W - 28 * s;
		if (arcade_.multiplier > 0 || arcade_.drift > 0.3f) {
			const float pw = 330 * s, ph = 112 * s;
			shapes::rounded({ W - 16 * s - pw, 12 * s, pw, ph }, 0.15f, back);
			const float grow = 1.0f + 0.45f * a.comboPop * a.comboPop;
			const float heat = (arcade_.multiplier - 1) / (float)(ArcadeRun::kMaxMultiplier - 1);
			const pe::Color hot = { 255, (unsigned char)(215 - 135 * anim::unit(heat)), (unsigned char)(70 - 30 * anim::unit(heat)), 255 };
			ui::text("x" + std::to_string(std::max(1, arcade_.multiplier)), right - 40 * s, 54 * s - 35 * s * grow, 70 * s * grow, hot, ui::Center, true);
			ui::text(grouped((int)(arcade_.pot + arcade_.driftPoints)), right - 100 * s, 28 * s, 48 * s, ui::kText, ui::Right);
			if (arcade_.drift > 0.3f) {
				std::snprintf(buf, sizeof buf, "drifting  %.1f s", arcade_.drift);
				ui::text(buf, right - 100 * s, 78 * s, 20 * s, ui::kAccent, ui::Right);
			}
			const float hold = arcade_.multiplier > 0 ? anim::unit(arcade_.comboTime / ArcadeRun::kComboTime) : 1.0f;
			pe::ui::canvas().rect({ W - 16 * s - pw + 14 * s, 12 * s + ph - 12 * s, (pw - 28 * s) * hold, 5 * s }, hot);
			y = 12 * s + ph + 14 * s;
		}
		for (auto p = a.popups.rbegin(); p != a.popups.rend(); ++p) {
			const float in = anim::outBack(p->age / 0.25f), out = anim::unit((1.8f - p->age) / 0.4f);
			const std::string line = p->points.empty() ? p->text : p->text + "  " + p->points;
			ui::text(line, right + (1.0f - in) * 90 * s, y, 30 * s, dim(p->color, out * p->age / 0.08f), ui::Right);
			y += 36 * s * out;
		}

		// --- Speed and nitro (bottom right) ---
		if (!cockpitCluster()) {
			const bool mph = settings().useMph;
			std::snprintf(buf, sizeof buf, "%d", (int)(std::fabs(displayCar().speed) * (mph ? 2.23694f : 3.6f)));
			const float size = 120 * s * (1.0f + 0.08f * a.boost);
			ui::text(buf, W - 120 * s, H - 142 * s - size * 0.5f, size, a.boost > 0.3f ? kNitroColor : ui::kText, ui::Right, true);
			ui::text(mph ? "mph" : "km/h", W - 108 * s, H - 130 * s, 28 * s, ui::kTextDim);
		}
		{
			const pe::Rect bar = { W - 400 * s, H - 66 * s, 370 * s, 30 * s };
			const bool full = arcade_.nitro > 0.98f;
			shapes::rounded({ bar.x - 5 * s, bar.y - 5 * s, bar.width + 10 * s, bar.height + 10 * s }, 0.5f, back);
			if (arcade_.nitro > 0.01f) {
				const float glow = arcade_.boosting ? 0.5f + 0.5f * std::sin(a.age * 40.0f) : full ? 0.4f + 0.4f * std::sin(a.age * 6.0f) : 0.0f;
				const pe::Color c = { (unsigned char)(70 + 150 * glow), (unsigned char)(170 + 65 * glow), 255, 255 };
				shapes::rounded({ bar.x, bar.y, std::max(bar.height, bar.width * arcade_.nitro), bar.height }, 0.5f, c);
			}
			ui::text(input::usingGamepad() ? "NITRO  [A]" : "NITRO  [Shift]", bar.x + bar.width * 0.5f, bar.y + 4 * s, 21 * s, ui::kText, ui::Center);
		}
	}

	void Game::drawArcadeResults() {
		const float s = ui::s();
		const float W = pe::ui::screenSize().x, H = pe::ui::screenSize().y;
		const float age = run_.finishedFor - 2.5f;
		const pe::Rect p = { W * 0.5f - 420 * s, H * 0.5f - 330 * s, 840 * s, 660 * s };
		const bool out = arcade_.timeUp;
		ui::panel(p, ui::kBg);
		ui::text(out ? "TIME UP" : "STAGE COMPLETE", W * 0.5f, p.y + 20 * s, 46 * s, out ? ui::kBad : ui::kAccent, ui::Center, true);
		ui::text(stage_.def.name + "  -  " + cars_[carIndex_].name + "  -  " + arcadeDifficultyName(arcade_.difficulty), W * 0.5f, p.y + 78 * s, 24 * s, ui::kTextDim, ui::Center);

		const float counted = anim::outCubic((age - 0.25f) / 1.2f);
		ui::text(grouped((int)(arcade_.score * counted)), W * 0.5f, p.y + 108 * s, 84 * s, counted < 1.0f ? ui::kAccent : ui::kText, ui::Center, true);

		// The medal stamps down once the score has been counted.
		const int medal = arcade_.medal();
		const float shown = anim::unit((age - 1.4f) / 0.35f);
		std::string line = out ? std::to_string((int)std::max(0.0f, stage_.finishS - run_.progress)) + " m short of the finish" : std::string(kMedalNames[medal]);
		if (!out && medal < 3) line += "   -   " + std::string(kMedalNames[medal + 1]) + " at " + grouped(medal == 1 ? arcade_.silverScore : arcade_.goldScore);
		if (shown > 0) {
			const float size = 32 * s * (2.2f - 1.2f * anim::outBack(shown));
			ui::text(line, W * 0.5f, p.y + 222 * s - size * 0.5f, size, dim(kMedals[medal], shown), ui::Center);
			if (run_.rank > 0) ui::text(run_.rank == 1 ? "NEW HIGH SCORE!" : "Leaderboard position #" + std::to_string(run_.rank), W * 0.5f, p.y + 246 * s, 24 * s, dim(run_.rank == 1 ? ui::kGood : ui::kAccent, shown), ui::Center);
		}

		const float top = p.y + 298 * s, lx = p.x + 60 * s, rx = p.x + p.width * 0.5f + 20 * s;
		char buf[64];
		int n = 0;
		const auto row = [&](const std::string& what, const std::string& value, pe::Color c = ui::kText) {
			const float in = anim::outCubic((age - 0.5f - n / 2 * 0.09f) / 0.35f), x = n % 2 ? rx : lx, y = top + (n / 2) * 40 * s;
			ui::text(what, x - (1 - in) * 40 * s, y, 24 * s, dim(ui::kTextDim, in));
			ui::text(value, x + 330 * s + (1 - in) * 40 * s, y, 24 * s, dim(c, in), ui::Right);
			++n;
		};
		std::snprintf(buf, sizeof buf, "%d / %d", arcade_.stars, arcade_.starCount);
		row("Best combo", grouped(arcade_.bestCombo), ui::kAccent);
		row("Stars", buf, kStarColor);
		std::snprintf(buf, sizeof buf, "%.1f s", arcade_.bestDrift); row("Longest drift", buf);
		std::snprintf(buf, sizeof buf, "%.1f s", arcade_.bestAir); row("Biggest air", buf);
		row("Near misses", std::to_string(arcade_.nearMisses));
		row("Crashes", std::to_string(arcade_.crashes), arcade_.crashes ? ui::kBad : ui::kGood);
		if (!out) {
			row("Time left bonus", "+" + grouped(arcade_.timeBonus), ui::kGood);
			row("Clean run bonus", "+" + grouped(arcade_.cleanBonus), arcade_.cleanBonus ? ui::kGood : ui::kTextDim);
		}
		row("Stage time", ui::formatTime(run_.finishTime));

		const float by = p.y + p.height - 90 * s, bw = (p.width - 100 * s) / 3.0f;
		if (ui::button({ p.x + 30 * s, by, bw, 60 * s }, "Retry")) { startArcade(stageIndex_); return; }
		if (ui::button({ p.x + 50 * s + bw, by, bw, 60 * s }, "Next Stage")) { startArcade((stageIndex_ + 1) % std::max(1, (int)stageDefs_.size())); return; }
		if (ui::button({ p.x + 70 * s + 2 * bw, by, bw, 60 * s }, "Arcade Menu")) { endStage(); openScreen(Screen::Arcade); }
	}

	void Game::logArcade() const {
		log::info("arcade: %s level=%s finished=%d time=%.1f left=%.1f gates=%d/%d score=%d medal=%d silver=%d gold=%d combo=%d drift=%.1f air=%.1f near=%d stars=%d/%d crashes=%d nitro=%.2f",
			stage_.def.id.c_str(), arcadeDifficultyName(arcade_.difficulty), run_.phase == RunPhase::Finished && !arcade_.timeUp ? 1 : 0, run_.stageTime, arcade_.clock,
			arcade_.nextGate, (int)arcade_.gates.size(), arcade_.score, arcade_.medal(), arcade_.silverScore, arcade_.goldScore, arcade_.bestCombo, arcade_.bestDrift, arcade_.bestAir,
			arcade_.nearMisses, arcade_.stars, arcade_.starCount, arcade_.crashes, arcade_.nitro);
	}
}
