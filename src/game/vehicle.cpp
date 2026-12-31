#include "game/vehicle.h"
#include <cmath>
#include <algorithm>

namespace rally {
	namespace {
		constexpr float kG = 9.81f;
		constexpr float kRadToRpm = 60.0f / (2.0f * maths::kPi);

		// --- Drivetrain ---
		constexpr int kDriveSteps = 10;          // per tick: wheels are light and tyres stiff
		constexpr float kWheelInertia = 1.1f;    // kg m^2, wheel, tyre, disc and shaft
		constexpr float kPeakSlipRatio = 0.10f;  // where the tyre pulls hardest (scaled by surface)
		constexpr float kSpinGrip = 0.93f;       // of peak, once fully spinning up
		constexpr float kSlipRefSpeed = 3.0f;    // m/s, keeps the slip ratio sane near a standstill
		// The differentials' lock (CarSpec::Diff) is taken up at this much per
		// rad/s of speed difference across them.
		constexpr float kDiffStiffness = 70.0f;  // Nm per rad/s

		// Rise to the peak at x = 1, then fall away to `slide`.
		float tyreCurve(float x, float slide) {
			return x < 1.0f ? std::sin(x * maths::kPi * 0.5f) : 1.0f - (1.0f - slide) * std::min(1.0f, (x - 1.0f) / 1.5f);
		}

		pe::Vec3 add(pe::Vec3 a, pe::Vec3 b) { return a + b; }
		pe::Vec3 sub(pe::Vec3 a, pe::Vec3 b) { return a - b; }
		pe::Vec3 scale(pe::Vec3 v, float s) { return v * s; }
		float dot(pe::Vec3 a, pe::Vec3 b) { return glm::dot(a, b); }
		pe::Vec3 cross(pe::Vec3 a, pe::Vec3 b) { return glm::cross(a, b); }

		float signf(float v) { return v < 0.0f ? -1.0f : 1.0f; }

		pe::Vec3 groundNormal(const Ground& g, float x, float z) {
			const float e = 0.4f;
			float hL = g.heightAt(x - e, z), hR = g.heightAt(x + e, z);
			float hD = g.heightAt(x, z - e), hU = g.heightAt(x, z + e);
			return maths::unit(pe::Vec3{ (hL - hR) / (2 * e), 1.0f, (hD - hU) / (2 * e) });
		}
	}

	void Vehicle::init(PhysicsEngine& physics, const CarSpec& spec, pe::Vec3 pos, float yaw) {
		physics_ = &physics;
		PhysicsEngine::Body b;
		b.halfExtents = spec.halfExtents;
		b.position = pos;
		b.orientation = maths::spin({ 0, 1, 0 }, yaw);
		b.friction = 0.45f;
		b.restitution = 0.05f;
		b.kind = PhysicsEngine::KIND_VEHICLE;
		body_ = physics.addBody(b);
		// A new stage starts with a fresh car.
		clearDamage();
		dirt = 0.0f;
		lastImpact = 0.0f;
		impactCount = 0;
		mech = MechState{};
		shifterOff_ = pendingShifterOff = false;
		applySpec(spec);
		resetTo(pos, yaw);
	}

	void Vehicle::destroy() {
		if (physics_ && body_ >= 0) physics_->removeBody(body_);
		body_ = -1;
	}

	void Vehicle::applySpec(const CarSpec& spec) {
		spec_ = spec;
		if (!physics_ || body_ < 0) return;
		PhysicsEngine::Body* b = physics_->getBody(body_);
		b->halfExtents = spec.halfExtents;
		physics_->setBoxMass(body_, spec.mass);
		b->invInertiaLocal[1][1] /= std::max(0.1f, spec.yawInertiaScale);
		b->invInertiaLocal[2][2] /= std::max(0.1f, spec.rollInertiaScale);

		// Wheel 0 FL, 1 FR, 2 RL, 3 RR. Local +x is the car's LEFT side
		// (y up, z forward, right-handed).
		for (int i = 0; i < 4; ++i) {
			Wheel& w = wheels_[i];
			w.front = i < 2;
			w.left = (i % 2) == 0;
			w.mountLocal = { w.left ? spec.trackHalf : -spec.trackHalf, spec.mountY, w.front ? spec.frontAxleZ : spec.rearAxleZ };
		}
		gear_ = std::clamp(gear_, -1, (int)spec.gears.size());

		// Terrain contact points beyond the box corners: panel/edge middles and
		// the cabin roof (matches the rendered body styles), so the car lands
		// on its roof or side instead of sinking until a corner touches.
		static const float roofRise[] = { 0.52f, 0.40f, 0.55f, 0.50f, 0.46f, 0.54f, 0.48f, 0.48f, 0.58f };
		const float W = spec.halfExtents.x, H = spec.halfExtents.y, L = spec.halfExtents.z;
		const float roofY = H + roofRise[std::clamp(spec.style, 0, 8)];
		b->probes = {
			{ 0, -H, 0 }, { 0, -H, L * 0.5f }, { 0, -H, -L * 0.5f }, { W, -H, 0 }, { -W, -H, 0 },
			{ W, 0, 0 }, { -W, 0, 0 }, { W, 0, L * 0.5f }, { -W, 0, L * 0.5f }, { W, 0, -L * 0.5f }, { -W, 0, -L * 0.5f },
			{ 0, 0, L }, { 0, 0, -L }, { W * 0.5f, -H * 0.5f, L }, { -W * 0.5f, -H * 0.5f, L }, { W * 0.5f, -H * 0.5f, -L }, { -W * 0.5f, -H * 0.5f, -L },
			{ 0, H, L * 0.5f }, { 0, H, -L * 0.5f },
			{ W - 0.18f, roofY, -0.9f }, { -(W - 0.18f), roofY, -0.9f }, { W - 0.18f, roofY, -0.1f }, { -(W - 0.18f), roofY, -0.1f }, { 0, roofY, -0.5f },
			{ W - 0.1f, (H + roofY) * 0.5f, 0.3f }, { -(W - 0.1f), (H + roofY) * 0.5f, 0.3f },
			{ W - 0.1f, (H + roofY) * 0.5f, -1.2f }, { -(W - 0.1f), (H + roofY) * 0.5f, -1.2f },
		};
	}

