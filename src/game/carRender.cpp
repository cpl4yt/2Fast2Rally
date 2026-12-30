#include "game/carRender.h"
#include "core/app.h"
#include "game/world.h"
#include "game/meshBuilder.h"
#include "core/ui.h"
#include "core/settings.h"
#include "core/log.h"
#include <pe/render/modelFile.h>
#include <cmath>
#include <algorithm>
#include <functional>
#include <string>
#include <fstream>
#include <nlohmann/json.hpp>

namespace rally {
	namespace {
		// Steering wheel tilt about x: the top leans away from the driver.
		constexpr float kWheelTilt = 0.38f;

		struct Section { float z, halfW, yBot, yTop, topInset; };

		// Cross-section polygon (x left-positive), 8 points.
		void sectionPoints(const Section& s, pe::Vec3 out[8]) {
			float w = s.halfW, b = s.yBot, t = s.yTop, in = s.topInset;
			float c = std::min(0.07f, (t - b) * 0.25f);
			out[0] = { w - 0.05f, b, s.z };
			out[1] = { w, b + c, s.z };
			out[2] = { w, t - c, s.z };
			out[3] = { w - in, t, s.z };
			out[4] = { -w + in, t, s.z };
			out[5] = { -w, t - c, s.z };
			out[6] = { -w, b + c, s.z };
			out[7] = { -w + 0.05f, b, s.z };
		}

		// Emits a quad facing away from `center`.
		void outwardQuad(MeshBuilder& mb, pe::Vec3 a, pe::Vec3 b, pe::Vec3 c, pe::Vec3 d, pe::Vec3 center, pe::Color col) {
			pe::Vec3 n = glm::cross((b - a), c - a);
			pe::Vec3 mid = ((a + b) + c + d) * 0.25f;
			if (glm::dot(n, mid - center) < 0) mb.quad(a, d, c, b, col);
			else mb.quad(a, b, c, d, col);
		}

		using FaceFn = std::function<void(int band, int face, pe::Color& col, bool& glass)>;

		void loft(MeshBuilder& solid, MeshBuilder* glass, const std::vector<Section>& secs, FaceFn fn) {
			float cy = 0;
			for (auto& s : secs) cy += (s.yBot + s.yTop) * 0.5f;
			cy /= secs.size();
			for (size_t i = 0; i + 1 < secs.size(); ++i) {
				pe::Vec3 A[8], B[8];
				sectionPoints(secs[i], A);
				sectionPoints(secs[i + 1], B);
				pe::Vec3 center = { 0, cy, (secs[i].z + secs[i + 1].z) * 0.5f };
				for (int j = 0; j < 8; ++j) {
					int k = (j + 1) % 8;
					pe::Color col = pe::Color{}; bool isGlass = false;
					fn((int)i, j, col, isGlass);
					if (col.a == 0) continue; // face dropped
					MeshBuilder& target = (isGlass && glass) ? *glass : solid;
					outwardQuad(target, A[j], A[k], B[k], B[j], center, col);
				}
			}
			// End caps.
			for (int end = 0; end < 2; ++end) {
				const Section& s = end == 0 ? secs.front() : secs.back();
				pe::Vec3 P[8];
				sectionPoints(s, P);
				pe::Color col = pe::Color{}; bool g = false;
				fn(end == 0 ? -1 : -2, 0, col, g);
				if (col.a == 0) continue;
				pe::Vec3 c = { 0, (s.yBot + s.yTop) * 0.5f, s.z };
				pe::Vec3 outward = { 0, 0, end == 0 ? -1.0f : 1.0f };
				for (int j = 0; j < 8; ++j) {
					pe::Vec3 a = P[j], b = P[(j + 1) % 8];
					pe::Vec3 n = glm::cross((a - c), b - c);
					if (glm::dot(n, outward) >= 0) solid.tri(c, a, b, col);
					else solid.tri(c, b, a, col);
				}
			}
		}

		// Cylinder along the local x axis.
		void cylinderX(MeshBuilder& mb, pe::Vec3 c, float r, float halfW, int sides, pe::Color side, pe::Color cap) {
			for (int i = 0; i < sides; ++i) {
				float a0 = 2 * maths::kPi * i / sides, a1 = 2 * maths::kPi * (i + 1) / sides;
				pe::Vec3 p0 = { c.x - halfW, c.y + std::cos(a0) * r, c.z + std::sin(a0) * r };
				pe::Vec3 p1 = { c.x - halfW, c.y + std::cos(a1) * r, c.z + std::sin(a1) * r };
				pe::Vec3 q0 = { c.x + halfW, p0.y, p0.z }, q1 = { c.x + halfW, p1.y, p1.z };
				outwardQuad(mb, p0, p1, q1, q0, c, side);
				pe::Vec3 cl = { c.x - halfW, c.y, c.z }, cr = { c.x + halfW, c.y, c.z };
				pe::Vec3 n = glm::cross((p0 - cl), p1 - cl);
				if (n.x < 0) mb.tri(cl, p0, p1, cap); else mb.tri(cl, p1, p0, cap);
				n = glm::cross((q0 - cr), q1 - cr);
				if (n.x > 0) mb.tri(cr, q0, q1, cap); else mb.tri(cr, q1, q0, cap);
			}
		}

		pe::Color shade(pe::Color c, float k) {
			return { (unsigned char)std::clamp(c.r * k, 0.0f, 255.0f), (unsigned char)std::clamp(c.g * k, 0.0f, 255.0f), (unsigned char)std::clamp(c.b * k, 0.0f, 255.0f), c.a };
		}
	}

	void CarRenderer::unload() {
		if (!built_) return;
		for (pe::Model* m : { &modelBody_, &modelLower_, &modelWheel_ }) m->destroy();
		atlas_.destroy();
		modelMode_ = false;
		for (pe::Mesh* m : { &body_, &cabin_, &glass_, &wheel_, &interior_, &crew_, &steering_, &headL_, &headR_, &pod_, &tail_, &numberQuad_, &clusterQuad_ }) m->destroy();
		numberRT_.destroy();
		built_ = false;
	}

