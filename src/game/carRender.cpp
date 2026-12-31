#include "game/carRender.h"
#include "game/carInterior.h"
#include "core/app.h"
#include "game/world.h"
#include "game/meshBuilder.h"
#include "core/ui.h"
#include "core/settings.h"
#include "core/anim.h"
#include "core/flat.h"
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

		bool isDark(pe::Color c) { return std::max({ c.r, c.g, c.b }) < 80; }
		Tex pickWheel(pe::Color c, pe::Vec3, pe::Vec3 n) {
			if (!isDark(c)) return Tex::Metal;
			return std::fabs(n.x) < 0.5f ? Tex::Tread : Tex::Plastic;   // the sidewall is plain rubber
		}
		// One material for a whole mesh.
		PickTex only(Tex t) { return [t](pe::Color, pe::Vec3, pe::Vec3) { return t; }; }
		bool same(pe::Color a, pe::Color b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

		pe::Color shade(pe::Color c, float k) {
			return { (unsigned char)std::clamp(c.r * k, 0.0f, 255.0f), (unsigned char)std::clamp(c.g * k, 0.0f, 255.0f), (unsigned char)std::clamp(c.b * k, 0.0f, 255.0f), c.a };
		}
	}

	namespace {
		pe::Color tinted(pe::Color c, pe::Color by) {
			return { (unsigned char)(c.r * by.r / 255), (unsigned char)(c.g * by.g / 255), (unsigned char)(c.b * by.b / 255), (unsigned char)(c.a * by.a / 255) };
		}
	}

	void CarRenderer::unload() {
		if (!built_) return;
		modelMode_ = false;
		for (pe::Model* m : { &modelBody_, &modelLower_, &modelWheel_ }) m->destroy();
		for (TexturedMesh* m : { &body_, &cabin_, &glass_, &wheel_, &interior_, &crew_, &steering_, &lit_, &headL_, &headR_, &pod_, &tail_,
			&heads_[0], &heads_[1], &limb_, &gearLever_, &handbrake_, &bookPage_, &cracks_[0], &cracks_[1], &cracks_[2] }) m->destroy();
		restBody_.clear();
		restLower_.clear();
		for (pe::Mesh* m : { &numberQuad_, &clusterQuad_ }) m->destroy();
		numberRT_.destroy();
		built_ = false;
	}

	bool CarRenderer::loadDentable(const std::string& path, pe::Model& model, std::vector<pe::MeshData>& rest) {
		pe::ModelData data;
		rest.clear();
		if (!pe::loadModelData(path, data)) return false;
		// Enough vertices to take a dent; the empty parts are left out, as create() would.
		std::erase_if(data.parts, [](const pe::ModelData::Part& p) { return p.mesh.vertices.empty() || p.mesh.indices.empty(); });
		for (auto& p : data.parts) {
			subdivide(p.mesh, modelM_, 0.22f);
			// Both headlights are one part: the left one's triangles first, so they can go out one by one.
			if (p.material >= (int)data.materials.size() || data.materials[p.material].name != "Headlights") continue;
			std::vector<uint32_t> left, right;
			for (size_t i = 0; i + 2 < p.mesh.indices.size(); i += 3) {
				const uint32_t* t = &p.mesh.indices[i];
				pe::Vec3 sum{ 0.0f };
				for (int k = 0; k < 3; ++k) sum += maths::at(modelM_, p.mesh.vertices[t[k]].position);
				auto& side = sum.x > 0.0f ? left : right;
				side.insert(side.end(), t, t + 3);
			}
			(&model == &modelBody_ ? leftHeadlight_ : leftHeadlightLower_) = (int)left.size();
			left.insert(left.end(), right.begin(), right.end());
			p.mesh.indices = std::move(left);
		}
		if (!model.create(data) || model.parts.size() != data.parts.size()) return false;
		for (auto& p : data.parts) rest.push_back(std::move(p.mesh));
		return true;
	}

	void CarRenderer::applyDents(const CarDents& dents, Bodywork which) {
		CarDents& now = dents_[(int)which];
		if (dents == now) return;
		// A long scrape dents a little every frame: those wait for a few to add up.
		int change = 0;
		for (int i = 0; i < dent::Count; ++i) change = std::max(change, std::abs((int)dents.zone[i] - (int)now.zone[i]));
		const auto time = std::chrono::steady_clock::now();
		if (change < 16 && time - shapedAt_[(int)which] < std::chrono::milliseconds(200)) return;
		shapedAt_[(int)which] = time;
		now = dents;
		const pe::Vec3 half = spec_.halfExtents;
		const auto model = [&](pe::Model& m, const std::vector<pe::MeshData>& rest) {
			pe::MeshData bent;
			for (size_t i = 0; i < rest.size() && i < m.parts.size(); ++i) {
				deform(rest[i], bent, dents, modelM_, half);
				m.parts[i].mesh.stream(bent);
			}
		};
		switch (which) {
		case Bodywork::Model: model(modelBody_, restBody_); break;
		case Bodywork::ModelLower: model(modelLower_, restLower_); break;
		case Bodywork::Built: for (TexturedMesh* m : { &body_, &glass_, &headL_, &headR_, &pod_, &tail_ }) m->dent(dents, half); break;
		case Bodywork::Cabin: cabin_.dent(dents, half); break;
		case Bodywork::Cracks: for (TexturedMesh& m : cracks_) m.dent(dents, half); break;
		default: break;
		}
	}

	void CarRenderer::build(const CarSpec& spec) {
		unload();
		spec_ = spec;
		const float W = spec.halfExtents.x, Hh = spec.halfExtents.y, Lz = spec.halfExtents.z;
		const pe::Color bodyC = spec.bodyColor, stripe = spec.stripeColor, accent = spec.accentColor;
		const pe::Color black = { 28, 28, 32, 255 }, glassC = { 40, 55, 70, 150 };
		MeshBuilder body, glass, crew, wheel, hl, hr, pod, tail;
		MeshBuilder heads[2], bookPage;
		CabinMeshes cockpit;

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
			if (in && fileExists(base + "_body.glb")) {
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
					if (loadDentable(base + "_body.glb", modelBody_, restBody_) && loadDentable(base + "_lower.glb", modelLower_, restLower_)
						&& pe::loadModel(base + "_wheel.glb", modelWheel_)) {
						modelNumber_ = j.value("number", false);
						modelMode_ = true;
						modelWheelScale_ = sy;
						belt = Y(f("belt"));
						roofY = Y(f("roofY"));
						cabFront = Z(f("cabFront"));
						cabBack = Z(f("cabBack"));
						sh.roofH = roofY - belt;
						sh.frontSlope = std::max(0.3f, cabFront - Z(f("roofFront")));
						sh.rearSlope = std::max(0.3f, Z(f("roofBack")) - cabBack);
						const char* lampKeys[] = { "headlight", "taillight", "lamps" };
						for (int i = 0; i < 3; ++i) {
							modelLamps_[i] = {};
							if (j.contains(lampKeys[i])) { const auto at = j[lampKeys[i]].get<std::vector<float>>(); modelLamps_[i] = maths::at(modelM_, pe::Vec3{ at.at(0), at.at(1), at.at(2) }); }
						}
						numberX_ = f("width") * 0.5f * sx;
						numberY_ = belt - 0.3f;
						numberZ_ = Z(0.0f) - 0.3f;
					}
					else {
						log::warn("car model %s: could not load", spec.model.c_str());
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
		pe::Color trim = { 62, 62, 68, 255 };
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
		cabin_.build(cabin.data, only(Tex::Paint), 1.0f, true);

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
		roundLights_ = sh.roundLights;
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
		lamp_ = { sh.quadLights ? 0.53f : sh.roundLights ? W * 0.62f : 0.55f, lightY, Lz + 0.03f };
		float podY = sh.bullbar ? lightY + 0.05f : lightY + 0.16f, podZ = sh.bullbar ? Lz + 0.17f : Lz + 0.07f;
		for (int i = 0; i < 4; ++i) {
			float x = -0.45f + i * 0.3f;
			discZ(pod, { x, podY, podZ + 0.01f }, 0.1f, pe::Color{ 255, 248, 220, 255 });
		}
		podAt_ = { 0, podY, podZ + 0.03f };
		tailAt_ = { W * 0.72f, belt - 0.3f, -Lz - 0.02f };
		// An imported body has its own.
		if (modelMode_) {
			if (modelLamps_[0].x > 0) lamp_ = modelLamps_[0] + pe::Vec3{ 0, 0, 0.05f };
			if (modelLamps_[1].x > 0) tailAt_ = modelLamps_[1];
			podAt_ = modelLamps_[2].z > 0 ? modelLamps_[2] + pe::Vec3{ 0, 0, 0.05f } : lamp_ * pe::Vec3{ 0, 1, 1 };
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
		const float clusterHalfH = 0.09f;
		hubLocal_ = { 0.38f, eyeY - 0.30f, std::min(eyeZ + 0.46f, cabFront - 0.17f) };
		clusterLocal_ = { 0.38f, eyeY - 0.275f, hubLocal_.z + 0.16f };
		clusterLocal_.y = std::min(clusterLocal_.y, screenY(clusterLocal_.z) - clusterHalfH - 0.035f); // under the glass
		const float dashTop = std::min(eyeY - 0.22f, belt + 0.03f);
		const float dashBack = clusterLocal_.z + 0.03f, dashFront = std::max(cabFront - 0.01f, dashBack + 0.1f);
		buildCabin(spec, { W, belt, roofY, floorY, seatTop, eyeY, eyeZ, cabFront, cabBack, sh.frontSlope, sh.rearSlope, sh.roofInset,
			dashTop, dashBack, dashFront, hubLocal_, clusterLocal_ }, cockpit, crew);
		gearPivot_ = cockpit.gearPivot;
		handbrakePivot_ = cockpit.handbrakePivot;
		gearKnob_ = cockpit.gearKnob;
		handGrip_ = cockpit.handGrip;
		wheelRadius_ = cockpit.wheelRadius;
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
				outwardQuad(heads[seat], a, b, top, top, h, helmet);
				outwardQuad(heads[seat], a, b, bot, bot, h, helmet);
			}
			neck_[seat] = { sx, hc - r, hzc };
			suit_[seat] = suit;
			shoulderY_ = shoulder - 0.03f;
			heads[seat].box({ sx, hc - 0.01f, hzc + 0.115f }, { 0.09f, 0.04f, 0.02f }, pe::Color{ 20, 20, 25, 255 }); // visor
			if (seat == 1) crew.box({ sx, seatTop + 0.16f, eyeZ + 0.1f }, { 0.1f, 0.01f, 0.07f }, pe::Color{ 250, 250, 240, 255 }); // pace-note book
			if (seat == 1) {
				bookSpine_ = { sx, seatTop + 0.173f, eyeZ + 0.1f };
				bookPage.box(bookSpine_ + pe::Vec3{ -0.05f, 0, 0 }, { 0.047f, 0.0015f, 0.065f }, pe::Color{ 255, 255, 250, 255 });
			}
		}
		body_.build(body.data, [](pe::Color c, pe::Vec3, pe::Vec3) { return isDark(c) ? Tex::Plastic : Tex::Paint; }, 1.0f, true);
		glass_.build(glass.data, only(Tex::Glass), 1.0f, true);
		wheel_.build(wheel.data, pickWheel);
		interior_.build(cockpit.solid.data, cockpit.pick);
		lit_.build(cockpit.lit.data, only(Tex::Plastic));
		// Helmets are painted; suits and harnesses are cloth.
		crew_.build(crew.data, [&](pe::Color, pe::Vec3 p, pe::Vec3) { return p.y > eyeY - 0.18f ? Tex::Paint : Tex::Fabric; });
		steering_.build(cockpit.steer.data, cockpit.pick);
		for (int i = 0; i < 2; ++i) heads_[i].build(heads[i].data, only(Tex::Paint));
		gearLever_.build(cockpit.gearLever.data, cockpit.pick);
		handbrake_.build(cockpit.handbrake.data, cockpit.pick);
		bookPage_.build(bookPage.data, only(Tex::Plastic));
		limb_.build(pe::MeshData::cube(pe::Vec3(1.0f)), only(Tex::Fabric), 0.3f);
		belt_ = belt;
		seatZ_ = eyeZ;
		cowl_ = { 0, belt + 0.07f, cabFront - 0.01f };
		glassUp_ = { 0, roofY - belt - 0.05f, -sh.frontSlope };
		lastVelocity_ = {}; leanSide_ = leanFront_ = pull_ = wiper_ = brakeGlow_ = 0;
		lastGear_ = 1; shift_ = page_ = 1; leverOff_ = 0;
		headL_.build(hl.data, only(Tex::Lens), 1.0f, true); headR_.build(hr.data, only(Tex::Lens), 1.0f, true);
		pod_.build(pod.data, only(Tex::Lens), 1.0f, true); tail_.build(tail.data, only(Tex::Lens), 1.0f, true);

		// Cracks: rays and rings round a few points of the windscreen.
		{
			const pe::Vec3 up = glassUp_, out = maths::unit(pe::Vec3{ 0, -up.z, up.y }) * 0.014f;
			const float height = std::max(0.2f, glm::length(up));
			const pe::Vec2 centres[3] = { { -0.28f, 0.45f }, { 0.34f, 0.6f }, { 0.02f, 0.3f } };
			unsigned seed = 77u + (unsigned)spec.number;
			const auto rnd = [&seed] { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / float(1 << 24); };
			for (int k = 0; k < 3; ++k) {
				MeshBuilder mb;
				// On the glass: x across, y metres up from the middle of this star.
				const auto on = [&](float x, float y) {
					const float t = std::clamp(centres[k].y + y / height, 0.03f, 0.95f);
					return cowl_ + pe::Vec3{ std::clamp(centres[k].x + x, -(W - 0.22f), W - 0.22f), 0, 0 } + up * t + out;
				};
				const auto line = [&](float x0, float y0, float x1, float y1, float thick) {
					const float len = std::max(1e-4f, std::hypot(x1 - x0, y1 - y0)), nx = -(y1 - y0) / len * thick, ny = (x1 - x0) / len * thick;
					mb.quad(on(x0 - nx, y0 - ny), on(x1 - nx, y1 - ny), on(x1 + nx, y1 + ny), on(x0 + nx, y0 + ny), pe::Color{ 225, 235, 240, 255 });
				};
				constexpr int rays = 9;
				float px[rays], py[rays];
				for (int i = 0; i < rays; ++i) {
					const float a = (i + rnd() * 0.7f) * 2 * maths::kPi / rays, r = 0.12f + rnd() * 0.22f;
					const float kink = a + (rnd() - 0.5f) * 0.5f;
					const float mx = std::cos(kink) * r * 0.5f, my = std::sin(kink) * r * 0.5f;
					line(0, 0, mx, my, 0.0028f);
					line(mx, my, std::cos(a) * r, std::sin(a) * r, 0.0018f);
					px[i] = mx; py[i] = my;
				}
				for (int i = 0; i < rays; ++i) if (rnd() < 0.75f) line(px[i], py[i], px[(i + 1) % rays], py[(i + 1) % rays], 0.0016f);
				cracks_[k].build(mb.data, only(Tex::Plastic), 1.0f, true);
			}
		}
		dents_.fill({});
		shapedAt_.fill({});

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

	void CarRenderer::moveCrew(const CarVisual& v, float dt) {
		if (dt <= 0.0f) return;
		clock_ += dt;
		// Heads are thrown the other way from what the car does.
		pe::Vec3 a = glm::inverse(v.rotation) * ((v.velocity - lastVelocity_) / dt);
		lastVelocity_ = v.velocity;
		if (glm::length(a) > 120.0f) a = {};   // put back on the road
		leanSide_ = anim::follow(leanSide_, std::clamp(a.x * 0.022f, -0.32f, 0.32f), 9.0f, dt);
		leanFront_ = anim::follow(leanFront_, std::clamp(-a.z * 0.018f, -0.22f, 0.22f), 9.0f, dt);
		if (v.gear != lastGear_) { lastGear_ = v.gear; shift_ = 0; }
		shift_ = std::min(1.0f, shift_ + dt / 0.4f);
		page_ = std::min(1.0f, page_ + dt / 0.55f);
		leverOff_ = v.shifterOff ? leverOff_ + dt : 0.0f;
		pull_ = anim::follow(pull_, v.handbrake ? 1.0f : 0.0f, 14.0f, dt);
		brakeGlow_ = anim::follow(brakeGlow_, v.brake > 0.1f ? 1.0f : 0.0f, 18.0f, dt);
	}

	// What moves inside: heads, arms, levers, the pace-note book and the wipers.
	void CarRenderer::drawCabin(World& world, const CarVisual& v, const pe::Mat4& body, pe::Material& mat, int viewerSeat) {
		const SurfaceTextures& tex = world.textures();
		const auto about = [](pe::Vec3 pivot, const pe::Mat4& turn) { return maths::move(pivot) * turn * maths::move(-pivot); };
		const auto limb = [&](pe::Vec3 a, pe::Vec3 b, float thick, pe::Color c) {
			const pe::Vec3 d = b - a;
			mat.color = c;
			limb_.draw(tex, body * maths::move((a + b) * 0.5f) * maths::turnY(std::atan2(d.x, d.z)) * maths::turnX(std::atan2(-d.y, std::sqrt(d.x * d.x + d.z * d.z))) * maths::size({ thick, thick, glm::length(d) }), mat);
		};
		const pe::Color glove = { 40, 40, 44, 255 };
		// Shoulder to hand by way of an elbow hanging out and down.
		const auto arm = [&](int seat, float side, pe::Vec3 hand) {
			const float x = seat == 0 ? 0.38f : -0.38f;
			const pe::Vec3 shoulder = { x + side * 0.17f, shoulderY_, seatZ_ - 0.24f };
			const pe::Vec3 elbow = (shoulder + hand) * 0.5f + pe::Vec3{ side * 0.06f, -0.11f, 0 };
			limb(shoulder, elbow, 0.085f, suit_[seat]);
			limb(elbow, hand, 0.07f, suit_[seat]);
			limb(hand - pe::Vec3{ 0, 0.005f, 0.035f }, hand + pe::Vec3{ 0, 0.005f, 0.035f }, 0.075f, glove);
		};

		// Levers. The gear lever sits forward in odd gears, back in even ones.
		const float push = std::sin(shift_ * maths::kPi), gate = v.gear == 0 ? 0.0f : (v.gear % 2) ? 0.16f : -0.16f;
		const pe::Mat4 gearTurn = maths::turnX(gate * (1.0f - push) + 0.3f * push * (gate < 0 ? -1.0f : 1.0f));
		const pe::Mat4 brakeTurn = maths::turnX(-0.45f * pull_);
		mat.color = pe::Color{};
		if (!v.shifterOff) gearLever_.draw(tex, body * about(gearPivot_, gearTurn), mat);
		handbrake_.draw(tex, body * about(handbrakePivot_, brakeTurn), mat);

		// Heads: thrown about by the car, the driver's turned into the corner, the
		// co-driver's going between the book and the road.
		const float glance = 0.32f * (0.5f + 0.5f * std::sin(clock_ * 0.9f)) + 0.2f * (1.0f - page_);
		for (int seat = 0; seat < 2; ++seat) {
			if (seat == viewerSeat) continue;
			const pe::Mat4 turn = maths::turnZ(leanSide_) * maths::turnX(leanFront_ + (seat == 1 ? glance : 0.0f)) * maths::turnY(seat == 0 ? -v.steerAngle * 0.7f : 0.0f);
			heads_[seat].draw(tex, body * about(neck_[seat], turn), mat);
		}

		// The driver's hands go round with the wheel until an arm would hide the dials, then it
		// slides through them. The right one leaves it for the levers.
		const float wheelAngle = v.steerInput * settings().wheelRotation * 0.5f * maths::kDegToRad, held = std::clamp(wheelAngle, -0.7f, 0.7f);
		const pe::Mat4 rim = maths::move(hubLocal_) * maths::turnX(kWheelTilt) * maths::turnZ(held);
		arm(0, 1.0f, maths::at(rim, { wheelRadius_, 0.03f, -0.02f }));
		pe::Vec3 right = maths::at(rim, { -wheelRadius_, 0.03f, -0.02f });
		if (!v.shifterOff) right = glm::mix(right, maths::at(maths::move(gearPivot_) * gearTurn, gearKnob_), anim::smooth(push * 1.4f));
		right = glm::mix(right, maths::at(maths::move(handbrakePivot_) * brakeTurn, handGrip_), anim::smooth(pull_));
		// A lever that has come off is held up to be looked at, then dropped on the tunnel.
		if (v.shifterOff) {
			mat.color = pe::Color{};
			if (leverOff_ < 2.0f) {
				right = { 0.16f, shoulderY_ + 0.05f, seatZ_ + 0.4f };
				gearLever_.draw(tex, body * maths::move(right) * maths::turnZ(0.35f * std::sin(leverOff_ * 9.0f)) * maths::move(-(gearPivot_ + gearKnob_)), mat);
			}
			else gearLever_.draw(tex, body * maths::move(gearPivot_ + pe::Vec3{ -0.04f, 0.03f, 0.0f }) * maths::turnX(-maths::kPi * 0.5f) * maths::move(-gearPivot_), mat);
		}
		arm(0, -1.0f, right);

		// The co-driver holds the book and turns a page for every call.
		const float flip = anim::smooth(page_);
		mat.color = pe::Color{};
		if (page_ < 1.0f) bookPage_.draw(tex, body * about(bookSpine_, maths::turnZ(-maths::kPi * flip)), mat);
		arm(1, 1.0f, bookSpine_ + pe::Vec3{ 0.1f, 0, -0.03f });
		arm(1, -1.0f, bookSpine_ + pe::Vec3{ -0.1f, 0.12f * std::sin(flip * maths::kPi), -0.03f });

		// Wipers, going while it rains or snows and finishing their stroke after.
		const bool wet = world.env().precipitation;
		const float stroke = 0.5f - 0.5f * std::cos(wiper_), angle = 0.06f + 1.55f * stroke;
		const pe::Vec3 up = maths::unit(glassUp_), out = { 0, -up.z * 0.02f, up.y * 0.02f };
		const float reach = std::min(0.5f, glm::length(glassUp_) * 0.82f);
		if (wet || stroke > 0.001f) for (float x : { 0.08f, -0.55f }) {
			const pe::Vec3 base = cowl_ + pe::Vec3{ x, 0, 0 } + out;
			const pe::Vec3 way = pe::Vec3{ 1, 0, 0 } * std::cos(angle) + up * std::sin(angle);
			limb(base, base + way * reach, 0.012f, pe::Color{ 20, 20, 22, 255 });
		}
		mat.color = pe::Color{};
	}

	CarLights CarRenderer::lights(const CarVisual& v) const {
		const pe::Mat4 rot = glm::mat4_cast(v.rotation);
		CarLights l;
		l.right = maths::at(rot, pe::Vec3{ -1, 0, 0 });
		l.ahead = maths::unit(maths::at(rot, pe::Vec3{ 0, -0.07f, 1 }));   // dipped
		l.up = glm::cross(l.right, l.ahead);
		const auto lamp = [&](pe::Vec3 local, int broken, float strength, Beam beam) {
			return CarLights::Lamp{ v.position + maths::at(rot, dentedPoint(local, v.dents, spec_.halfExtents)), (v.lightsBroken & broken) ? 0.0f : strength, beam };
		};
		const Beam head = roundLights_ ? Beam::Round : Beam::Square;
		l.lamps = { lamp(lamp_, 1, 0.7f, head), lamp({ -lamp_.x, lamp_.y, lamp_.z }, 2, 0.7f, head),
			lamp(podAt_, 4, 0.55f, Beam::Spot), lamp({ 0, tailAt_.y, tailAt_.z - 0.1f }, 0, 0.05f + 0.13f * brakeGlow_, Beam::Tail) };
		return l;
	}

	void CarRenderer::drawGlow(World& world, const CarVisual& v, const pe::Camera& cam) {
		if (!built_) return;
		const pe::Mat4 body = maths::move(v.position) * glm::mat4_cast(v.rotation);
		const pe::Vec3 ahead = maths::at(glm::mat4_cast(v.rotation), pe::Vec3{ 0, 0, 1 });
		const pe::Vec3 right = maths::unit(glm::cross(cam.target - cam.position, cam.up)), up(0, 1, 0);
		const auto shine = [&](pe::Vec3 local, float facing, float size, pe::Color c, float strength) {
			pe::Vec3 p = maths::at(body, dentedPoint(local, v.dents, spec_.halfExtents));
			const pe::Vec3 to = maths::unit(cam.position - p);
			strength *= anim::unit(glm::dot(to, ahead) * facing * 1.6f);
			if (strength < 0.01f) return;
			p += to * 0.3f;   // clear of the bodywork
			c.a = (unsigned char)(255 * anim::unit(strength));
			const pe::Vec3 x = right * size, y = up * size;
			flat::quad(p - x - y, p + x - y, p + x + y, p - x + y, c);
		};
		const float lamps = std::min(1.0f, world.env().lampIntensity);
		for (float side : { 1.0f, -1.0f }) {
			shine({ side * tailAt_.x, tailAt_.y, tailAt_.z }, -1.0f, 0.2f + 0.16f * brakeGlow_, { 255, 40, 25, 255 }, 0.35f * lamps + 0.65f * brakeGlow_);
			if (!(v.lightsBroken & (side > 0 ? 1 : 2))) shine({ side * lamp_.x, lamp_.y, lamp_.z }, 1.0f, 0.24f, { 255, 244, 214, 255 }, 0.6f * lamps);
		}
		flat::draw(&world.particleTexture(), true, false);
	}

	// Its lamps light up, or go dark when they are broken.
	void CarRenderer::drawModel(World& world, pe::Model& model, const pe::Mat4& m, const CarVisual& v, bool lampsOn, pe::Color tint) {
		for (const pe::Model::Part& part : model.parts) {
			pe::Material& mat = model.materials[part.material];
			mat.shader = &world.shader();
			pe::Color c = tint;
			float glow = 0.0f;
			if (mat.name == "Taillights") glow = 0.3f * (lampsOn ? 1.0f : 0.0f) + 0.7f * brakeGlow_;
			else if (mat.name == "Headlights" || mat.name == "Lamp") {
				const int out = mat.name == "Lamp" ? v.lightsBroken & 4 : v.lightsBroken & 3;
				if (out == 1 || out == 2) {
					// One of the two: each in its own state.
					const int left = &model == &modelBody_ ? leftHeadlight_ : leftHeadlightLower_, all = (int)(&model == &modelBody_ ? restBody_ : restLower_)[&part - model.parts.data()].indices.size();
					for (int side : { 1, 2 }) {
						const bool dark = out == side;
						pe::Material one = mat;
						one.color = dark ? pe::Color{ 45, 45, 45, 255 } : tinted(mat.color, c);
						if (!dark && lampsOn) { world.setEmissive(1.0f); world.setGlow(1.0f); }
						renderer().drawPart(part.mesh, side == 1 ? 0 : left, side == 1 ? left : all - left, m, one);
						world.setEmissive(0.0f);
						world.setGlow(0.0f);
					}
					continue;
				}
				if (out) c = { 45, 45, 45, 255 };
				else if (lampsOn) glow = 1.0f;
			}
			if (glow > 0.0f) { world.setEmissive(glow); world.setGlow(glow); }
			// Glass mirrors the most, paint much, tyres and rims a little.
			world.setGloss(&model == &modelWheel_ ? 0.15f : mat.color.a < 255 ? 1.0f : 0.6f);
			renderer().draw(part.mesh, m, mat, c);
			world.setGloss(0.0f);
			if (glow > 0.0f) { world.setEmissive(0.0f); world.setGlow(0.0f); }
		}
	}

	void CarRenderer::draw(World& world, const CarVisual& v, float dt, bool lampsOn, CarView view, int viewerSeat) {
		if (!built_) return;
		moveCrew(v, dt);
		// Only what is about to be drawn: reshaping takes a moment.
		const float shattered = std::max(v.dents.front(), v.dents.at(dent::Roof) * 1.5f);   // the windscreen
		if (!modelMode_) applyDents(v.dents, Bodywork::Built);
		else applyDents(v.dents, view == CarView::Interior ? Bodywork::ModelLower : Bodywork::Model);
		if (!modelMode_ || view == CarView::Interior) applyDents(v.dents, Bodywork::Cabin);
		if (shattered > 0.25f) applyDents(v.dents, Bodywork::Cracks);
		if (dt > 0.0f) {
			const bool wet = world.env().precipitation;
			if (wet || std::fmod(wiper_, 2 * maths::kPi) > 0.1f) wiper_ = std::fmod(wiper_ + dt * 5.0f, 2 * maths::kPi);
			else wiper_ = 0;
		}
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
			// From outside the crew show through its glass, so they come first.
			if (view == CarView::Exterior) {
				mat.color = pe::Color{};
				crew_.draw(world.textures(), bodyM, mat);
				drawCabin(world, v, bodyM, mat, viewerSeat);
			}
			drawModel(world, view == CarView::Interior ? modelLower_ : modelBody_, bodyM * modelM_, v, lampsOn, dirtTint);
			mat.color = dirtTint;
		}
		else {
			world.setGloss(0.6f);
			body_.draw(world.textures(), bodyM, mat);
			world.setGloss(0.0f);
		}
		if (view == CarView::Interior) {
			// From inside, show the cabin shell's inner faces (roof, pillars).
			renderer().setInsideOut(true);
			mat.color = pe::Color{ 150, 150, 155, 255 };
			world.setEmissive(0.35f);
			const Tex lining = Tex::Fabric;
			cabin_.draw(world.textures(), bodyM, mat, &lining);
			world.setEmissive(0.0f);
			renderer().setInsideOut(false);
			mat.color = dirtTint;
		}
		else if (!modelMode_) cabin_.draw(world.textures(), bodyM, mat);

		// Numbers on both doors.
		if (!modelMode_ || !modelNumber_) {
			mat.texture = &numberRT_.color();
			mat.doubleSided = true;
			for (float sx : { 1.0f, -1.0f }) {
				float nx = modelMode_ ? numberX_ : spec_.halfExtents.x, ny = modelMode_ ? numberY_ : spec_.halfExtents.y - 0.1f, nz = modelMode_ ? numberZ_ : -0.25f;
				const pe::Vec3 at = dentedPoint({ sx * (nx + 0.012f), ny, nz }, v.dents, spec_.halfExtents);
				pe::Mat4 m = maths::move(at) * maths::size({ 1, 0.34f, sx > 0 ? -0.34f : 0.34f });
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
			const int corner[4] = { dent::FrontLeft, dent::FrontRight, dent::RearLeft, dent::RearRight };
			const float bent = std::max(0.0f, v.dents.at(corner[i]) - 0.3f);
			if (modelMode_) {
				// The imported wheel is a left one; turn it round for the right side.
				if (!left) m = m * maths::turnY(maths::kPi);
				m = m * maths::size({ modelWheelScale_, modelWheelScale_, modelWheelScale_ });
			}
			// Camber, and toe at the back; the front also steers.
			m = maths::turnZ((left ? 1.0f : -1.0f) * bent * 0.22f) * m;
			if (front) m = maths::turnY(-v.steerAngle) * m;
			m = maths::move({ mount.x, mount.y, mount.z }) * m;
			if (modelMode_) {
				drawModel(world, modelWheel_, bodyM * m, v, false, pe::Color{});
			}
			else wheel_.draw(world.textures(), bodyM * m, mat);
		}

		// Lights: emissive when on; dark when broken. (An imported body has its own.)
		bool brakeOn = v.brake > 0.1f;
		if (!modelMode_) {
		world.setEmissive(1.0f);
		pe::Color lit = lampsOn ? pe::Color{ 255, 255, 255, 255 } : pe::Color{ 190, 190, 180, 255 };
		pe::Color broken = { 40, 40, 40, 255 };
		mat.color = (v.lightsBroken & 1) ? broken : lit;
		headL_.draw(world.textures(), bodyM, mat);
		mat.color = (v.lightsBroken & 2) ? broken : lit;
		headR_.draw(world.textures(), bodyM, mat);
		if (lampsOn) {
			mat.color = (v.lightsBroken & 4) ? broken : lit;
			pod_.draw(world.textures(), bodyM, mat);
		}
		mat.color = brakeOn ? pe::Color{ 255, 255, 255, 255 } : (lampsOn ? pe::Color{ 200, 120, 120, 255 } : pe::Color{ 120, 60, 60, 255 });
		tail_.draw(world.textures(), bodyM, mat);
		world.setEmissive(0.0f);
		}

		// Interior + crew (an imported body has its own seats, and its crew are drawn already).
		mat.color = pe::Color{};
		world.setEmissive(view == CarView::Interior ? 0.15f : 0.0f); // the roof shades the cabin; keep it readable
		if (!modelMode_ || view == CarView::Interior) {
		interior_.draw(world.textures(), bodyM, mat);
		world.setEmissive(0.9f);
		lit_.draw(world.textures(), bodyM, mat);
		world.setEmissive(view == CarView::Interior ? 0.15f : 0.0f);
		crew_.draw(world.textures(), bodyM, mat);
		{
			pe::Vec3 hub = hubLocal_;
			// +steer = right = clockwise for the driver; turns as far as the real wheel (1:1).
			float wheelAngle = v.steerInput * settings().wheelRotation * 0.5f * maths::kDegToRad;
			pe::Mat4 m = maths::turnX(kWheelTilt) * maths::turnZ(wheelAngle);
			m = maths::move({ hub.x, hub.y, hub.z }) * m;
			steering_.draw(world.textures(), bodyM * m, mat);
			drawCabin(world, v, bodyM, mat, viewerSeat);
		}
		}
		world.setEmissive(0.0f);

		// A cracked windscreen, seen from either side.
		if (shattered > 0.25f) {
			mat.color = pe::Color{};
			mat.doubleSided = true;
			world.setEmissive(0.45f);
			for (int k = 0; k < 3; ++k) if (shattered > 0.25f + 0.28f * k) cracks_[k].draw(world.textures(), bodyM, mat);
			world.setEmissive(0.0f);
			mat.doubleSided = false;
		}

		// Glass last (translucent). Skipped from inside so the view is clear.
		if (view == CarView::Exterior && !modelMode_) {
			mat.color = pe::Color{};
			world.setGloss(1.0f);
			glass_.draw(world.textures(), bodyM, mat);
			world.setGloss(0.0f);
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