	void Vehicle::resetTo(pe::Vec3 pos, float yaw, float speed) {
		if (!physics_ || body_ < 0) return;
		PhysicsEngine::Body* b = physics_->getBody(body_);
		b->position = pos;
		b->orientation = maths::spin({ 0, 1, 0 }, yaw);
		b->linearVelocity = rotateVec(b->orientation, { 0, 0, speed });
		b->angularVelocity = { 0, 0, 0 };
		for (Wheel& w : wheels_) { w.compression = w.prevCompression = 0.0f; w.spinRate = speed / spec_.wheelRadius; w.contact = false; }
		// With no lever, a manual box stays in the gear it was left in.
		if (!(shifterOff_ && transmission != 0)) gear_ = transmission == 0 ? 1 : 0;
		rpm_ = spec_.idleRpm;
		engineOmega_ = spec_.idleRpm * (2.0f * maths::kPi / 60.0f);
		engineRunning_ = true;
		clutchEngage_ = transmission == 2 ? 1.0f : 0.0f;
		clutchTorque_ = shaftTorque_ = shaftTwist_ = blipOmega_ = 0.0f;
		engagedRatio_ = gearRatioSigned();
		inputOmega_ = engagedRatio_ * speed / spec_.wheelRadius;
		shiftTimer_ = 0.0f;
		boost_ = 0.0f;
		steer_ = 0.0f;
		timeUpsideDown = 0.0f;
		prevVelocity_ = b->linearVelocity;
	}

	pe::Vec3 Vehicle::position() const { auto* b = physics_->getBody(body_); return b ? b->position : pe::Vec3{}; }
	pe::Quat Vehicle::rotation() const { auto* b = physics_->getBody(body_); return b ? b->orientation : pe::Quat(1.0f, 0.0f, 0.0f, 0.0f); }
	pe::Vec3 Vehicle::velocity() const { auto* b = physics_->getBody(body_); return b ? b->linearVelocity : pe::Vec3{}; }
	pe::Vec3 Vehicle::forward() const { return rotateVec(rotation(), { 0, 0, 1 }); }
	pe::Vec3 Vehicle::up() const { return rotateVec(rotation(), { 0, 1, 0 }); }
	pe::Vec3 Vehicle::right() const { return rotateVec(rotation(), { -1, 0, 0 }); }
	float Vehicle::speed() const { return dot(velocity(), forward()); }
	bool Vehicle::upsideDown() const { return up().y < 0.15f; }

	float Vehicle::wheelRpm() const {
		float sum = 0; int n = 0;
		for (int i = 0; i < 4; ++i) {
			const Wheel& w = wheels_[i];
			bool driven = spec_.drivetrain == Drivetrain::AWD || (spec_.drivetrain == Drivetrain::RWD ? !w.front : w.front);
			if (!driven) continue;
			sum += std::fabs(w.spinRate);
			++n;
		}
		return n ? sum / n : 0.0f;
	}

	float Vehicle::drivenSpin() const {
		float sum = 0; int n = 0;
		for (int i = 0; i < 4; ++i) {
			const Wheel& w = wheels_[i];
			bool driven = spec_.drivetrain == Drivetrain::AWD || (spec_.drivetrain == Drivetrain::RWD ? !w.front : w.front);
			if (!driven) continue;
			sum += w.spinRate;
			++n;
		}
		return n ? sum / n : 0.0f;
	}

	float Vehicle::gearRatioSigned() const {
		int nG = (int)spec_.gears.size();
		if (gear_ > 0) return spec_.gears[std::min(gear_, nG) - 1] * spec_.finalDrive;
		if (gear_ < 0) return -spec_.reverseRatio * spec_.finalDrive;
		return 0.0f;
	}

	void Vehicle::updateGearbox(float dt, const DriveInput& in, float fwdSpeed) {
		int nG = (int)spec_.gears.size();
		if (shiftTimer_ > 0.0f) shiftTimer_ -= dt;
		if (grindCooldown_ > 0.0f) grindCooldown_ -= dt;
		int before = gear_;

		if (shifterOff_ && transmission != 0) {
			// Nothing to change gear with.
		}
		else if (transmission == 2) {
			// H-pattern: the gear only goes in with the clutch pressed.
			if (in.hGear != -2 && in.hGear != gear_) {
				int want = std::clamp(in.hGear, -1, nG);
				if (want == 0) gear_ = 0;
				else if (clutchPedal_ > 0.7f || !engineRunning_) gear_ = want;
				else {
					// Clutchless (floating) shift: the gear slots in if the engine is
					// spinning at the speed the gearbox needs for it - rev-match it
					// with a blip (downshift) or let the revs fall (upshift).
					float Gw = want > 0 ? spec_.gears[want - 1] * spec_.finalDrive : -spec_.reverseRatio * spec_.finalDrive;
					float targetOmega = drivenSpin() * Gw;
					float diff = std::fabs(inputOmega_ - targetOmega);
					bool matched = targetOmega > 20.0f && diff < targetOmega * 0.08f + 12.0f;
					if (matched) gear_ = want;
					else {
						if (grindCooldown_ <= 0.0f) { pendingGrind = true; grindCooldown_ = 0.35f; ++tele_.grinds; }
						gear_ = 0;
					}
				}
			}
		}
		else if (transmission == 1) {
			if (in.shiftUp && gear_ < nG) ++gear_;
			if (in.shiftDown && gear_ > -1) --gear_;
		}
		else {
			if (gear_ >= 1) {
				if (engineEnabled && in.brake > 0.5f && in.throttle < 0.1f && fwdSpeed < 0.8f) {
					reverseHold_ += dt;
					if (reverseHold_ > 0.35f) { gear_ = -1; reverseHold_ = 0; }
				}
				else reverseHold_ = 0.0f;

				// Decide on gearbox input speed (what the wheels say), not engine
				// revs - those flare while the clutch slips at launch.
				float inputRpm = std::fabs(drivenSpin() * gearRatioSigned()) * kRadToRpm;
				if (shiftTimer_ <= 0.0f && gear_ >= 1 && clutchEngage_ > 0.9f) {
					bool slipping = false;
					for (const Wheel& w : wheels_) if (w.spinning) slipping = true;
					if (inputRpm > spec_.redline * 0.95f && gear_ < nG && throttle_ > 0.2f && !slipping) ++gear_;
					else if (gear_ > 1) {
						float down = (throttle_ > 0.3f ? 0.56f : 0.40f) * spec_.redline;
						float rpmBelow = inputRpm * spec_.gears[gear_ - 2] / spec_.gears[gear_ - 1];
						if (inputRpm < down && rpmBelow < spec_.redline * 0.9f) --gear_;
					}
				}
				// Coming to a stop in a high gear: drop straight back to first.
				if (gear_ > 1 && std::fabs(fwdSpeed) < 2.0f && shiftTimer_ <= 0.0f) gear_ = 1;
			}
			else if (gear_ == -1) {
				if (in.throttle > 0.5f && in.brake < 0.1f && fwdSpeed > -0.8f) {
					reverseHold_ += dt;
					if (reverseHold_ > 0.2f) { gear_ = 1; reverseHold_ = 0; }
				}
				else reverseHold_ = 0.0f;
			}
			else gear_ = 1;
		}

		if (!engineEnabled && gear_ < 1 && transmission == 0) gear_ = 1;
		// Automatic/sequential downshifts blip the throttle to match revs.
		if (transmission != 2 && gear_ > 0 && gear_ < before)
			blipOmega_ = std::min(std::fabs(drivenSpin() * gearRatioSigned()), spec_.redline / kRadToRpm);
		if (gear_ != before) {
			// Automatic/sequential: the auto-clutch is open for shiftTime.
			shiftTimer_ = transmission == 2 ? 0.0f : spec_.shiftTime;
			pendingShift = true;
			if (gear_ > before && boost_ > 0.5f) pendingBlowOff = true;
			// 1 in 1000: the lever comes away. Only in a forward gear, so the car can still finish.
			if (!shifterOff_ && gear_ > 0 && std::uniform_int_distribution<int>(1, 1000)(luck_) == 1)
				shifterOff_ = pendingShifterOff = true;
		}
	}