	void CarRenderer::build(const CarSpec& spec) {
		unload();
		spec_ = spec;
		const float W = spec.halfExtents.x, Hh = spec.halfExtents.y, Lz = spec.halfExtents.z;
		const pe::Color bodyC = spec.bodyColor, stripe = spec.stripeColor, accent = spec.accentColor;
		const pe::Color black = { 28, 28, 32, 255 }, glassC = { 40, 55, 70, 150 };
		MeshBuilder body, glass, interior, crew, wheel, steer, hl, hr, pod, tail;

		// --- Body style ---
		// Proportions and details per style; the physics box stays the same.
		struct Shape {
			float beltOff = 0.02f, roofH = 0.5f, cabBack = -1.6f, cabFront = 0.8f;
			float rearSlope = 0.42f, frontSlope = 0.72f, roofInset = 0.16f;
			float noseDrop = 0.24f, tailDrop = 0.04f;
			int wing = 0;          // 0 none, 1 roof spoiler, 2 ducktail, 3 big rear wing
			float flare = 0.0f;    // wheel-arch flares
			bool flareBlack = false, roofScoop = false, splitter = false, diffuser = false;
			bool quadLights = false, roundLights = false, roofRack = false, bullbar = false;
			bool snorkel = false, louvres = false, bonnetVent = false, wedgeHull = false;
		} sh;
		switch (spec.style) {
		case 1: // wedge supercar (Bianca)
			sh.beltOff = -0.02f; sh.roofH = 0.42f; sh.cabBack = -1.25f; sh.cabFront = 0.35f; sh.rearSlope = 0.55f;
			sh.noseDrop = 0.32f; sh.wing = 2; sh.flare = 0.05f; sh.louvres = true; sh.wedgeHull = true;
			break;
		case 2: // supermini (Vespera)
			sh.beltOff = 0.03f; sh.roofH = 0.52f; sh.cabBack = -Lz + 0.48f; sh.cabFront = 0.62f; sh.rearSlope = 0.22f;
			sh.frontSlope = 0.7f; sh.roofInset = 0.15f; sh.noseDrop = 0.22f; sh.wing = 1; sh.flare = 0.04f; sh.splitter = true;
			break;
		case 3: // saloon (Imperia)
			sh.roofH = 0.48f; sh.cabBack = -1.3f; sh.cabFront = 0.72f; sh.rearSlope = 0.5f; sh.frontSlope = 0.68f;
			sh.noseDrop = 0.2f; sh.wing = 3; sh.flare = 0.07f; sh.roofScoop = true; sh.bonnetVent = true; sh.splitter = true;
			break;
		case 4: // Group B coupe (Quattra)
			sh.beltOff = 0.0f; sh.roofH = 0.46f; sh.cabBack = -1.25f; sh.cabFront = 0.35f; sh.rearSlope = 0.3f;
			sh.frontSlope = 0.55f; sh.roofInset = 0.12f; sh.noseDrop = 0.1f; sh.wing = 3; sh.flare = 0.14f;
			sh.splitter = true; sh.quadLights = true; sh.bonnetVent = true; sh.louvres = true;
			break;
		case 5: // classic mini (Mito)
			sh.beltOff = 0.04f; sh.roofH = 0.5f; sh.cabBack = -Lz + 0.37f; sh.cabFront = 0.5f; sh.rearSlope = 0.08f;
			sh.frontSlope = 0.38f; sh.roofInset = 0.12f; sh.noseDrop = 0.14f; sh.tailDrop = 0.06f;
			sh.flare = 0.04f; sh.flareBlack = true; sh.roundLights = true;
			break;
		case 6: // modern WRC (Vortex)
			sh.beltOff = 0.0f; sh.roofH = 0.48f; sh.cabBack = -1.5f; sh.cabFront = 0.7f; sh.rearSlope = 0.45f;
			sh.frontSlope = 0.75f; sh.roofInset = 0.18f; sh.noseDrop = 0.3f; sh.wing = 3; sh.flare = 0.16f;
			sh.splitter = true; sh.diffuser = true; sh.roofScoop = true; sh.bonnetVent = true;
			break;
		case 7: // 70s two-door saloon (Escala)
			sh.roofH = 0.46f; sh.cabBack = -1.0f; sh.cabFront = 0.35f; sh.rearSlope = 0.3f; sh.frontSlope = 0.5f;
			sh.roofInset = 0.08f; sh.noseDrop = 0.06f; sh.tailDrop = 0.0f; sh.wing = 2; sh.flare = 0.07f;
			sh.flareBlack = true; sh.quadLights = true; sh.roundLights = true;
			break;
		case 8: // rally-raid 4x4 (Banshee)
			sh.beltOff = 0.0f; sh.roofH = 0.58f; sh.cabBack = -1.6f; sh.cabFront = 0.7f; sh.rearSlope = 0.12f;
			sh.frontSlope = 0.55f; sh.roofInset = 0.1f; sh.noseDrop = 0.12f; sh.flare = 0.12f; sh.flareBlack = true;
			sh.roofRack = true; sh.bullbar = true; sh.snorkel = true; sh.roundLights = true;
			break;
		default: // 0: 90s turbo hatch (Kestrel)
			sh.flare = 0.06f; sh.wing = 1; sh.roofScoop = true; sh.splitter = true; sh.bonnetVent = true;
			break;
		}
		const bool wedge = sh.wedgeHull;
		const float yb = -Hh + 0.04f;          // body bottom
		float belt = Hh + sh.beltOff;          // top of the lower body
		float roofY = belt + sh.roofH;
		float cabFront = sh.cabFront, cabBack = sh.cabBack;

		// --- Imported body: fit it to this car's wheels, and take the cabin
		// measurements from it so the interior is laid out to match. ---
		if (!spec.model.empty()) {
			const std::string base = "res/models/cars/" + spec.model;
			std::ifstream in(base + ".json");
			if (in && fileExists(base + "_body.obj") && fileExists("res/models/cars/atlas.png")) {
				try {
					nlohmann::json j = nlohmann::json::parse(in);
					auto f = [&](const char* k) { return j.at(k).get<float>(); };
					const float rM = f("wheelRadius"), tM = f("trackHalf"), zfM = f("frontAxleZ"), zrM = f("rearAxleZ");
					const float sx = spec.trackHalf / tM, sy = spec.wheelRadius / rM, sz = (spec.frontAxleZ - spec.rearAxleZ) / (zfM - zrM);
					// Wheel centre height at rest: the suspension sags under the car's weight.
					const float sag = std::min(spec.maxTravel, spec.mass * 9.81f * 0.25f / (0.5f * (spec.springFront + spec.springRear)));
					const float wheelY = spec.mountY - (spec.restLength - sag);
					const float tz = (spec.frontAxleZ + spec.rearAxleZ) * 0.5f - (zfM + zrM) * 0.5f * sz;
					modelM_ = maths::move({ 0, wheelY - rM * sy, tz }) * maths::size({ sx, sy, sz });
					auto Y = [&](float y) { return (y - rM) * sy + wheelY; };
					auto Z = [&](float z) { return z * sz + tz; };
					if (pe::loadModel(base + "_body.obj", modelBody_) && pe::loadModel(base + "_lower.obj", modelLower_)
						&& pe::loadModel(base + "_wheel.obj", modelWheel_) && loadTexture(atlas_, "res/models/cars/atlas.png")) {
						modelMode_ = true;
						modelWheelScale_ = sy;
						belt = Y(f("belt"));
						roofY = Y(f("roofY"));
						cabFront = Z(f("cabFront"));
						cabBack = Z(f("cabBack"));
						sh.roofH = roofY - belt;
						sh.frontSlope = std::max(0.3f, cabFront - Z(f("roofFront")));
						sh.rearSlope = std::max(0.3f, Z(f("roofBack")) - cabBack);
						numberX_ = f("width") * 0.5f * sx;
						numberY_ = belt - 0.3f;
						numberZ_ = Z(0.0f) - 0.3f;
					}
					else {
						log::warn("car model %s: could not load", spec.model.c_str());
						for (pe::Model* m : { &modelBody_, &modelLower_, &modelWheel_ }) m->destroy();
						atlas_.destroy();
					}
				}
				catch (const std::exception& e) { log::warn("car model %s: %s", spec.model.c_str(), e.what()); }
			}
		}
		const pe::Color roofC = spec.roofColor.a > 0 ? spec.roofColor : shade(bodyC, 0.95f);
		const pe::Color flareC = sh.flareBlack ? black : bodyC;

		// --- Lower body ---
		std::vector<Section> lower;
		if (!wedge) {
			lower = {
				{ -Lz, W - 0.08f, yb + 0.06f, belt - 0.04f - sh.tailDrop, 0.05f },
				{ -Lz + 0.12f, W, yb, belt - sh.tailDrop * 0.5f, 0.05f },
				{ cabBack, W, yb, belt, 0.05f },
				{ cabFront, W, yb, belt - 0.01f, 0.05f },
				{ Lz - 0.5f, W, yb, belt - sh.noseDrop * 0.15f, 0.05f },
				{ Lz - 0.12f, W - 0.03f, yb, belt - sh.noseDrop * 0.6f, 0.08f },
				{ Lz, W - 0.12f, yb + 0.06f, belt - sh.noseDrop, 0.10f },
			};
		}
		else {
			lower = {
				{ -Lz, W - 0.06f, yb + 0.06f, belt + 0.02f, 0.05f },
				{ -Lz + 0.1f, W, yb, belt + 0.04f, 0.05f },
				{ cabBack, W, yb, belt + 0.027f, 0.05f },
				{ -0.2f, W, yb, belt, 0.05f },
				{ cabFront, W - 0.01f, yb, belt - 0.06f, 0.06f },
				{ Lz - 0.3f, W - 0.02f, yb, belt - 0.2f, 0.08f },
				{ Lz, W - 0.1f, yb + 0.05f, belt - 0.32f, 0.1f },
			};
		}
		pe::Color trim = { 45, 45, 50, 255 };
		pe::Color lowerTone = spec.livery == 1 ? accent : bodyC;   // two-tone livery
		loft(body, nullptr, lower, [&](int band, int face, pe::Color& c, bool&) {
			c = bodyC;
			if (face == 0 || face == 6) c = shade(lowerTone, 0.7f);          // lower chamfers
			if (face == 7) c = shade(bodyC, 0.35f);                         // underside
			if (band == -1 || band == -2) c = black;                        // bumpers
			// Under the cabin the top of the hull is the interior floor/door tops.
			if (band >= 0 && lower[band].z >= cabBack - 1e-3f && lower[band + 1].z <= cabFront + 1e-3f) {
				if (face == 2 || face == 4) c = trim;   // door tops
				if (face == 3) c.a = 0;                 // open: the cabin tub is the interior mesh
			}
		});

		// --- Cabin / greenhouse (own mesh: drawn inside-out for in-car views) ---
		MeshBuilder cabin;
		std::vector<Section> cab = {
			{ cabBack, W - 0.06f, belt - 0.01f, belt + 0.05f, 0.08f },
			{ cabBack + sh.rearSlope, W - 0.1f, belt - 0.01f, roofY, sh.roofInset },
			{ cabFront - sh.frontSlope, W - 0.12f, belt - 0.01f, roofY, sh.roofInset },
			{ cabFront, W - 0.06f, belt - 0.01f, belt + 0.05f, 0.08f },
		};
		loft(cabin, &glass, cab, [&](int band, int face, pe::Color& c, bool& g) {
			c = bodyC;
			bool sideFace = face == 1 || face == 5 || face == 2 || face == 4;
			if (band == 0 && face == 3) { g = true; c = glassC; }      // rear window
			if (band == 2 && face == 3) { g = true; c = glassC; }      // windscreen
			if (band == 2 && sideFace) { g = true; c = glassC; }       // front quarter glass (the pillar is a tube)
			if (band == 1 && sideFace) { g = true; c = glassC; }       // side windows
			if (band == 1 && face == 3) c = roofC;                     // roof
			if (face == 7 || face == 0 || face == 6 || band < 0) c.a = 0; // no floor/caps: it sits on the hull
		});
		cabin_ = cabin.upload();

		// --- Livery ---
		switch (spec.livery) {
		case 1: // two-tone: lower sides in the accent colour + a pinstripe
			for (float sx : { 1.0f, -1.0f }) {
				body.box({ sx * (W + 0.005f), (yb + belt - 0.2f) * 0.5f, 0.0f }, { 0.005f, (belt - 0.2f - yb) * 0.5f - 0.04f, Lz - 0.2f }, accent);
				body.box({ sx * (W + 0.007f), belt - 0.19f, 0.0f }, { 0.005f, 0.018f, Lz - 0.22f }, stripe);
			}
			break;
		case 2: // diagonal sweep along the doors
			for (float sx : { 1.0f, -1.0f }) {
				pe::Mat4 m = maths::move({ sx * (W + 0.006f), belt - 0.2f, 0.1f }) * maths::turnX(0.22f);
				body.boxTransformed({ 0.006f, 0.07f, Lz - 0.45f }, m, stripe);
				pe::Mat4 m2 = maths::move({ sx * (W + 0.007f), belt - 0.32f, 0.12f }) * maths::turnX(0.22f);
				body.boxTransformed({ 0.006f, 0.03f, Lz - 0.55f }, m2, accent);
			}
			break;
		case 3: // twin racing stripes over bonnet, roof and boot
			for (float sx : { 0.13f, -0.13f }) {
				body.box({ sx, belt - sh.noseDrop * 0.3f + 0.012f, (cabFront + Lz) * 0.5f }, { 0.06f, 0.012f, (Lz - cabFront) * 0.5f - 0.05f }, stripe);
				body.box({ sx, roofY + 0.006f, (cabBack + sh.rearSlope + cabFront - sh.frontSlope) * 0.5f }, { 0.06f, 0.006f, (cabFront - sh.frontSlope - cabBack - sh.rearSlope) * 0.5f }, stripe);
			}
			for (float sx : { 1.0f, -1.0f }) body.box({ sx * (W + 0.006f), belt - 0.16f, 0.0f }, { 0.006f, 0.03f, Lz - 0.3f }, stripe);
			break;
		default: // side stripe + pinstripe
			for (float sx : { 1.0f, -1.0f }) {
				body.box({ sx * (W + 0.006f), belt - 0.16f, 0.0f }, { 0.006f, 0.05f, Lz - 0.25f }, stripe);
				body.box({ sx * (W + 0.006f), belt - 0.26f, 0.0f }, { 0.006f, 0.025f, Lz - 0.3f }, accent);
			}
			break;
		}
		if (spec.livery != 3 && !sh.roofRack)
			body.box({ 0, roofY + 0.005f, (cabBack + sh.rearSlope + cabFront - sh.frontSlope) * 0.5f }, { 0.18f, 0.005f, 0.35f }, stripe);

		// --- Aero ---
		if (sh.wing == 1) body.box({ 0.0f, roofY + 0.04f, cabBack + sh.rearSlope * 0.9f }, { W - 0.2f, 0.025f, 0.12f }, accent);
		if (sh.wing == 2) body.box({ 0.0f, belt + 0.06f - sh.tailDrop, -Lz + 0.14f }, { W - 0.12f, 0.02f, 0.14f }, black);
		if (sh.wing == 3) {
			float wy = belt + 0.3f - sh.tailDrop, wz = -Lz + 0.24f;
			body.box({ 0, wy, wz }, { W - 0.04f, 0.022f, 0.17f }, accent);
			for (float sx : { 1.0f, -1.0f }) {
				body.box({ sx * (W - 0.32f), (belt + wy) * 0.5f, wz + 0.04f }, { 0.025f, (wy - belt) * 0.5f, 0.06f }, black);
				body.box({ sx * (W - 0.02f), wy + 0.03f, wz }, { 0.012f, 0.09f, 0.19f }, black);
			}
		}
		if (sh.splitter) body.box({ 0, yb + 0.01f, Lz + 0.06f }, { W - 0.08f, 0.015f, 0.08f }, black);
		if (sh.diffuser) {
			body.box({ 0, yb + 0.04f, -Lz - 0.06f }, { W - 0.25f, 0.03f, 0.06f }, black);
			for (int i = -2; i <= 2; ++i) body.box({ i * 0.22f, yb + 0.09f, -Lz - 0.07f }, { 0.01f, 0.05f, 0.06f }, black);
		}
		if (sh.roofScoop) body.box({ 0, roofY + 0.035f, cabFront - sh.frontSlope - 0.12f }, { 0.13f, 0.035f, 0.13f }, accent);
		if (sh.bonnetVent) body.box({ 0, belt - sh.noseDrop * 0.25f + 0.006f, Lz - 0.62f }, { 0.28f, 0.008f, 0.16f }, black);
		if (sh.louvres)
			for (int i = 0; i < 5; ++i) body.box({ 0, belt + 0.03f + i * 0.004f, cabBack - 0.08f - i * 0.09f }, { W - 0.22f, 0.008f, 0.025f }, black);

		// --- Rally-raid kit ---
		if (sh.roofRack) {
			float ry = roofY + 0.08f, rz0 = cabBack + sh.rearSlope + 0.05f, rz1 = cabFront - sh.frontSlope - 0.05f;
			for (float sx : { 1.0f, -1.0f }) body.box({ sx * (W - 0.2f), ry, (rz0 + rz1) * 0.5f }, { 0.02f, 0.02f, (rz1 - rz0) * 0.5f }, black);
			for (float z : { rz0, (rz0 + rz1) * 0.5f, rz1 }) body.box({ 0, ry, z }, { W - 0.2f, 0.02f, 0.02f }, black);
			pe::Mat4 m = maths::move({ 0, ry + 0.12f, rz0 + 0.45f }) * maths::turnZ(maths::kPi * 0.5f);
			MeshBuilder spare;
			cylinderX(spare, { 0, 0, 0 }, spec.wheelRadius, spec.wheelWidth * 0.5f, 16, pe::Color{ 30, 30, 32, 255 }, pe::Color{ 60, 60, 64, 255 });
			for (const pe::Vertex& v : spare.data.vertices)
				body.vertex(maths::at(m, v.position), maths::at(maths::turnZ(maths::kPi * 0.5f), v.normal), { 0, 0 }, v.color);
		}
		if (sh.bullbar) {
			float by = yb + 0.2f;
			body.box({ 0, by + 0.12f, Lz + 0.14f }, { W - 0.2f, 0.025f, 0.025f }, black);
			body.box({ 0, by - 0.02f, Lz + 0.14f }, { W - 0.15f, 0.025f, 0.025f }, black);
			for (float sx : { 0.3f, -0.3f }) body.box({ sx, by + 0.05f, Lz + 0.14f }, { 0.025f, 0.12f, 0.025f }, black);
		}
		if (sh.snorkel) {
			body.box({ -(W + 0.04f), (belt + roofY) * 0.5f, cabFront - 0.05f }, { 0.04f, (roofY - belt) * 0.5f + 0.05f, 0.04f }, black);
			body.box({ -(W + 0.04f), roofY + 0.07f, cabFront }, { 0.05f, 0.04f, 0.07f }, black);
		}

		// --- Bumpers, skid plate, mud flaps, exhaust, mirrors ---
		body.box({ 0, yb + 0.12f, Lz + 0.02f }, { W - 0.1f, 0.1f, 0.05f }, black);
		body.box({ 0, yb + 0.12f, -Lz - 0.02f }, { W - 0.08f, 0.1f, 0.05f }, black);
		body.box({ 0, yb - 0.01f, Lz - 0.6f }, { W - 0.25f, 0.02f, 0.5f }, pe::Color{ 150, 150, 155, 255 });
		// Grille.
		body.box({ 0, belt - sh.noseDrop - 0.1f, Lz + 0.005f }, { W * 0.32f, 0.05f, 0.01f }, pe::Color{ 18, 18, 20, 255 });
		for (float sx : { 1.0f, -1.0f }) {
			float flapW = spec.style == 7 || spec.style == 8 ? 0.17f : 0.13f;
			body.box({ sx * (spec.trackHalf - 0.02f), yb + 0.02f, spec.rearAxleZ - spec.wheelRadius - 0.08f }, { flapW, 0.15f, 0.01f }, pe::Color{ 230, 230, 230, 255 });
			body.box({ sx * (spec.trackHalf - 0.02f), yb + 0.02f, spec.frontAxleZ - spec.wheelRadius - 0.1f }, { flapW, 0.12f, 0.01f }, black);
			body.box({ sx * (W + 0.06f), belt + 0.12f, cabFront - 0.1f }, { 0.05f, 0.04f, 0.06f }, bodyC);
			body.box({ sx * (W + 0.03f), belt + 0.12f, cabFront - 0.1f }, { 0.03f, 0.012f, 0.03f }, black);
		}
		body.box({ -0.45f, yb + 0.02f, -Lz - 0.05f }, { 0.05f, 0.05f, 0.08f }, pe::Color{ 90, 90, 95, 255 });
		// Wheel arches: blackout inside, plus flares.
		const float wheelY = spec.mountY - spec.restLength + 0.08f;
		for (int i = 0; i < 4; ++i) {
			float sx = (i % 2 == 0) ? 1.0f : -1.0f;
			float z = i < 2 ? spec.frontAxleZ : spec.rearAxleZ;
			body.box({ sx * (W - 0.01f), wheelY + spec.wheelRadius * 0.6f, z }, { 0.012f, 0.08f, spec.wheelRadius + 0.06f }, black);
			if (sh.flare > 0.0f) {
				float fx = sx * (W - 0.02f + sh.flare * 0.5f);
				body.box({ fx, wheelY + spec.wheelRadius + 0.02f, z }, { sh.flare * 0.5f + 0.03f, 0.05f, spec.wheelRadius + 0.12f }, flareC);
				for (float dz : { -1.0f, 1.0f })
					body.box({ fx, wheelY + spec.wheelRadius * 0.45f, z + dz * (spec.wheelRadius + 0.09f) }, { sh.flare * 0.5f + 0.03f, spec.wheelRadius * 0.55f, 0.04f }, flareC);
			}
		}

		// --- Detailing: shut lines, handles, skirts, trim, plates, antenna ---
		{
			pe::Color seam = shade(bodyC, 0.45f);
			bool twoDoor = spec.style == 1 || spec.style == 4 || spec.style == 7 || spec.style == 5;
			std::vector<float> seams = { cabFront - 0.06f };
			if (twoDoor) seams.push_back(cabBack + 0.35f);
			else { seams.push_back((cabFront + cabBack) * 0.5f - 0.02f); seams.push_back(cabBack + 0.2f); }
			float seamY = (yb + 0.1f + belt - 0.02f) * 0.5f, seamH = (belt - 0.02f - yb - 0.1f) * 0.5f;
			for (float sx : { 1.0f, -1.0f }) {
				for (float z : seams) body.box({ sx * (W + 0.004f), seamY, z }, { 0.004f, seamH, 0.005f }, seam);
				float handleZ = twoDoor ? cabBack + 0.45f : (cabFront + cabBack) * 0.5f + 0.1f;
				body.box({ sx * (W + 0.01f), belt - 0.08f, handleZ }, { 0.008f, 0.012f, 0.05f }, pe::Color{ 30, 30, 34, 255 });
				if (!twoDoor) body.box({ sx * (W + 0.01f), belt - 0.08f, cabBack + 0.32f }, { 0.008f, 0.012f, 0.05f }, pe::Color{ 30, 30, 34, 255 });
				float skirtLen = (spec.frontAxleZ - spec.rearAxleZ) * 0.5f - spec.wheelRadius - 0.12f;
				if (skirtLen > 0.1f) body.box({ sx * (W + 0.008f), yb + 0.05f, (spec.frontAxleZ + spec.rearAxleZ) * 0.5f }, { 0.01f, 0.035f, skirtLen }, black);
				body.box({ sx * (W - 0.055f), belt + 0.012f, (cabBack + cabFront) * 0.5f }, { 0.01f, 0.012f, (cabFront - cabBack) * 0.5f - 0.02f }, black); // window trim
			}
			pe::Color plate = { 245, 238, 200, 255 };
			body.box({ 0, yb + 0.14f, Lz + (sh.bullbar ? 0.075f : 0.075f) }, { 0.22f, 0.05f, 0.005f }, plate);
			body.box({ 0, belt - sh.tailDrop - 0.24f, -Lz - 0.075f }, { 0.22f, 0.05f, 0.005f }, plate);
			if (!sh.roofRack) body.box({ -(W - 0.3f), roofY + 0.18f, cabBack + sh.rearSlope + 0.1f }, { 0.004f, 0.18f, 0.004f }, black); // antenna
		}

		// --- Lights ---
		float lightY = belt - sh.noseDrop - 0.08f, lightZ = Lz - 0.02f;
		pe::Color lampC = { 255, 250, 225, 255 };
		auto discZ = [](MeshBuilder& mb, pe::Vec3 c, float r, pe::Color col) {
			const int n = 14;
			for (int k = 0; k < n; ++k) {
				float a0 = 2 * maths::kPi * k / n, a1 = 2 * maths::kPi * (k + 1) / n;
				pe::Vec3 p0 = { c.x + std::cos(a0) * r, c.y + std::sin(a0) * r, c.z };
				pe::Vec3 p1 = { c.x + std::cos(a1) * r, c.y + std::sin(a1) * r, c.z };
				mb.tri(c, p0, p1, col); // faces +z (forward)
				// thin rim so it reads from the side
				outwardQuad(mb, p0, p1, { p1.x, p1.y, c.z - 0.03f }, { p0.x, p0.y, c.z - 0.03f }, { c.x, c.y, c.z - 0.015f }, pe::Color{ 50, 50, 55, 255 });
			}
		};
		if (sh.roundLights) {
			if (sh.quadLights) {
				discZ(hl, { 0.42f, lightY, lightZ + 0.012f }, 0.075f, lampC); discZ(hl, { 0.64f, lightY, lightZ + 0.012f }, 0.075f, lampC);
				discZ(hr, { -0.42f, lightY, lightZ + 0.012f }, 0.075f, lampC); discZ(hr, { -0.64f, lightY, lightZ + 0.012f }, 0.075f, lampC);
			}
			else {
				discZ(hl, { W * 0.62f, lightY, lightZ + 0.012f }, 0.095f, lampC);
				discZ(hr, { -W * 0.62f, lightY, lightZ + 0.012f }, 0.095f, lampC);
			}
		}
		else if (sh.quadLights) {
			hl.box({ 0.42f, lightY, lightZ }, { 0.1f, 0.055f, 0.03f }, lampC); hl.box({ 0.66f, lightY, lightZ }, { 0.1f, 0.055f, 0.03f }, lampC);
			hr.box({ -0.42f, lightY, lightZ }, { 0.1f, 0.055f, 0.03f }, lampC); hr.box({ -0.66f, lightY, lightZ }, { 0.1f, 0.055f, 0.03f }, lampC);
		}
		else {
			hl.box({ 0.55f, lightY, lightZ }, { 0.16f, 0.06f, 0.03f }, lampC);
			hr.box({ -0.55f, lightY, lightZ }, { 0.16f, 0.06f, 0.03f }, lampC);
			for (float sx : { 0.55f, -0.55f }) body.box({ sx, lightY, lightZ - 0.012f }, { 0.185f, 0.08f, 0.025f }, pe::Color{ 40, 40, 44, 255 }); // housings
		}
		float podY = sh.bullbar ? lightY + 0.05f : lightY + 0.16f, podZ = sh.bullbar ? Lz + 0.17f : Lz + 0.07f;
		for (int i = 0; i < 4; ++i) {
			float x = -0.45f + i * 0.3f;
			discZ(pod, { x, podY, podZ + 0.01f }, 0.1f, pe::Color{ 255, 248, 220, 255 });
		}
		pod.box({ 0, podY, podZ - 0.03f }, { 0.58f, 0.1f, 0.015f }, black);
		float tailY = belt - sh.tailDrop - 0.12f;
		tail.box({ W * 0.68f, tailY, -Lz - 0.005f }, { 0.17f, 0.05f, 0.02f }, pe::Color{ 220, 20, 20, 255 });
		tail.box({ -W * 0.68f, tailY, -Lz - 0.005f }, { 0.17f, 0.05f, 0.02f }, pe::Color{ 220, 20, 20, 255 });

		// --- Wheel (centred on origin, axle along x) ---
		const float R = spec.wheelRadius, hwW = spec.wheelWidth * 0.5f;
		cylinderX(wheel, { 0, 0, 0 }, R, hwW, 22, pe::Color{ 28, 28, 30, 255 }, pe::Color{ 38, 38, 40, 255 });           // tyre
		cylinderX(wheel, { 0, 0, 0 }, R * 0.97f, hwW + 0.003f, 22, pe::Color{ 22, 22, 24, 255 }, pe::Color{ 45, 45, 48, 255 }); // sidewall
		cylinderX(wheel, { 0, 0, 0 }, R * 0.64f, hwW + 0.008f, 16, shade(spec.rimColor, 0.8f), shade(spec.rimColor, 0.55f)); // rim barrel
		for (int i = 0; i < 5; ++i) {
			float a = i * 2 * maths::kPi / 5;
			pe::Mat4 m = maths::turnX(a) * maths::move({ 0, R * 0.32f, 0 });
			wheel.boxTransformed({ hwW + 0.014f, R * 0.3f, 0.028f }, m, spec.rimColor);
		}
		cylinderX(wheel, { 0, 0, 0 }, R * 0.16f, hwW + 0.02f, 10, shade(spec.rimColor, 0.9f), shade(spec.rimColor, 1.1f));   // hub cap
		cylinderX(wheel, { 0, 0, 0 }, R * 0.5f, hwW - 0.02f, 16, pe::Color{ 90, 90, 95, 255 }, pe::Color{ 110, 110, 115, 255 });     // brake disc

		// --- Interior (seen from the in-car cameras) ---
		// Laid out from the driver's eye: the dash sits at the beltline and the
		// cluster and wheel below the sightline, so the road stays in view.
		const float eyeY = belt + std::min(0.32f, sh.roofH - 0.15f);
		const float eyeZ = std::clamp(cabFront - 0.8f, -0.42f, -0.3f);   // short-nosed cabs sit further back
		// Inside height of the windscreen / rear window at z (the roof between).
		auto screenY = [&](float z) {
			float t = std::clamp((cabFront - z) / sh.frontSlope, 0.0f, 1.0f);
			return belt + 0.05f + t * (roofY - belt - 0.05f);
		};
		auto rearY = [&](float z) {
			float t = std::clamp((z - cabBack) / sh.rearSlope, 0.0f, 1.0f);
			return belt + 0.05f + t * (roofY - belt - 0.05f);
		};
		const float floorY = std::max(yb + 0.12f, belt - 0.62f);
		const float seatTop = std::max(belt - 0.4f, floorY + 0.12f);
		const pe::Color seatC = { 25, 25, 30, 255 }, cageC = { 200, 200, 205, 255 };
		const float wheelTilt = kWheelTilt;
		const float clusterHalfH = 0.09f;
		hubLocal_ = { 0.38f, eyeY - 0.30f, std::min(eyeZ + 0.46f, cabFront - 0.17f) };
		clusterLocal_ = { 0.38f, eyeY - 0.275f, hubLocal_.z + 0.16f };
		clusterLocal_.y = std::min(clusterLocal_.y, screenY(clusterLocal_.z) - clusterHalfH - 0.035f); // under the glass
		const float dashTop = std::min(eyeY - 0.22f, belt + 0.03f);
		const float dashBack = clusterLocal_.z + 0.03f, dashFront = std::max(cabFront - 0.01f, dashBack + 0.1f);
		{
			const float clusterTop = clusterLocal_.y + clusterHalfH;
			interior.box({ 0, dashTop - 0.12f, (dashBack + dashFront) * 0.5f }, { W - 0.14f, 0.12f, (dashFront - dashBack) * 0.5f }, trim); // dashboard
			// Binnacle round the gauges, with a short lip over them.
			float binTop = clusterTop + 0.015f, binBot = dashTop - 0.02f;
			interior.box({ 0.38f, (binTop + binBot) * 0.5f, clusterLocal_.z + 0.07f }, { 0.2f, std::max(0.02f, (binTop - binBot) * 0.5f), 0.04f }, trim);
			interior.box({ 0.38f, binTop - 0.008f, clusterLocal_.z - 0.0075f }, { 0.2f, 0.008f, 0.0375f }, trim);
			// Steering column, from the hub down into the dash.
			pe::Vec3 dir = { 0, -std::sin(wheelTilt), std::cos(wheelTilt) };
			pe::Vec3 cc = hubLocal_ + dir * 0.14f;
			interior.boxTransformed({ 0.03f, 0.03f, 0.12f }, maths::move({ cc.x, cc.y, cc.z }) * maths::turnX(wheelTilt), pe::Color{ 35, 35, 38, 255 });
		}
		{
			// Cabin tub: floor, door cards, firewall and rear bulkhead (the hull
			// is open on top under the cabin so the footwell and seats show).
			const float zc = (cabBack + cabFront) * 0.5f, hz = (cabFront - cabBack) * 0.5f;
			interior.box({ 0, floorY - 0.015f, zc }, { W - 0.06f, 0.015f, hz }, pe::Color{ 30, 30, 34, 255 });
			for (float sx : { 1.0f, -1.0f })
				interior.box({ sx * (W - 0.085f), (floorY + belt + 0.01f) * 0.5f, zc }, { 0.025f, (belt + 0.01f - floorY) * 0.5f, hz - 0.02f }, trim);
			interior.box({ 0, (floorY + belt) * 0.5f, cabFront - 0.015f }, { W - 0.06f, (belt - floorY) * 0.5f, 0.015f }, trim);
			interior.box({ 0, (floorY + belt) * 0.5f, cabBack + 0.015f }, { W - 0.06f, (belt - floorY) * 0.5f, 0.015f }, trim);
			// Transmission tunnel, gear lever and the hydraulic handbrake.
			float tunTop = seatTop + 0.06f;
			interior.box({ 0, (floorY + tunTop) * 0.5f, (eyeZ - 0.4f + dashBack) * 0.5f }, { 0.09f, (tunTop - floorY) * 0.5f, (dashBack - eyeZ + 0.4f) * 0.5f }, trim);
			interior.box({ 0.04f, tunTop + 0.11f, eyeZ + 0.3f }, { 0.01f, 0.11f, 0.01f }, pe::Color{ 60, 60, 64, 255 });
			interior.box({ 0.04f, tunTop + 0.23f, eyeZ + 0.3f }, { 0.028f, 0.028f, 0.028f }, pe::Color{ 20, 20, 22, 255 });
			interior.boxTransformed({ 0.012f, 0.15f, 0.012f }, maths::move({ 0.13f, tunTop + 0.14f, eyeZ + 0.02f }) * maths::turnX(-0.35f), pe::Color{ 200, 40, 30, 255 });
		}
		{
			// Headliner: only under the roof panel, not over the glass.
			float hb = cabBack + sh.rearSlope + 0.04f, hf = cabFront - sh.frontSlope - 0.04f;
			if (hf - hb > 0.1f) interior.box({ 0, roofY - 0.03f, (hb + hf) * 0.5f }, { W - 0.18f, 0.02f, (hf - hb) * 0.5f }, pe::Color{ 70, 70, 75, 255 });
		}
		// Roll-cage main hoop behind the seats, kept under the rear window.
		const float hoopZ = eyeZ - 0.55f, hoopTop = std::min(roofY - 0.05f, rearY(hoopZ) - 0.04f);
		// Box of half-size r round the segment a-b.
		auto tube = [&](pe::Vec3 a, pe::Vec3 b, float r, pe::Color c) {
			pe::Vec3 d = b - a, mid = (a + b) * 0.5f;
			float hl = std::sqrt(d.x * d.x + d.z * d.z);
			pe::Mat4 m = maths::turnY(std::atan2(d.x, d.z)) * maths::turnX(std::atan2(-d.y, hl));
			interior.boxTransformed({ r, r, glm::length(d) * 0.5f }, maths::move({ mid.x, mid.y, mid.z }) * m, c);
		};
		for (float sx : { 1.0f, -1.0f }) {
			// A-pillars: slim body-coloured posts along the windscreen corners.
			tube({ sx * (W - 0.12f), belt + 0.03f, cabFront - 0.03f }, { sx * (W - 0.13f - sh.roofInset * 0.5f), roofY - 0.05f, cabFront - sh.frontSlope + 0.02f }, 0.022f, shade(bodyC, 0.85f));
			interior.box({ sx * (W - 0.2f), (floorY + hoopTop) * 0.5f, hoopZ }, { 0.025f, (hoopTop - floorY) * 0.5f, 0.025f }, cageC);
			// Bucket seats: cushion, bolsters and back.
			float x = sx * 0.38f;
			interior.box({ x, (floorY + seatTop) * 0.5f, eyeZ - 0.2f }, { 0.21f, (seatTop - floorY) * 0.5f, 0.24f }, seatC);
			for (float bx : { 0.19f, -0.19f }) interior.box({ x + bx, seatTop + 0.04f, eyeZ - 0.2f }, { 0.03f, 0.05f, 0.22f }, seatC);
			float backTop = std::min(eyeY + 0.04f, rearY(eyeZ - 0.52f) - 0.03f);
			interior.box({ x, (seatTop + backTop) * 0.5f, eyeZ - 0.47f }, { 0.21f, (backTop - seatTop) * 0.5f, 0.05f }, seatC);
		}
		interior.box({ 0, hoopTop, hoopZ }, { W - 0.2f, 0.025f, 0.025f }, cageC);
		// Crew: driver on the left (+x), co-driver on the right, sat in the
		// seats with their heads where the in-car cameras are.
		pe::Color suit1 = accent, suit2 = shade(accent, 0.8f);
		for (int seat = 0; seat < 2; ++seat) {
			float sx = seat == 0 ? 0.38f : -0.38f;
			pe::Color suit = seat == 0 ? suit1 : suit2;
			const float hc = eyeY - (seat == 0 ? 0.01f : 0.03f), hzc = eyeZ - (seat == 0 ? 0.11f : 0.13f);
			const float shoulder = eyeY - 0.2f;
			crew.box({ sx, (seatTop + shoulder) * 0.5f, eyeZ - 0.27f }, { 0.17f, (shoulder - seatTop) * 0.5f, 0.11f }, suit);          // torso
			crew.box({ sx, seatTop + 0.07f, eyeZ - 0.075f }, { 0.15f, 0.07f, 0.225f }, suit);                                          // thighs
			crew.box({ sx, (floorY + seatTop + 0.14f) * 0.5f, eyeZ + 0.22f }, { 0.14f, (seatTop + 0.14f - floorY) * 0.5f, 0.07f }, suit); // shins
			// Helmet as a rough sphere (octahedron-ish).
			pe::Vec3 h = { sx, hc, hzc };
			float r = 0.13f;
			pe::Vec3 top = { h.x, h.y + r, h.z }, bot = { h.x, h.y - r, h.z };
			pe::Vec3 ring[8];
			for (int k = 0; k < 8; ++k) ring[k] = { h.x + std::cos(k * maths::kPi / 4) * r, h.y, h.z + std::sin(k * maths::kPi / 4) * r };
			pe::Color helmet = seat == 0 ? pe::Color{ 240, 240, 245, 255 } : stripe;
			for (int k = 0; k < 8; ++k) {
				pe::Vec3 a = ring[k], b = ring[(k + 1) % 8];
				outwardQuad(crew, a, b, top, top, h, helmet);
				outwardQuad(crew, a, b, bot, bot, h, helmet);
			}
			crew.box({ sx, hc - 0.01f, hzc + 0.115f }, { 0.09f, 0.04f, 0.02f }, pe::Color{ 20, 20, 25, 255 }); // visor
			if (seat == 1) crew.box({ sx, seatTop + 0.16f, eyeZ + 0.1f }, { 0.1f, 0.01f, 0.07f }, pe::Color{ 250, 250, 240, 255 }); // pace-note book
		}
		// Steering wheel (origin at hub, in the x-y plane).
		{
			int segs = 14;
			float rr = 0.15f;
			for (int k = 0; k < segs; ++k) {
				float a0 = 2 * maths::kPi * k / segs, a1 = 2 * maths::kPi * (k + 1) / segs;
				pe::Vec3 p0 = { std::cos(a0) * rr, std::sin(a0) * rr, 0 }, p1 = { std::cos(a1) * rr, std::sin(a1) * rr, 0 };
				pe::Vec3 mid = (p0 + p1) * 0.5f;
				float len = glm::distance(p0, p1) * 0.5f;
				float ang = std::atan2(p1.y - p0.y, p1.x - p0.x);
				pe::Mat4 m = maths::move({ mid.x, mid.y, mid.z }) * maths::turnZ(ang);
				steer.boxTransformed({ len + 0.01f, 0.018f, 0.018f }, m, pe::Color{ 30, 30, 30, 255 });
			}
			// Three spokes (left, right, bottom) and a hub.
			pe::Color spoke = { 48, 48, 52, 255 };
			steer.box({ -rr * 0.5f, -0.01f, 0.008f }, { rr * 0.5f, 0.016f, 0.008f }, spoke);
			steer.box({ rr * 0.5f, -0.01f, 0.008f }, { rr * 0.5f, 0.016f, 0.008f }, spoke);
			steer.box({ 0, -rr * 0.5f, 0.008f }, { 0.018f, rr * 0.5f, 0.008f }, spoke);
			steer.box({ 0, -0.01f, 0.016f }, { 0.035f, 0.035f, 0.016f }, pe::Color{ 28, 28, 30, 255 });
			steer.box({ 0, rr, 0.005f }, { 0.012f, 0.02f, 0.02f }, pe::Color{ 230, 50, 40, 255 });
		}

		body_ = body.upload(); glass_ = glass.upload(); wheel_ = wheel.upload();
		interior_ = interior.upload(); crew_ = crew.upload(); steering_ = steer.upload();
		headL_ = hl.upload(); headR_ = hr.upload(); pod_ = pod.upload(); tail_ = tail.upload();

		// Door numbers.
		numberRT_.fit(128, 128);
		beginPicture(numberRT_, pe::Color{ 0, 0, 0, 0 });
		pe::ui::canvas().circle({ 64, 64 }, 60, pe::Color{});
		shapes::ring({ 64, 64 }, 60 - 1, 60, pe::Color{ 0, 0, 0, 255 });
		std::string num = std::to_string(spec.number);
		pe::Vec2 sz = ui::font().measure(num, 76, 1);
		pe::ui::canvas().text(ui::font(), num, { 64 - sz.x * 0.5f, 64 - sz.y * 0.5f }, pe::Color{ 0, 0, 0, 255 }, 76, 1);
		endPicture();
		MeshBuilder q;
		q.quad({ 0, -0.5f, -0.5f }, { 0, -0.5f, 0.5f }, { 0, 0.5f, 0.5f }, { 0, 0.5f, -0.5f }, pe::Color{}, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
		numberQuad_ = q.upload();
		{
			// Cluster panel, facing the driver (-z). UVs flipped for render textures;
			// +x is the driver's left, so u runs from +x to -x.
			MeshBuilder cq;
			cq.quad({ 0.5f, -0.5f, 0 }, { -0.5f, -0.5f, 0 }, { -0.5f, 0.5f, 0 }, { 0.5f, 0.5f, 0 }, pe::Color{}, { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 });
			clusterQuad_ = cq.upload();
		}

		driverEye_ = { 0.38f, eyeY, eyeZ };
		codriverEye_ = { -0.38f, eyeY - 0.02f, eyeZ - 0.02f };
		bonnetEye_ = { 0.0f, belt + 0.34f, cabFront + 0.02f };
		spin_[0] = spin_[1] = spin_[2] = spin_[3] = 0;
		built_ = true;
	}

	void CarRenderer::draw(World& world, const CarVisual& v, float dt, bool lampsOn, CarView view) {
		if (!built_) return;
		pe::Mat4 bodyM = maths::move({ v.position.x, v.position.y, v.position.z }) * glm::mat4_cast(v.rotation);
		pe::Material& mat = world.colorMaterial();
		const pe::Texture& whiteTex = world.whiteTexture();
		mat.texture = &whiteTex;

		// Dirt tints the whole body toward mud brown.
		float d = v.dirt * 0.65f;
		pe::Color dirtTint = { (unsigned char)(255 * (1 - d) + 150 * d), (unsigned char)(255 * (1 - d) + 122 * d), (unsigned char)(255 * (1 - d) + 92 * d), 255 };
		mat.color = dirtTint;
		if (modelMode_) {
			// Imported body. From inside only the part below the window line is
			// drawn - the greenhouse is the (inside-out) procedural cabin below.
			mat.texture = &atlas_;
			renderer().draw((view == CarView::Interior ? modelLower_ : modelBody_).parts[0].mesh, bodyM * modelM_, mat);
			mat.texture = &whiteTex;
		}
		else renderer().draw(body_, bodyM, mat);
		if (view == CarView::Interior) {
			// From inside, show the cabin shell's inner faces (roof, pillars).
			renderer().setInsideOut(true);
			mat.color = pe::Color{ 150, 150, 155, 255 };
			world.setEmissive(0.35f);
			renderer().draw(cabin_, bodyM, mat);
			world.setEmissive(0.0f);
			renderer().setInsideOut(false);
			mat.color = dirtTint;
		}
		else if (!modelMode_) renderer().draw(cabin_, bodyM, mat);

		// Numbers on both doors.
		{
			mat.texture = &numberRT_.color();
			mat.doubleSided = true;
			for (float sx : { 1.0f, -1.0f }) {
				float nx = modelMode_ ? numberX_ : spec_.halfExtents.x, ny = modelMode_ ? numberY_ : spec_.halfExtents.y - 0.1f, nz = modelMode_ ? numberZ_ : -0.25f;
				pe::Mat4 m = maths::move({ sx * (nx + 0.012f), ny, nz }) * maths::size({ 1, 0.34f, sx > 0 ? -0.34f : 0.34f });
				renderer().draw(numberQuad_, bodyM * m, mat);
			}
			mat.doubleSided = false;
			mat.texture = &whiteTex;
		}

		// Wheels.
		mat.color = pe::Color{};
		for (int i = 0; i < 4; ++i) {
			if (v.wheelMissing & (1 << i)) continue;
			spin_[i] = std::fmod(spin_[i] + v.wheelSpinRate[i] * dt, 2 * maths::kPi);
			bool front = i < 2, left = (i % 2) == 0;
			pe::Vec3 mount = { left ? spec_.trackHalf : -spec_.trackHalf, spec_.mountY - v.wheelOffset[i], front ? spec_.frontAxleZ : spec_.rearAxleZ };
			pe::Mat4 m = maths::turnX(spin_[i]);
			if (front) m = maths::turnY(-v.steerAngle) * m;
			if (modelMode_) {
				// The imported wheel is a left one; turn it round for the right side.
				if (!left) m = m * maths::turnY(maths::kPi);
				m = m * maths::size({ modelWheelScale_, modelWheelScale_, modelWheelScale_ });
			}
			m = maths::move({ mount.x, mount.y, mount.z }) * m;
			if (modelMode_) {
				mat.texture = &atlas_;
				renderer().draw(modelWheel_.parts[0].mesh, bodyM * m, mat);
				mat.texture = &whiteTex;
			}
			else renderer().draw(wheel_, bodyM * m, mat);
		}

		// Lights: emissive when on; dark when broken. (An imported body has its own.)
		bool brakeOn = v.brake > 0.1f;
		if (!modelMode_) {
		world.setEmissive(1.0f);
		pe::Color lit = lampsOn ? pe::Color{ 255, 255, 255, 255 } : pe::Color{ 190, 190, 180, 255 };
		pe::Color broken = { 40, 40, 40, 255 };
		mat.color = (v.lightsBroken & 1) ? broken : lit;
		renderer().draw(headL_, bodyM, mat);
		mat.color = (v.lightsBroken & 2) ? broken : lit;
		renderer().draw(headR_, bodyM, mat);
		if (lampsOn) {
			mat.color = (v.lightsBroken & 4) ? broken : lit;
			renderer().draw(pod_, bodyM, mat);
		}
		mat.color = brakeOn ? pe::Color{ 255, 255, 255, 255 } : (lampsOn ? pe::Color{ 200, 120, 120, 255 } : pe::Color{ 120, 60, 60, 255 });
		renderer().draw(tail_, bodyM, mat);
		world.setEmissive(0.0f);
		}

		// Interior + crew (an imported body hides them behind opaque windows).
		mat.color = pe::Color{};
		world.setEmissive(view == CarView::Interior ? 0.15f : 0.0f); // the roof shades the cabin; keep it readable
		if (!modelMode_ || view == CarView::Interior) {
		renderer().draw(interior_, bodyM, mat);
		renderer().draw(crew_, bodyM, mat);
		{
			pe::Vec3 hub = hubLocal_;
			// +steer = right = clockwise for the driver; turns as far as the real wheel (1:1).
			float wheelAngle = v.steerInput * settings().wheelRotation * 0.5f * maths::kDegToRad;
			pe::Mat4 m = maths::turnX(kWheelTilt) * maths::turnZ(wheelAngle);
			m = maths::move({ hub.x, hub.y, hub.z }) * m;
			renderer().draw(steering_, bodyM * m, mat);
		}
		}
		world.setEmissive(0.0f);

		// Glass last (translucent). Skipped from inside so the view is clear.
		if (view == CarView::Exterior && !modelMode_) {
			mat.color = pe::Color{};
			renderer().draw(glass_, bodyM, mat);
		}
	}

	void CarRenderer::drawCluster(World& world, const CarVisual& v, const pe::Texture& tex) {
		if (!built_) return;
		pe::Mat4 bodyM = maths::move({ v.position.x, v.position.y, v.position.z }) * glm::mat4_cast(v.rotation);
		pe::Mat4 m = maths::turnX(-0.25f) * maths::size({ 0.36f, 0.18f, 1.0f });
		m = maths::move({ clusterLocal_.x, clusterLocal_.y, clusterLocal_.z }) * m;
		pe::Material& mat = world.colorMaterial();
		mat.texture = &tex;
		mat.color = pe::Color{};
		world.setEmissive(0.9f); // backlit gauges
		renderer().draw(clusterQuad_, bodyM * m, mat);
		world.setEmissive(0.0f);
		mat.texture = &world.whiteTexture();
	}
}