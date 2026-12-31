#include "game/diagnostics.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rally {
	namespace {
		int count(int cylinders) { return std::clamp(cylinders, 1, kMaxCylinders); }
		float good(const CarCondition& c, int cylinder, int part) {
			const PartState& p = c.parts[cylPartIndex(cylinder, part)];
			return p.installed ? p.condition : 0.0f;
		}
		bool live(const Feed& f) { return !f.dead() && f.volts >= 0.7f; }

		// The link a part or wire takes its power from ("" for the battery).
		std::string feeds(const std::string& id) {
			static const char* kChain[][2] = {
				{ "wire_earth", "" }, { "fuse_main", "wire_earth" }, { "wire_main", "fuse_main" }, { "relay_ign", "wire_main" },
				{ "fuse_ecu", "relay_ign" }, { "wire_ecu", "fuse_ecu" }, { "ecu", "wire_ecu" }, { "crank_sensor", "ecu" }, { "wire_crank", "crank_sensor" },
				{ "fuse_pump", "wire_main" }, { "relay_pump", "fuse_pump" }, { "wire_pump", "relay_pump" }, { "fuel_pump", "wire_pump" },
				{ "fuse_lights", "wire_main" }, { "wire_light_l", "fuse_lights" }, { "wire_light_r", "fuse_lights" }, { "wire_charge", "wire_main" },
				{ "fuse_ign", "relay_ign" }, { "fuse_inj", "relay_ign" } };
			for (const auto& link : kChain) if (id == link[0]) return link[1];
			if (id.rfind("wire_coil_", 0) == 0) return "fuse_ign";
			if (id.rfind("wire_inj_", 0) == 0) return "fuse_inj";
			return "";
		}

		// Volts coming out of a link.
		float voltsAfter(const CarCondition& c, const std::string& id) {
			if (id.empty()) return c.part("battery").installed ? 12.6f * std::min(1.0f, 0.85f + 0.15f * c.fluids.battery) : 0.0f;
			const float in = voltsAfter(c, feeds(id));
			const PartState& p = c.part(id);
			if (!p.installed || p.condition <= 0.0f || p.fault == FaultBroken || p.fault == FaultShort) return 0.0f;
			return p.fault == FaultCorroded ? in * p.condition : in;
		}
	}

	void logCodes(CarCondition& c, const CarSpec& spec, const Electrics& e) {
		if (!live(e.computer)) return;       // no computer, nothing remembered
		auto note = [&](const std::string& code) {
			if (std::find(c.codes.begin(), c.codes.end(), code) == c.codes.end()) c.codes.push_back(code);
		};
		for (int i = 0; i < count(spec.cylinders); ++i) {
			const std::string n = std::to_string(i + 1);
			if (good(c, i, CylPlug) < 0.5f || good(c, i, CylCoil) < 0.35f || good(c, i, CylInjector) < 0.25f
				|| good(c, i, CylPiston) < 0.5f || good(c, i, CylValves) < 0.5f) note("P030" + n + "  Cylinder " + n + " misfire");
			if (!live(e.coil[i])) note("P035" + n + "  Ignition coil " + n + " circuit");
			if (!live(e.injector[i])) note("P020" + n + "  Injector " + n + " circuit");
		}
		if (e.ecu.dead()) note("P0335  Crank position sensor: no signal");
		if (e.pump.dead()) note("P0230  Fuel pump circuit");
		else if (e.pump.volts < 0.75f || c.health("fuel_pump") < 0.3f || c.fluids.fuel < 1.0f) note("P0087  Fuel pressure low");
		if (e.computer.volts < 0.99f) note("P0562  System voltage low");
		if (e.charge.dead() || c.health("alternator") < 0.15f) note("P0622  Charging circuit");
		if (c.engineTemp > 115.0f) note("P0217  Engine overheated");
		for (int i = 0; i < count(spec.cylinders); ++i)
			if (good(c, i, CylRod) < 0.3f) note("P0325  Knock detected");
	}

	std::vector<std::string> readCodes(const CarCondition& c, const CarSpec& spec) {
		if (!live(solveWiring(c, count(spec.cylinders)).computer)) return { "No response from the engine computer." };
		if (c.codes.empty()) return { "No fault codes stored." };
		return c.codes;
	}

	std::vector<std::string> compressionTest(const CarCondition& c, const CarSpec& spec) {
		std::vector<std::string> out;
		for (int i = 0; i < count(spec.cylinders); ++i) {
			const float piston = good(c, i, CylPiston), valves = good(c, i, CylValves);
			const bool sealed = piston > 0.0f && valves > 0.0f && c.part("cylinder_head").installed;
			float psi = sealed ? 180.0f * (0.2f + 0.8f * piston) * (0.2f + 0.8f * valves) : 0.0f;
			if (c.health("head_gasket") < 0.3f) psi *= 0.75f;
			char b[64];
			std::snprintf(b, sizeof b, "Cylinder %d:  %d psi", i + 1, (int)std::round(psi));
			out.push_back(b);
		}
		return out;
	}

	std::string plugLooks(const CarCondition& c, int cylinder) {
		const float plug = good(c, cylinder, CylPlug);
		if (plug <= 0.0f) return "no plug";
		if (good(c, cylinder, CylPiston) < 0.4f) return "oily and black";
		if (good(c, cylinder, CylCoil) < 0.35f) return "wet with fuel: no spark";
		if (good(c, cylinder, CylInjector) < 0.35f) return "bone white: running lean";
		if (plug < 0.5f) return "fouled and worn";
		return "light brown: healthy";
	}

	std::vector<std::string> readPlugs(const CarCondition& c, const CarSpec& spec) {
		std::vector<std::string> out;
		for (int i = 0; i < count(spec.cylinders); ++i) out.push_back("Plug " + std::to_string(i + 1) + ":  " + plugLooks(c, i));
		return out;
	}

	std::string meterReading(const CarCondition& c, int part) {
		const PartDef& d = partDefs()[part];
		const PartState& p = c.parts[part];
		if (d.id.rfind("coil_", 0) == 0 || d.id.rfind("injector_", 0) == 0) {
			const float h = p.installed ? p.condition : p.spareCondition;
			return h <= 0.02f ? "Winding: open circuit" : h < 0.35f ? "Winding: resistance out of range" : "Winding: resistance in spec";
		}
		if (!p.installed || (d.cat != PartCat::Electrics && !d.wire)) return "";
		if (d.id == "ecu") return p.condition > 0.0f ? "Computer answers" : "Computer is dead";
		char b[96];
		std::snprintf(b, sizeof b, "In %.1f V, out %.1f V", voltsAfter(c, feeds(d.id)), voltsAfter(c, d.id));
		std::string out = b;
		const bool loose = p.fault == FaultLoose || (d.wire && p.boltsTight < d.bolts);
		const bool tired = (d.id == "relay_ign" || d.id == "relay_pump" || d.id == "crank_sensor") && p.condition < 0.3f;
		if (loose || tired) out += " - jumps when wiggled";
		return out;
	}

	bool isElectronic(const PartDef& d) {
		return d.id.rfind("coil_", 0) == 0 || d.id.rfind("injector_", 0) == 0 || d.id.rfind("relay_", 0) == 0
			|| d.id == "ecu" || d.id == "crank_sensor" || d.id == "fuel_pump";
	}

	bool canSee(const CarCondition& c, int part, std::string* why) {
		const PartDef& d = partDefs()[part];
		if (!c.parts[part].installed) return true;       // it's in your hand
		if (isElectronic(d)) { if (why) *why = "Can't tell by eye - use the meter."; return false; }
		const bool inside = d.id.rfind("valves_", 0) == 0 || d.id.rfind("piston_", 0) == 0 || d.id.rfind("rod_", 0) == 0
			|| d.id == "engine_block" || d.id == "head_gasket";
		if (inside && c.part("cylinder_head").installed) { if (why) *why = "Take the cylinder head off to see it."; return false; }
		return true;
	}

	float knockLevel(const CarCondition& c, int cylinders) {
		float knock = 0.0f;
		for (int i = 0; i < count(cylinders); ++i) {
			const PartState& rod = c.parts[cylPartIndex(i, CylRod)];
			if (rod.installed) knock = std::max(knock, std::min(1.0f, (0.35f - rod.condition) / 0.3f));
		}
		return knock;
	}

	float blueSmoke(const CarCondition& c, int cylinders) {
		float smoke = 0.0f;
		for (int i = 0; i < count(cylinders); ++i) {
			const PartState& piston = c.parts[cylPartIndex(i, CylPiston)];
			if (piston.installed) smoke += std::max(0.0f, 0.4f - piston.condition) * 2.0f;
		}
		return std::min(1.0f, smoke);
	}

	float blackSmoke(const CarCondition& c, int cylinders) {
		float smoke = 0.0f;
		for (int i = 0; i < count(cylinders); ++i)
			if (good(c, i, CylInjector) > 0.02f && (good(c, i, CylCoil) < 0.35f || good(c, i, CylPlug) < 0.3f)) smoke += 0.4f;
		return std::min(1.0f, smoke);
	}
}