	void Vehicle::update(float dt, const DriveInput& in, const Ground& ground) {
		PhysicsEngine::Body* b = physics_->getBody(body_);
		if (!b) return;
		const pe::Quat q = b->orientation;
		const pe::Vec3 pos = b->position;
		const pe::Vec3 fwd = rotateVec(q, { 0, 0, 1 });
		const pe::Vec3 upV = rotateVec(q, { 0, 1, 0 });
		const float fwdSpeed = dot(b->linearVelocity, fwd);
		const float absSpeed = glm::length(b->linearVelocity);

		// --- Steering ---
		float lockScale = 1.0f;
		if (in.steerIsWheel) {
			// Real wheel: the front wheels follow it directly with a constant
			// ratio (full lock at full rotation) - no smoothing, no speed assist.
			steer_ = in.steer;
		}
		else {
			float maxStep = spec_.steerRate * dt;
			steer_ += std::clamp(in.steer - steer_, -maxStep, maxStep);
			lockScale = 1.0f + (spec_.steerSpeedReduction - 1.0f) * std::clamp(std::fabs(fwdSpeed) / 35.0f, 0.0f, 1.0f);
		}
		steerAngle_ = steer_ * spec_.maxSteerDeg * maths::kDegToRad * lockScale + steerBent * 0.05f + mech.steerPull
			+ mech.steerWobble * std::sin(tele_.distance * 1.7f) * std::min(1.0f, absSpeed / 15.0f);

		// --- Gearbox & pedals ---
		clutchPedal_ = in.clutch;
		updateGearbox(dt, in, fwdSpeed);
		// The automatic box uses the brake pedal as "throttle" in reverse.
		bool swapPedals = transmission == 0 && gear_ < 0;
		float driveThrottle = swapPedals ? in.brake : in.throttle;
		float brakePedal = swapPedals ? in.throttle : in.brake;
		handbrake_ = in.handbrake;
		brakeInput_ = brakePedal;

		// Backfire / anti-lag crackle when lifting off at high revs.
		if (prevThrottle_ > 0.7f && driveThrottle < 0.15f && rpm_ > spec_.redline * 0.55f) {
			pendingBackfires += 2 + (int)(rpm_ / spec_.redline * 3.0f);
			if (spec_.turbo && boost_ > 0.4f) pendingBlowOff = true;
		}
		prevThrottle_ = driveThrottle;
		throttle_ = driveThrottle;

		// --- Engine, clutch, gearbox (torque based) ---
		// The throttle only makes engine torque. Torque reaches the wheels
		// through the clutch, which slips when asked for more than it can
		// carry; whatever the tyres can't put down spins the engine up.
		const float G = gearRatioSigned();
		const float Ie = std::max(0.05f, spec_.engineInertia);
		const float maxT = spec_.maxTorque();
		const float idleW = spec_.idleRpm / kRadToRpm;
		float omegaD = drivenSpin() * G;                 // gearbox input speed
		bool shifting = shiftTimer_ > 0.0f;

		// Clutch engagement: driver's pedal in H-pattern, automatic otherwise.
		if (!engineEnabled) clutchEngage_ = 0.0f;
		else if (transmission == 2) clutchEngage_ = 1.0f - std::clamp(clutchPedal_, 0.0f, 1.0f);
		else {
			float target = 1.0f;
			if (gear_ == 0 || shifting || !engineRunning_) target = 0.0f;
			else if (std::fabs(omegaD) < idleW * 1.15f) {
				// Launch / crawl: bite as the revs come up, keep a little creep.
				float launchRpm = spec_.idleRpm + 500.0f + driveThrottle * 1900.0f;
				float bite = std::clamp((rpm_ - spec_.idleRpm * 1.02f) / std::max(100.0f, launchRpm - spec_.idleRpm * 1.02f), 0.0f, 1.0f);
				target = driveThrottle > 0.05f ? bite : std::min(bite, 0.3f);
			}
			if (rpm_ < spec_.idleRpm * 0.9f) target = std::min(target, 0.15f); // anti-stall
			clutchEngage_ += (target - clutchEngage_) * std::min(1.0f, dt * (target > clutchEngage_ ? 6.0f : 25.0f));
		}

		// Engine torque.
		if (rpm_ >= spec_.redline) limiter_ = true;
		else if (rpm_ < spec_.redline * 0.96f) limiter_ = false;
		float boostTarget = spec_.turbo ? std::clamp((rpm_ - 2600.0f) / 2400.0f, 0.0f, 1.0f) * driveThrottle : 0.0f;
		boost_ += (boostTarget - boost_) * std::min(1.0f, dt * (boostTarget > boost_ ? 1.6f : 4.0f));
		float Te = 0.0f;
		if (engineRunning_) {
			if (!limiter_) {
				Te = spec_.torqueAt(rpm_) * driveThrottle;
				if (spec_.turbo) Te *= 0.62f + 0.38f * boost_;
				Te *= 1.0f - 0.45f * engineDamage;
				// A badly hurt engine stumbles.
				if (engineDamage > 0.6f && rand01() < (engineDamage - 0.6f) * 0.06f) Te *= 0.2f;
				Te *= mech.powerMul;
				// Misfires: a worn ignition stumbles now and then, one cylinder
				// or (starved of fuel) the whole engine.
				misfireTimer_ -= dt;
				if (misfireTimer_ <= 0.0f) {
					misfireTimer_ = 0.05f;
					missing_ = 0;
					for (int i = 0; i < mech.cylinders; ++i)
						if (mech.cylMisfire[i] > 0.0f && rand01() < mech.cylMisfire[i]) {
							missing_ |= (uint8_t)(1 << i);
							if (rand01() < 0.08f) ++pendingBackfires;
						}
					if (mech.misfire > 0.0f && rand01() < mech.misfire) { missing_ = 0xff; pendingBackfires += rand01() < 0.3f ? 1 : 0; }
				}
				if (mech.cylinders > 0) {
					float work = 0.0f;
					for (int i = 0; i < mech.cylinders; ++i) if (!(missing_ & (1 << i))) work += mech.cylPower[i];
					Te *= work / mech.cylinders;
				}
				else if (missing_) Te *= 0.1f;
			}
			// Idle governor.
			if (rpm_ < spec_.idleRpm * 1.02f && driveThrottle < 0.3f && missing_ != 0xff)
				Te += maxT * 0.35f * std::clamp((spec_.idleRpm - rpm_) / 250.0f + 0.1f, 0.0f, 1.0f);
		}
		float Tf = engineOmega_ > 0.0f ? spec_.engineBraking * maxT * (rpm_ / spec_.redline) + 0.03f * maxT : 0.0f;
		float Tnet = Te - Tf;
		if (shifting && transmission != 2 && engineRunning_ && blipOmega_ > engineOmega_)
			Tnet = std::max(Tnet, std::min(maxT, spec_.engineInertia * (blipOmega_ - engineOmega_) / dt));
		if (!shifting) blipOmega_ = 0.0f;

		// Going into a gear drags the input shaft to the wheels' speed, and the
		// wheels feel the difference.
		if (G != engagedRatio_) {
			shaftTwist_ = shaftTorque_ = 0.0f;
			if (G != 0.0f && !mech.noDrive) {
				const float Ig = spec_.gearboxInertia;
				const float kick = Ig * (inputOmega_ - drivenSpin() * G) * G / (Ig * G * G + kWheelInertia * (spec_.drivetrain == Drivetrain::AWD ? 4.0f : 2.0f));
				for (Wheel& w : wheels_)
					if (spec_.drivetrain == Drivetrain::AWD || (spec_.drivetrain == Drivetrain::RWD ? !w.front : w.front)) w.spinRate += kick;
				inputOmega_ = (drivenSpin()) * G;
			}
			engagedRatio_ = G;
		}

		// The clutch, gearbox, differentials and wheels are solved together.
		float Tcap = maxT * spec_.clutchTorqueScale * clutchEngage_ * mech.clutchMul;
		if (mech.noDrive) Tcap = 0.0f;
		computeWheelForces(dt, in, ground, Tnet, Tcap, G, brakePedal);
		// The limiter only cuts fuel: a bad downshift can still drive it far past the redline.
		engineOmega_ = std::clamp(engineOmega_, 0.0f, spec_.redline * 1.5f / kRadToRpm);
		rpm_ = engineOmega_ * kRadToRpm;

		// Stalling (only possible with the driver working the clutch).
		if (engineRunning_ && rpm_ < spec_.stallRpm) {
			if (transmission == 2 && G != 0.0f && clutchEngage_ > 0.3f) { engineRunning_ = false; pendingStall = true; }
			else if (rpm_ < spec_.stallRpm * 0.6f && transmission != 2 && engineEnabled) engineOmega_ = idleW; // auto modes recover
		}
		if (engineRunning_ && mech.engineKill) { engineRunning_ = false; pendingStall = true; }
		if (!engineRunning_ && in.ignition && !mech.noIgnition && !mech.engineKill && (gear_ == 0 || clutchPedal_ > 0.7f)) {
			engineRunning_ = true;
			engineOmega_ = idleW;
		}

		// --- Aero & damping ---
		pe::Vec3 v = b->linearVelocity;
		pe::Vec3 drag = scale(v, -spec_.dragCoeff * absSpeed);
		pe::Vec3 down = scale(upV, -spec_.downforce * fwdSpeed * fwdSpeed);
		physics_->applyImpulseAtPoint(body_, scale(add(drag, down), dt), pos);

		int grounded = 0;
		for (const Wheel& w : wheels_) if (w.contact) ++grounded;
		tele_.wheelsOnGround = grounded;
		float angDamp = grounded == 0 ? 0.5f : 0.12f;
		b->angularVelocity = scale(b->angularVelocity, 1.0f - std::min(1.0f, angDamp * dt));

		if (arcade) arcadeAssists(dt, driveThrottle);

		// Gentle self-righting when tipped on its side at low speed - keeps
		// the car from getting beached on a door after a slow-speed roll.
		if (antiFlip && grounded <= 1 && upV.y < 0.55f && absSpeed < 6.0f) {
			pe::Vec3 axis = cross(upV, { 0, 1, 0 });
			b->angularVelocity = add(b->angularVelocity, scale(axis, 2.2f * dt));
		}

		timeUpsideDown = (upV.y < 0.15f && absSpeed < 3.0f) ? timeUpsideDown + dt : 0.0f;
		tele_.distance += absSpeed * dt;
		if (limiter_) tele_.limiterTime += dt;
		// A worn gearbox jumps out of gear under load.
		if (gear_ > 0 && !(shifterOff_ && transmission != 0) && mech.popOutChance > 0.0f && driveThrottle > 0.5f && rand01() < mech.popOutChance * dt) { gear_ = 0; pendingGrind = true; }
		prevVelocity_ = b->linearVelocity;
	}

