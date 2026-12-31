#include "game/wiring.h"
#include <algorithm>
#include <cmath>

namespace rally {
	namespace {
		unsigned rngState = 0x51ed270bu;
		float rnd() { rngState = rngState * 1664525u + 1013904223u; return (rngState >> 8) / float(1 << 24); }

		// Feed `in` passed through one part.
		Feed through(const CarCondition& c, const std::string& id, Feed in) {
			const int i = partIndex(id);
			const PartDef& d = partDefs()[i];
			const PartState& p = c.parts[i];
			if (!p.installed || p.condition <= 0.0f || p.fault == FaultBroken || p.fault == FaultShort) in.open = true;
			if (p.fault == FaultCorroded) in.volts *= p.condition;
			if (p.cut > 0.0f) in.cut = true;
			return in;
		}

		// Can let go over bumps: a loose plug or terminal, or a part on its way out.
		bool flaky(const CarCondition& c, int i) {
			const PartDef& d = partDefs()[i];
			const PartState& p = c.parts[i];
			if (!p.installed) return false;
			if (p.fault == FaultLoose || (d.wire && p.boltsTight < d.bolts)) return true;
			return (d.id == "relay_ign" || d.id == "relay_pump" || d.id == "crank_sensor") && p.condition < 0.3f;
		}

		void damage(CarCondition& c, int i, int fault) {
			PartState& p = c.parts[i];
			if (!p.installed || p.fault == FaultBroken || p.fault == FaultShort) return;
			p.fault = fault;
			p.condition = fault == FaultCorroded ? 0.35f + 0.4f * rnd() : fault == FaultLoose ? 0.5f : 0.0f;
		}

		// The fuse that protects a wire ("" for none).
		std::string fuseFor(const PartDef& d) {
			if (d.id.rfind("wire_coil", 0) == 0) return "fuse_ign";
			if (d.id.rfind("wire_inj", 0) == 0) return "fuse_inj";
			if (d.id.rfind("wire_light", 0) == 0) return "fuse_lights";
			if (d.id == "wire_ecu" || d.id == "wire_crank") return "fuse_ecu";
			if (d.id == "wire_pump") return "fuse_pump";
			if (d.id == "wire_earth") return "";
			return "fuse_main";
		}
	}

	Electrics solveWiring(const CarCondition& c, int cylinders) {
		Electrics e;
		Feed earth = through(c, "wire_earth", {});
		if (!c.part("battery").installed) earth.open = true;
		const PartState& strap = c.part("wire_earth");
		if (strap.boltsTight < 1) earth.volts *= 0.6f;

		const Feed main = through(c, "wire_main", through(c, "fuse_main", earth));
		const Feed ignition = through(c, "relay_ign", main);

		e.computer = through(c, "ecu", through(c, "wire_ecu", through(c, "fuse_ecu", ignition)));
		e.ecu = through(c, "wire_crank", through(c, "crank_sensor", e.computer));
		e.pump = through(c, "fuel_pump", through(c, "wire_pump", through(c, "relay_pump", through(c, "fuse_pump", main))));
		e.charge = through(c, "wire_charge", main);
		const Feed lamps = through(c, "fuse_lights", main);
		e.lights[0] = through(c, "wire_light_l", lamps);
		e.lights[1] = through(c, "wire_light_r", lamps);

		const Feed coils = through(c, "fuse_ign", ignition), injectors = through(c, "fuse_inj", ignition);
		for (int i = 0; i < std::min(cylinders, kMaxCylinders); ++i) {
			const std::string n = std::to_string(i + 1);
			e.coil[i] = through(c, "wire_coil_" + n, coils);
			e.injector[i] = through(c, "wire_inj_" + n, injectors);
		}
		return e;
	}

	void stressWiring(CarCondition& c, int cylinders, float dt, float km, float shake, bool powered, std::vector<std::string>& msgs) {
		const auto& defs = partDefs();
		for (int i = 0; i < (int)defs.size(); ++i) {
			const PartDef& d = defs[i];
			PartState& p = c.parts[i];
			if (d.cyl >= cylinders) continue;
			p.cut = std::max(0.0f, p.cut - dt);
			if (flaky(c, i) && p.cut <= 0.0f && rnd() < shake * 0.25f * dt) p.cut = 0.05f + 0.5f * rnd();
			if (!d.wire || !p.installed) continue;

			// Vibration, grit and water. Mostly loosening or corrosion.
			if (km > 0.0f && rnd() < km * 0.0012f * (0.5f + shake)) {
				const float what = rnd();
				damage(c, i, what < 0.45f ? FaultLoose : what < 0.8f ? FaultCorroded : what < 0.92f ? FaultBroken : FaultShort);
			}
			// A chafed wire to earth takes its fuse with it, again and again
			// until the wire is mended.
			if (powered && p.fault == FaultShort) {
				const std::string fuse = fuseFor(d);
				if (fuse.empty()) continue;
				PartState& f = c.part(fuse);
				if (f.installed && f.condition > 0.0f) {
					f.condition = 0.0f;
					msgs.push_back("Something electrical just died");
				}
			}
		}
		auto wear = [&](const char* id, float amount) {
			PartState& p = c.part(id);
			if (p.installed) p.condition = std::clamp(p.condition - amount, 0.0f, 1.0f);
		};
		wear("fuel_pump", km / 1500.0f);
		wear("relay_ign", km / 2000.0f);
		wear("relay_pump", km / 2000.0f);
		wear("crank_sensor", km / 1800.0f + std::max(0.0f, c.engineTemp - 110.0f) * 0.00005f * dt);
	}

	void knockWiring(CarCondition& c, int cylinders, pe::Vec3 where, float severity) {
		const auto& defs = partDefs();
		for (int i = 0; i < (int)defs.size(); ++i) {
			const PartDef& d = defs[i];
			if (!d.wire || d.cyl >= cylinders) continue;
			// Wires at the end that was hit take most of it.
			const float near = where.z * d.where.z < 0.0f ? 1.0f : 0.25f;
			if (rnd() < severity * near * 0.25f) {
				const float what = rnd();
				damage(c, i, what < 0.6f ? FaultLoose : what < 0.85f ? FaultBroken : FaultShort);
			}
		}
	}
}