	// Arcade mode's helping hand, on top of the normal physics.
	void Vehicle::arcadeAssists(float dt, float throttle) {
		PhysicsEngine::Body* b = physics_->getBody(body_);
		const pe::Vec3 fwd = forward(), upV = up();
		const float along = dot(b->linearVelocity, fwd), across = dot(b->linearVelocity, right());
		const int grounded = tele_.wheelsOnGround;

		// Nitro pushes until the car is as fast as its top gear can turn the wheels.
		if (nitro && grounded > 0 && upV.y > 0.4f) {
			const float geared = spec_.redline / kRadToRpm / (spec_.gears.back() * spec_.finalDrive) * spec_.wheelRadius;
			const float room = std::clamp((std::min(72.0f, geared * 0.97f) - along) / 8.0f, 0.0f, 1.0f);
			physics_->applyImpulseAtPoint(body_, scale(fwd, spec_.mass * 8.5f * room * dt), b->position);
		}

		if (grounded == 0) {
			// In the air: come down wheels first, without tumbling.
			b->angularVelocity = add(scale(b->angularVelocity, 1.0f - std::min(1.0f, 2.2f * dt)), scale(cross(upV, { 0, 1, 0 }), 5.0f * dt));
		}
		else if (grounded >= 2 && along > 3.0f) {
			const float angle = std::atan2(std::fabs(across), along);
			// Past about 35 degrees the slide is turning into a spin: slow the turn
			// that makes it worse, never the one that catches it.
			const float yawRate = dot(b->angularVelocity, upV);
			const bool worse = yawRate * across > 0.0f;   // + yaw is to the left, + across is a slide to the right
			if (angle > 0.6f && worse) b->angularVelocity = sub(b->angularVelocity, scale(upV, yawRate * std::min(1.0f, (angle - 0.6f) * 14.0f * dt)));
			// Keep some of the speed a slide would scrub off.
			if (angle > 0.2f && throttle > 0.3f)
				physics_->applyImpulseAtPoint(body_, scale(maths::unit(b->linearVelocity), spec_.mass * 2.2f * std::min(1.0f, angle * 1.6f) * throttle * dt), b->position);
		}
	}

	void Vehicle::computeWheelForces(float dt, const DriveInput& in, const Ground& ground, float engineTorque, float clutchCap, float G, float brakePedal) {
		PhysicsEngine::Body* b = physics_->getBody(body_);
		const pe::Quat q = b->orientation;
		const pe::Vec3 pos = b->position;
		const pe::Vec3 upV = rotateVec(q, { 0, 1, 0 });
		const pe::Vec3 dir = scale(upV, -1.0f);
		const float L = spec_.restLength + spec_.wheelRadius;

		// Pass 1: raycasts & compression.
		float springForce[4]{};
		for (int i = 0; i < 4; ++i) {
			Wheel& w = wheels_[i];
			w.prevCompression = w.compression;
			pe::Vec3 mount = add(pos, rotateVec(q, w.mountLocal));
			w.contact = false;
			if (dir.y < -0.3f && !(mech.wheelOff & (1 << i))) {
				float t = (mount.y - ground.heightAt(mount.x, mount.z)) / -dir.y;
				for (int it = 0; it < 3; ++it) {
					pe::Vec3 p = add(mount, scale(dir, t));
					t = (mount.y - ground.heightAt(p.x, p.z)) / -dir.y;
				}
				if (t < L && t > -0.6f) {
					w.contact = true;
					w.compression = L - t;
					w.contactPoint = add(mount, scale(dir, t));
					w.contactNormal = groundNormal(ground, w.contactPoint.x, w.contactPoint.z);
					w.surface = ground.surfaceAt(w.contactPoint.x, w.contactPoint.z);
				}
			}
			if (!w.contact) {
				w.compression = 0.0f;
				w.contactPoint = add(mount, scale(dir, L));
			}
			float k = w.front ? spec_.springFront : spec_.springRear;
			float c = w.front ? spec_.damperFront : spec_.damperRear;
			k *= (1.0f - 0.25f * suspensionDamage) * (1.0f - 0.2f * wheelDamage[i]) * mech.springMul[i];
			c *= (1.0f - 0.5f * wheelDamage[i]) * mech.damperMul[i];
			if (w.contact) {
				float comp = std::min(w.compression, spec_.maxTravel);
				float compVel = (w.compression - w.prevCompression) / dt;
				float f = k * comp + c * compVel;
				if (w.compression > spec_.maxTravel) f += k * 10.0f * (w.compression - spec_.maxTravel); // bump stop
				springForce[i] = std::max(0.0f, f);
				tele_.suspensionWork[i] += std::fabs(c * compVel * compVel) * dt;
			}
		}

		// Anti-roll bars.
		for (int axle = 0; axle < 2; ++axle) {
			int l = axle * 2, r = axle * 2 + 1;
			float arb = (axle == 0 ? spec_.antiRollFront : spec_.antiRollRear) * (wheels_[l].compression - wheels_[r].compression);
			if (wheels_[l].contact) springForce[l] = std::max(0.0f, springForce[l] + arb);
			if (wheels_[r].contact) springForce[r] = std::max(0.0f, springForce[r] - arb);
		}

		// Pass 2: what each contact patch can do, and what's braking each wheel.
		struct Patch {
			pe::Vec3 fwdG{}, sideG{};
			float vLong = 0, vLat = 0, maxF = 0, massShare = 0, brake = 0;
			float peak = kPeakSlipRatio, slide = 0.8f, latPeak = 0.15f, latSlide = 0.8f;
			float share = 0;              // of the gearbox torque
			float force = 0;              // longitudinal, averaged over the steps
			bool held = false;            // parked on its brake
		} patch[4];

		const bool fwdDrive = spec_.drivetrain == Drivetrain::FWD, awd = spec_.drivetrain == Drivetrain::AWD;
		const float R = spec_.wheelRadius;
		for (int i = 0; i < 4; ++i) {
			Wheel& w = wheels_[i];
			Patch& c = patch[i];
			w.longForce = w.latForce = 0.0f;
			w.spinning = w.locked = false;
			w.slipRatio = 0.0f;
			if (awd) c.share = (w.front ? spec_.frontTorqueShare : 1.0f - spec_.frontTorqueShare) * 0.5f;
			else c.share = (w.front == fwdDrive) ? 0.5f : 0.0f;
			c.brake = brakePedal * spec_.brakeForce * (w.front ? spec_.brakeBias : 1.0f - spec_.brakeBias) * 0.5f * mech.brakeMul[i];
			if (!w.contact) { w.load = 0.0f; w.slipAngle = 0.0f; continue; }

			float Fs = springForce[i];
			physics_->applyImpulseAtPoint(body_, scale(upV, Fs * dt), w.contactPoint);
			pe::Vec3 n = w.contactNormal;
			float Fz = Fs * std::max(0.2f, dot(upV, n));
			w.load = Fz;

			// Wheel heading, projected onto the ground plane.
			float a = w.front ? -steerAngle_ : 0.0f; // +steer = right = toward -x
			pe::Vec3 headLocal = { std::sin(a), 0.0f, std::cos(a) };
			pe::Vec3 head = rotateVec(q, headLocal);
			c.fwdG = maths::unit(sub(head, scale(n, dot(head, n))));
			c.sideG = cross(n, c.fwdG); // points to the car's left

			pe::Vec3 r = sub(w.contactPoint, pos);
			pe::Vec3 vPoint = add(b->linearVelocity, cross(b->angularVelocity, r));
			c.vLong = dot(vPoint, c.fwdG);
			c.vLat = dot(vPoint, c.sideG);
			tele_.brakeWork[i] += c.brake * std::fabs(c.vLong) * dt;

			const SurfaceProps& sp = surfaceProps(w.surface);
			float mu = sp.friction * spec_.grip * ground.gripMultiplier(w.surface) * (w.front ? 1.0f : spec_.rearGripBias) * mech.gripMul[i] * (1.0f - 0.18f * wheelDamage[i]);
			c.maxF = mu * Fz;
			c.massShare = Fz / kG;
			c.peak = kPeakSlipRatio * sp.slipScale;
			c.latPeak = spec_.peakSlipAngle * sp.slipScale;
			c.latSlide = std::min(1.0f, spec_.slideGrip * sp.slideGrip);
			c.slide = c.latSlide;
		}

		// The handbrake holds the rears, and lets go of the rear drive.
		if (handbrake_ && !fwdDrive) {
			patch[2].share = patch[3].share = 0.0f;
			if (awd) patch[0].share = patch[1].share = 0.5f;
			else clutchCap = 0.0f;
		}

		// Pass 3: engine, clutch, differentials and wheels, in small steps.
		const float h = dt / kDriveSteps;
		const float Ie = std::max(0.05f, spec_.engineInertia);
		const float eff = spec_.drivetrainEfficiency;
		for (int step = 0; step < kDriveSteps; ++step) {
			float torque[4], inertia[4], brake[4];

			for (int i = 0; i < 4; ++i) {
				Wheel& w = wheels_[i];
				Patch& c = patch[i];
				torque[i] = 0.0f;
				inertia[i] = kWheelInertia;
				brake[i] = c.brake * R;
				const bool hb = handbrake_ && !w.front;
				if (hb) brake[i] += spec_.handbrakeForce * 0.5f * R;
				if (!w.contact) continue;

				const float vRef = std::max(std::fabs(c.vLong), kSlipRefSpeed);
				const float kappa = (w.spinRate * R - c.vLong) / vRef;
				const float x = std::fabs(kappa) / c.peak;
				const float slide = kappa * c.vLong >= 0.0f ? kSpinGrip : c.slide;
				const float F = signf(kappa) * c.maxF * tyreCurve(x, slide);
				// Solved implicitly on the rising part of the curve, so it can't ring.
				if (x < 1.0f) inertia[i] += h * R * R * c.maxF * std::cos(x * maths::kPi * 0.5f) * maths::kPi * 0.5f / (c.peak * vRef);
				torque[i] = -F * R;
				c.force += F / kDriveSteps;

				// ABS lets the brake off a wheel that's about to lock.
				if (absEnabled && !hb && std::fabs(c.vLong) > 2.0f && kappa * signf(c.vLong) < -c.peak * 1.2f) brake[i] = 0.0f;
			}

			// The driveshafts wind up between the gearbox and the differentials.
			float driven = 0.0f, shares = 0.0f;
			for (int i = 0; i < 4; ++i) { driven += patch[i].share * wheels_[i].spinRate; shares += patch[i].share; }
			const bool connected = G != 0.0f && shares > 0.0f && !mech.noDrive;
			if (connected) {
				const float rate = inputOmega_ / G - driven;
				shaftTwist_ += rate * h;
				shaftTorque_ = spec_.shaftStiffness * shaftTwist_ + spec_.shaftDamping * rate;
			}
			else shaftTwist_ = shaftTorque_ = 0.0f;

			// Limited-slip differentials across each driven axle, and the centre.
			const float input = std::fabs(shaftTorque_) * eff;
			auto lsd = [&](const Diff& d, float speedDiff, float through) {
				const float cap = d.preload + d.ramp * through;
				return std::clamp(speedDiff * kDiffStiffness, -cap, cap);
			};
			for (int l = 0; l < 4; l += 2) {
				const float share = patch[l].share + patch[l + 1].share;
				if (share <= 0.0f) continue;
				const float T = lsd(l == 0 ? spec_.diffFront : spec_.diffRear, wheels_[l].spinRate - wheels_[l + 1].spinRate, input * share);
				torque[l] -= T;
				torque[l + 1] += T;
			}
			if (awd && patch[2].share > 0.0f) {
				const float T = lsd(spec_.diffCentre, (wheels_[0].spinRate + wheels_[1].spinRate - wheels_[2].spinRate - wheels_[3].spinRate) * 0.5f, input) * 0.5f;
				torque[0] -= T; torque[1] -= T;
				torque[2] += T; torque[3] += T;
			}

			// Clutch: the torque that would bring engine and input shaft to the same
			// speed by the end of this step, up to what the clutch can hold.
			const float Ig = std::max(0.005f, spec_.gearboxInertia);
			const float back = connected ? shaftTorque_ / G : 0.0f;   // the driveline, at the input shaft
			const float drag = connected ? 0.0f : inputOmega_ * 0.01f; // gearbox oil
			clutchTorque_ = 0.0f;
			if (clutchCap > 0.0f) {
				const float slip = engineOmega_ - inputOmega_;
				const float want = (slip + h * (engineTorque / Ie + (back + drag) / Ig)) / (h * (1.0f / Ie + 1.0f / Ig));
				clutchTorque_ = std::clamp(want, -clutchCap, clutchCap);
				tele_.clutchWork += std::fabs(clutchTorque_ * slip) * h;
			}
			engineOmega_ = std::max(0.0f, engineOmega_ + (engineTorque - clutchTorque_) / Ie * h);
			inputOmega_ += (clutchTorque_ - back - drag) / Ig * h;

			for (int i = 0; i < 4; ++i) {
				Wheel& w = wheels_[i];
				Patch& c = patch[i];
				const float drive = shaftTorque_ * eff * c.share;
				float stopping = brake[i];
				// Traction control brakes away what a spinning tyre can't use.
				if (tcsEnabled && w.contact && drive * (w.spinRate * R - c.vLong) > 0.0f) {
					const float lat = std::min(1.0f, std::fabs(w.slipAngle) / c.latPeak);
					const float cap = c.maxF * std::clamp(0.97f - 0.45f * lat, 0.45f, 0.97f) * R;
					const float kappa = std::fabs(w.spinRate * R - c.vLong) / std::max(std::fabs(c.vLong), kSlipRefSpeed);
					if (kappa > c.peak * 0.8f) stopping += std::max(0.0f, std::fabs(drive) - cap);
				}
				// Parked: the brake beats both the engine and the road.
				c.held = w.contact && stopping > std::fabs(drive) && std::fabs(c.vLong) < 0.4f && std::fabs(w.spinRate * R) < 0.5f;
				float omega = w.spinRate + h * (torque[i] + drive) / inertia[i];
				const float bite = h * stopping / inertia[i];
				omega = std::fabs(omega) <= bite ? 0.0f : omega - signf(omega) * bite;
				if (c.held || (handbrake_ && !w.front)) omega = 0.0f;
				if (!w.contact) omega *= 1.0f - std::min(1.0f, 0.25f * h);
				w.spinRate = omega;
			}
		}
		tele_.driveForce = shaftTorque_ * eff / R;

		// Pass 4: put the tyre forces on the car.
		float frontSlip = 0, rearSlip = 0;
		for (int i = 0; i < 4; ++i) {
			Wheel& w = wheels_[i];
			Patch& c = patch[i];
			if (!w.contact) continue;
			const float vLong = c.vLong, vLat = c.vLat, maxF = c.maxF;
			const bool hb = handbrake_ && !w.front;

			// --- Longitudinal ---
			float Fx = c.force;
			if (c.held) {
				const float hold = std::min(maxF, c.brake + (hb ? spec_.handbrakeForce * 0.5f : 0.0f));
				Fx = std::clamp(-vLong * c.massShare / dt, -hold, hold);
			}
			else if (std::fabs(vLong) < kSlipRefSpeed) {
				// Don't push the car past the speed of its own wheel (standstill jitter).
				const float limit = std::fabs(w.spinRate * R - vLong) * std::min(c.massShare, spec_.mass * 0.25f) / dt;
				Fx = std::clamp(Fx, -limit, limit);
			}

			const float kappa = (w.spinRate * R - vLong) / std::max(std::fabs(vLong), kSlipRefSpeed);
			w.spinning = !c.held && kappa * signf(vLong) > c.peak * 2.0f;
			w.locked = !c.held && std::fabs(vLong) > 1.0f && std::fabs(w.spinRate * R) < std::fabs(vLong) * 0.2f;

			float latCap = 1.0f;
			if (w.spinning) latCap = 0.55f;
			if (w.locked) latCap = 0.35f;
			if (hb) latCap = std::min(latCap, 0.42f);

			// --- Lateral ---
			float slipAngle = std::atan2(vLat, std::max(std::fabs(vLong), 3.0f));
			w.slipAngle = slipAngle;
			float x = std::fabs(slipAngle) / c.latPeak;
			float usage = std::min(1.0f, std::fabs(Fx) / std::max(1.0f, maxF));
			latCap = std::min(latCap, std::sqrt(std::max(0.08f, 1.0f - usage * usage)));
			float Fy = -signf(slipAngle) * tyreCurve(x, c.latSlide) * maxF * latCap;
			// Don't push past zero lateral velocity in one tick (standstill jitter).
			float stopLimit = std::fabs(vLat) * c.massShare / dt;
			Fy = std::clamp(Fy, -stopLimit, stopLimit);

			w.longForce = Fx;
			w.latForce = Fy;

			const SurfaceProps& sp = surfaceProps(w.surface);
			const float roll = -vLong * spec_.rollingResistance * sp.rolling * 0.25f;
			float above = dot(sub(pos, w.contactPoint), upV) * spec_.tireForceHeight;
			pe::Vec3 applyAt = add(w.contactPoint, scale(upV, above));
			physics_->applyImpulseAtPoint(body_, scale(add(scale(c.fwdG, Fx + roll), scale(c.sideG, Fy)), dt), applyAt);

			// Visual/audio slip measure.
			float s = std::max(0.0f, x - 0.7f) * 0.7f;
			if (w.spinning) s += 0.8f;
			if (w.locked) s += 0.8f;
			w.slipRatio = std::clamp(s, 0.0f, 1.0f);
			tele_.tyreWork[i] += (std::fabs(Fy) * std::fabs(vLat) + (w.spinning || w.locked ? std::fabs(Fx) * std::fabs(w.spinRate * R - vLong) * 0.3f : 0.0f)) * dt;
			if (w.front) frontSlip = std::max(frontSlip, x); else rearSlip = std::max(rearSlip, x);
		}
		tele_.frontSlip = frontSlip;
		tele_.rearSlip = rearSlip;
	}

	void Vehicle::clearDamage() {
		engineDamage = steeringDamage = suspensionDamage = steerBent = 0.0f;
		for (float& d : wheelDamage) d = 0.0f;
		dents = {};
		lightsBroken = 0;
	}

	// `local`: the velocity change of the hit, in car space.
	void Vehicle::applyImpact(pe::Vec3 local, float dSpinY) {
		lastImpactAt = impactPoint(local, dSpinY, spec_.halfExtents);
		if (damageLevel <= 0) return;
		// Only hits into the car's front/back/sides bend the bodywork - landings and
		// bottoming out are mostly vertical.
		const float hit = std::hypot(local.x, local.z);
		const bool sideways = hit > 4.0f && hit > std::fabs(local.y) * 0.6f;
		// Coming down on the roof.
		if (local.y < -4.0f && up().y < 0.3f) dents.add(dent::Roof, std::min(0.6f, (-local.y - 4.0f) / 10.0f));
		if (sideways) {
			dents.hit(lastImpactAt, std::min(1.0f, (hit - 3.5f) / 11.0f), spec_.halfExtents);
			if (dents.at(dent::FrontLeft) > 0.35f) lightsBroken |= 1;
			if (dents.at(dent::FrontRight) > 0.35f) lightsBroken |= 2;
			if (dents.front() > 0.75f) lightsBroken |= 4;
		}
		if (arcade || damageLevel < 2) return;

		if (sideways && hit > 5.0f) {
			const float severity = (hit - 5.0f) * 0.03f;
			const float nose = std::clamp(lastImpactAt.z / spec_.halfExtents.z, 0.0f, 1.0f);
			engineDamage = std::min(1.0f, engineDamage + severity * nose * nose);
			// The corner nearest the blow gets bent; a front one takes the steering with it.
			int near = 0;
			float best = 1e9f;
			for (int i = 0; i < 4; ++i) {
				const float d = std::hypot(wheels_[i].mountLocal.x - lastImpactAt.x, wheels_[i].mountLocal.z - lastImpactAt.z);
				if (d < best) { best = d; near = i; }
			}
			wheelDamage[near] = std::min(1.0f, wheelDamage[near] + severity);
			if (wheels_[near].front && std::fabs(lastImpactAt.x) > spec_.halfExtents.x * 0.4f) {
				steeringDamage = std::min(1.0f, steeringDamage + severity * 0.6f);
				steerBent = std::clamp(steerBent + (wheels_[near].left ? -severity : severity), -1.0f, 1.0f);
			}
		}
		// Only really heavy landings hurt the suspension.
		if (std::fabs(local.y) > 9.0f) suspensionDamage = std::min(1.0f, suspensionDamage + (std::fabs(local.y) - 9.0f) * 0.01f);
	}

	void Vehicle::postStep(float dt) {
		PhysicsEngine::Body* b = physics_->getBody(body_);
		if (!b) return;
		const pe::Quat q = b->orientation;
		pe::Vec3 v = b->linearVelocity;

		// --- Impacts: velocity change the contact solver applied this tick ---
		pe::Vec3 dv = sub(v, prevVelocity_);
		dv.y += 9.81f * dt; // remove gravity
		float impact = glm::length(dv);
		if (impact > 2.8f) {
			lastImpact = impact;  // sound / particles
			lastImpactLocal = glm::inverse(q) * dv;
			++impactCount;
			applyImpact(lastImpactLocal, (glm::inverse(q) * b->angularVelocity).y - prevSpinY_);
		}
		prevSpinY_ = (glm::inverse(q) * b->angularVelocity).y;
		pe::Vec3 accel = scale(sub(v, prevVelocity_), 1.0f / dt);
		pe::Vec3 rightV = rotateVec(q, { -1, 0, 0 });
		pe::Vec3 fwdV = rotateVec(q, { 0, 0, 1 });
		tele_.lateralG += (dot(accel, rightV) / 9.81f - tele_.lateralG) * 0.1f;
		tele_.longG += (dot(accel, fwdV) / 9.81f - tele_.longG) * 0.1f;

		// --- Dirt builds up on loose surfaces ---
		float spd = glm::length(v);
		int loose = 0;
		for (const Wheel& w : wheels_) if (w.contact && surfaceProps(w.surface).loose) ++loose;
		dirt = std::min(1.0f, dirt + dt * spd * 0.00045f * loose * 0.25f);

		// --- Visual state ---
		CarVisual& vis = visual_;
		vis.position = b->position;
		vis.rotation = q;
		vis.velocity = v;
		vis.steerAngle = steerAngle_;
		vis.steerInput = steer_;
		vis.wheelContact = 0;
		const float L = spec_.restLength + spec_.wheelRadius;
		for (int i = 0; i < 4; ++i) {
			const Wheel& w = wheels_[i];
			float t = w.contact ? (L - w.compression) : L;
			vis.wheelOffset[i] = std::clamp(t - spec_.wheelRadius, spec_.restLength - spec_.maxTravel, spec_.restLength);
			vis.wheelSpinRate[i] = w.spinRate;
			vis.wheelSlip[i] = w.slipRatio;
			vis.wheelSurface[i] = (uint8_t)w.surface;
			if (w.contact) vis.wheelContact |= (1 << i);
		}
		vis.rpm = rpm_;
		vis.gear = gear_;
		vis.throttle = throttle_;
		vis.brake = brakeInput_;
		vis.handbrake = handbrake_;
		vis.boost = boost_;
		vis.speed = dot(v, fwdV);
		vis.dirt = dirt;
		vis.damage = std::clamp((engineDamage + steeringDamage + suspensionDamage) / 3.0f, 0.0f, 1.0f);
		vis.lightsBroken = lightsBroken;
		vis.wheelMissing = mech.wheelOff;
		vis.shifterOff = shifterOff_;
		vis.dents = dents;
	}
}
