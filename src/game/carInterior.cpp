#include "game/carInterior.h"
#include "core/maths.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace rally {
	namespace {
		enum class Gear { HPattern, Sequential };
		enum class Wheel { DeepDish, Modern, Thin, FlatBottom };
		enum class Dash { Plain, AuxRow, BoostPod, CentreSpeedo, DialBank, Screen };
		enum class Nav { Halda, Digital, Roadbook };

		constexpr pe::Color rgb(int r, int g, int b) { return { (std::uint8_t)r, (std::uint8_t)g, (std::uint8_t)b, 255 }; }

		constexpr pe::Color kBlack = rgb(26, 26, 30), kAlloy = rgb(168, 170, 176), kSteel = rgb(105, 108, 115),
			kRed = rgb(200, 36, 30), kYellow = rgb(240, 196, 30), kWhite = rgb(232, 232, 224), kGreen = rgb(60, 220, 90),
			kAmber = rgb(255, 150, 30), kBlue = rgb(40, 90, 200);

		struct Style {
			pe::Color dash, carpet, door, seat, seatTrim, harness, cage, rim, spoke, marker;
			Gear gear;
			Wheel wheel;
			Dash face;
			Nav nav;
			bool doorCage;      // full cage with door bars and A-pillar legs, or just a roll bar
			bool modern;        // shift lights, halo seats, window nets
			bool spare;         // a spare wheel behind the seats
		};

		// By CarSpec::style.
		Style styleFor(int style) {
			switch (style) {
			case 1: // Lancia Stratos HF
				return { rgb(34, 30, 30), rgb(74, 26, 28), rgb(48, 44, 44), rgb(128, 30, 34), rgb(34, 30, 32), kBlue, rgb(200, 202, 206),
					rgb(30, 26, 24), kBlack, kWhite, Gear::HPattern, Wheel::DeepDish, Dash::DialBank, Nav::Halda, false, false, false };
			case 2: // Ford Fiesta R2
				return { rgb(32, 32, 36), rgb(40, 40, 44), rgb(44, 46, 50), rgb(36, 36, 40), rgb(240, 100, 24), rgb(240, 100, 24), rgb(235, 235, 238),
					rgb(34, 34, 36), kSteel, rgb(240, 100, 24), Gear::Sequential, Wheel::Modern, Dash::Screen, Nav::Digital, true, true, false };
			case 3: // Mitsubishi Lancer Evolution, Group N
				return { rgb(72, 74, 80), rgb(48, 48, 54), rgb(78, 80, 86), rgb(40, 40, 46), kRed, kRed, rgb(214, 216, 220),
					rgb(32, 30, 30), kBlack, kRed, Gear::HPattern, Wheel::Modern, Dash::BoostPod, Nav::Digital, true, false, false };
			case 4: // Audi Sport quattro S1
				return { rgb(54, 54, 58), rgb(64, 64, 68), rgb(66, 66, 70), rgb(58, 58, 66), rgb(176, 30, 34), rgb(186, 28, 34), rgb(238, 238, 236),
					rgb(34, 30, 28), kBlack, kYellow, Gear::HPattern, Wheel::DeepDish, Dash::AuxRow, Nav::Digital, true, false, true };
			case 5: // BMC Mini Cooper S
				return { rgb(38, 36, 36), rgb(46, 44, 42), rgb(60, 56, 52), rgb(36, 34, 34), rgb(186, 176, 150), rgb(60, 90, 60), rgb(150, 152, 158),
					rgb(82, 52, 30), kAlloy, kAlloy, Gear::HPattern, Wheel::Thin, Dash::CentreSpeedo, Nav::Halda, false, false, true };
			case 6: // Rally1 (Toyota GR Yaris / Hyundai i20 N)
				return { rgb(28, 29, 33), rgb(34, 35, 40), rgb(36, 38, 44), rgb(28, 30, 34), rgb(220, 30, 40), rgb(220, 30, 40), rgb(196, 200, 208),
					rgb(32, 32, 34), rgb(48, 50, 56), kYellow, Gear::Sequential, Wheel::FlatBottom, Dash::Screen, Nav::Digital, true, true, false };
			case 7: // Ford Escort Mk2 RS1800
				return { rgb(32, 30, 30), rgb(44, 42, 42), rgb(46, 42, 42), rgb(34, 34, 38), rgb(36, 72, 170), rgb(36, 72, 170), rgb(188, 190, 196),
					rgb(30, 28, 26), kAlloy, kRed, Gear::HPattern, Wheel::DeepDish, Dash::DialBank, Nav::Halda, true, false, true };
			case 8: // Dakar T1 (Toyota Hilux / Mitsubishi Pajero)
				return { rgb(40, 42, 44), rgb(70, 66, 58), rgb(52, 54, 56), rgb(40, 42, 46), rgb(230, 180, 30), rgb(36, 80, 180), rgb(232, 180, 34),
					rgb(34, 34, 34), kSteel, kYellow, Gear::Sequential, Wheel::Modern, Dash::Screen, Nav::Roadbook, true, true, true };
			default: // Lancia Delta HF Integrale, Group A
				return { rgb(58, 56, 60), rgb(46, 46, 52), rgb(62, 60, 66), rgb(30, 54, 128), rgb(196, 30, 40), rgb(196, 30, 40), rgb(226, 228, 232),
					rgb(34, 30, 30), kBlack, kYellow, Gear::HPattern, Wheel::DeepDish, Dash::AuxRow, Nav::Digital, true, false, true };
			}
		}

		std::uint32_t key(pe::Color c) { return ((std::uint32_t)c.r << 16) | ((std::uint32_t)c.g << 8) | c.b; }

		// A round bar from a to b.
		void tube(MeshBuilder& mb, pe::Vec3 a, pe::Vec3 b, float r, pe::Color c, int sides = 8) {
			const pe::Vec3 d = maths::unit(b - a);
			const pe::Vec3 u = maths::unit(glm::cross(d, std::fabs(d.y) < 0.9f ? pe::Vec3{ 0, 1, 0 } : pe::Vec3{ 1, 0, 0 }));
			const pe::Vec3 v = glm::cross(d, u);
			for (int i = 0; i < sides; ++i) {
				const float a0 = 2 * maths::kPi * i / sides, a1 = 2 * maths::kPi * (i + 1) / sides;
				const pe::Vec3 p = (u * std::cos(a0) + v * std::sin(a0)) * r, q = (u * std::cos(a1) + v * std::sin(a1)) * r;
				mb.quad(a + p, a + q, b + q, b + p, c);
				mb.tri(a, a + q, a + p, c);
				mb.tri(b, b + p, b + q, c);
			}
		}

		// A flat round face towards the driver (-z).
		void disc(MeshBuilder& mb, pe::Vec3 c, float r, pe::Color col, int sides = 18) {
			for (int i = 0; i < sides; ++i) {
				const float a0 = 2 * maths::kPi * i / sides, a1 = 2 * maths::kPi * (i + 1) / sides;
				mb.tri(c, c + pe::Vec3{ std::cos(a1) * r, std::sin(a1) * r, 0 }, c + pe::Vec3{ std::cos(a0) * r, std::sin(a0) * r, 0 }, col);
			}
		}

		// A line drawn on a face towards the driver, from a to b in the x-y plane.
		void stroke(MeshBuilder& mb, pe::Vec3 a, pe::Vec3 b, float half, pe::Color col) {
			const pe::Vec3 d = b - a, mid = (a + b) * 0.5f;
			mb.boxTransformed({ glm::length(d) * 0.5f, half, 0.001f }, maths::move(mid) * maths::turnZ(std::atan2(d.y, d.x)), col);
		}

		// Round instrument, its bezel's back at c.
		void dial(MeshBuilder& mb, pe::Vec3 c, float r, pe::Color face, pe::Color needle, float reading) {
			tube(mb, c, c + pe::Vec3{ 0, 0, -0.012f }, r, kAlloy, 14);
			const pe::Vec3 f = c + pe::Vec3{ 0, 0, -0.0135f };
			disc(mb, f, r * 0.84f, face, 14);
			const pe::Color ink = face.r > 128 ? kBlack : kWhite;
			// (+x is on the driver's left, so angles run from there.)
			auto at = [&](float t, float rad) {
				const float a = (-45.0f + t * 270.0f) * maths::kDegToRad;
				return f + pe::Vec3{ std::cos(a) * rad, std::sin(a) * rad, -0.0015f };
			};
			for (int i = 0; i <= 6; ++i) stroke(mb, at(i / 6.0f, r * 0.62f), at(i / 6.0f, r * 0.8f), r * 0.035f, ink);
			stroke(mb, f + pe::Vec3{ 0, 0, -0.003f }, at(reading, r * 0.7f) + pe::Vec3{ 0, 0, -0.0015f }, r * 0.05f, needle);
			disc(mb, f + pe::Vec3{ 0, 0, -0.006f }, r * 0.14f, kBlack, 8);
		}

		// Seven-segment figures, facing the driver; `left` is their left edge.
		void digits(MeshBuilder& mb, pe::Vec3 left, const char* s, float h, pe::Color col) {
			static const int segs[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
			const float w = h * 0.5f, t = h * 0.07f;
			pe::Vec3 p = left;
			for (; *s; ++s) {
				if (*s == '.') {
					disc(mb, p + pe::Vec3{ -t, -h * 0.5f, 0 }, t * 1.4f, col, 6);
					p.x -= t * 4;
					continue;
				}
				const int m = segs[(*s - '0') % 10];
				auto pt = [&](float x, float y) { return p + pe::Vec3{ -x * w, (y - 0.5f) * h, 0 }; };
				const pe::Vec3 ends[7][2] = { { pt(0, 1), pt(1, 1) }, { pt(1, 1), pt(1, 0.5f) }, { pt(1, 0.5f), pt(1, 0) }, { pt(0, 0), pt(1, 0) },
					{ pt(0, 0.5f), pt(0, 0) }, { pt(0, 1), pt(0, 0.5f) }, { pt(0, 0.5f), pt(1, 0.5f) } };
				for (int i = 0; i < 7; ++i) if (m & (1 << i)) stroke(mb, ends[i][0], ends[i][1], t, col);
				p.x -= w + t * 4;
			}
		}

		// A row of toggle switches with their legends.
		void toggles(MeshBuilder& mb, pe::Vec3 c, int n, float pitch) {
			for (int i = 0; i < n; ++i) {
				const pe::Vec3 p = c + pe::Vec3{ (i - (n - 1) * 0.5f) * pitch, 0, 0 };
				tube(mb, p, p + pe::Vec3{ 0, 0, -0.008f }, 0.009f, kAlloy);
				tube(mb, p, p + pe::Vec3{ 0, i % 3 ? 0.012f : -0.012f, -0.028f }, 0.0035f, kAlloy, 6);
				mb.box(p + pe::Vec3{ 0, -0.022f, -0.001f }, { pitch * 0.34f, 0.004f, 0.001f }, kWhite);
			}
		}
	}

	void buildCabin(const CarSpec& spec, const CabinFit& k, CabinMeshes& out, MeshBuilder& crew) {
		const Style st = styleFor(spec.style);
		MeshBuilder& m = out.solid;
		MeshBuilder& lit = out.lit;
		const float W = k.W, floorY = k.floorY, seatTop = k.seatTop, eyeY = k.eyeY, eyeZ = k.eyeZ, belt = k.belt, roofY = k.roofY;
		const float dashTop = k.dashTop, dashBack = k.dashBack, dashFront = k.dashFront;
		const pe::Color flock = rgb(std::max(20, st.dash.r - 14), std::max(20, st.dash.g - 14), std::max(20, st.dash.b - 14));
		const pe::Color liner = rgb(88, 88, 94);
		const pe::Color bodyPost = rgb((int)(spec.bodyColor.r * 0.85f), (int)(spec.bodyColor.g * 0.85f), (int)(spec.bodyColor.b * 0.85f));

		const auto screenY = [&](float z) {
			return belt + 0.05f + std::clamp((k.cabFront - z) / k.frontSlope, 0.0f, 1.0f) * (roofY - belt - 0.05f);
		};
		const auto rearY = [&](float z) {
			return belt + 0.05f + std::clamp((z - k.cabBack) / k.rearSlope, 0.0f, 1.0f) * (roofY - belt - 0.05f);
		};
		const float zc = (k.cabBack + k.cabFront) * 0.5f, hz = (k.cabFront - k.cabBack) * 0.5f;
		const float doorX = W - 0.085f;          // middle of the door cards

		// --- Tub: floor, door cards, firewall and rear bulkhead (the hull is open
		// on top under the cabin so the footwell and seats show) ---
		m.box({ 0, floorY - 0.015f, zc }, { W - 0.06f, 0.015f, hz }, st.carpet);
		for (float sx : { 1.0f, -1.0f }) {
			m.box({ sx * doorX, (floorY + belt + 0.01f) * 0.5f, zc }, { 0.025f, (belt + 0.01f - floorY) * 0.5f, hz - 0.02f }, st.door);
			const float face = sx * (doorX - 0.028f);
			// Window sill, a pocket and a pull strap.
			m.box({ sx * (doorX - 0.02f), belt + 0.012f, zc }, { 0.022f, 0.012f, hz - 0.04f }, flock);
			m.box({ face, floorY + 0.11f, eyeZ + 0.05f }, { 0.012f, 0.07f, 0.26f }, kBlack);
			m.box({ face, belt - 0.08f, eyeZ + 0.1f }, { 0.006f, 0.014f, 0.09f }, st.harness);
			if (spec.style == 1) // the Stratos' door bins hold the helmets
				m.box({ face, floorY + 0.22f, eyeZ - 0.05f }, { 0.02f, 0.11f, 0.3f }, st.carpet);
		}
		m.box({ 0, (floorY + belt) * 0.5f, k.cabFront - 0.015f }, { W - 0.06f, (belt - floorY) * 0.5f, 0.015f }, st.door);
		m.box({ 0, (floorY + belt) * 0.5f, k.cabBack + 0.015f }, { W - 0.06f, (belt - floorY) * 0.5f, 0.015f }, st.door);

		// Headliner: only under the roof panel, not over the glass.
		{
			const float hb = k.cabBack + k.rearSlope + 0.04f, hf = k.cabFront - k.frontSlope - 0.04f;
			if (hf - hb > 0.1f) m.box({ 0, roofY - 0.03f, (hb + hf) * 0.5f }, { W - 0.18f - k.roofInset * 0.5f, 0.012f, (hf - hb) * 0.5f }, liner);
		}

		// --- Dashboard ---
		const float dz = (dashBack + dashFront) * 0.5f, dh = (dashFront - dashBack) * 0.5f;
		m.box({ 0, dashTop - 0.12f, dz }, { W - 0.14f, 0.11f, dh }, st.dash);
		m.box({ 0, dashTop - 0.006f, dz }, { W - 0.135f, 0.006f, dh }, flock);                       // flocked, no glare
		tube(m, { W - 0.14f, dashTop - 0.022f, dashBack }, { -(W - 0.14f), dashTop - 0.022f, dashBack }, 0.022f, flock);
		for (int i = -5; i <= 5; ++i)                                                                // demister slots
			m.box({ i * 0.09f, dashTop + 0.001f, dashFront - 0.035f }, { 0.032f, 0.001f, 0.008f }, kBlack);
		const float faceZ = dashBack - 0.002f;
		for (float x : { W - 0.21f, -(W - 0.21f) }) {                                                // air vents
			tube(m, { x, dashTop - 0.075f, faceZ }, { x, dashTop - 0.075f, faceZ - 0.012f }, 0.036f, kSteel, 12);
			disc(m, { x, dashTop - 0.075f, faceZ - 0.0135f }, 0.028f, kBlack, 12);
			m.box({ x, dashTop - 0.075f, faceZ - 0.016f }, { 0.028f, 0.003f, 0.002f }, kSteel);
		}
		// Binnacle round the gauges, with a short lip over them.
		const float clusterTop = k.cluster.y + 0.09f;
		{
			const float binTop = clusterTop + 0.015f, binBot = dashTop - 0.02f;
			m.box({ k.hub.x, (binTop + binBot) * 0.5f, k.cluster.z + 0.07f }, { 0.2f, std::max(0.02f, (binTop - binBot) * 0.5f), 0.04f }, st.dash);
			m.box({ k.hub.x, binTop - 0.008f, k.cluster.z - 0.0075f }, { 0.2f, 0.008f, 0.0375f }, flock);
			for (float x : { -0.19f, 0.19f })
				m.box({ k.hub.x + x, (binTop + binBot) * 0.5f, k.cluster.z + 0.015f }, { 0.01f, std::max(0.02f, (binTop - binBot) * 0.5f), 0.04f }, st.dash);
			if (st.modern) // shift lights
				for (int i = 0; i < 7; ++i) {
					const pe::Color c = i < 2 || i > 4 ? (i == 3 ? kBlue : kGreen) : i == 3 ? kRed : kAmber;
					disc(lit, { k.hub.x + (3 - i) * 0.026f, binTop - 0.008f, k.cluster.z - 0.047f }, 0.006f, c, 8);
				}
		}
		// Steering column and stalks.
		{
			const pe::Vec3 dir = { 0, -std::sin(0.38f), std::cos(0.38f) };
			tube(m, k.hub + dir * 0.1f, k.hub + dir * 0.28f, 0.03f, kBlack);
			for (float x : { -0.1f, 0.1f }) {
				const pe::Vec3 base = k.hub + dir * 0.12f;
				tube(m, base, base + pe::Vec3{ x, 0.015f, -0.01f }, 0.009f, kBlack, 6);
			}
		}

		// Centre of the dash: the instruments the car is known for, switches under them.
		const float gaugeY = dashTop - 0.07f, switchY = dashTop - 0.165f;
		switch (st.face) {
		case Dash::AuxRow: // boost, temperatures, pressures
			m.box({ -0.02f, gaugeY, faceZ - 0.004f }, { 0.2f, 0.046f, 0.006f }, kBlack);
			for (int i = 0; i < 4; ++i) dial(m, { 0.12f - i * 0.093f, gaugeY, faceZ - 0.008f }, 0.039f, kBlack, i ? kWhite : kRed, 0.25f + 0.17f * i);
			m.box({ -0.02f, gaugeY + 0.055f, faceZ - 0.006f }, { 0.05f, 0.016f, 0.008f }, kBlack);
			digits(lit, { 0.012f, gaugeY + 0.055f, faceZ - 0.0155f }, "1.85", 0.022f, kRed);
			break;
		case Dash::BoostPod: // stock dash: blanked radio, one extra gauge on top
			m.box({ -0.02f, gaugeY, faceZ - 0.003f }, { 0.13f, 0.036f, 0.004f }, kBlack);
			for (int i = 0; i < 3; ++i) tube(m, { 0.06f - i * 0.08f, gaugeY, faceZ }, { 0.06f - i * 0.08f, gaugeY, faceZ - 0.024f }, 0.02f, kSteel, 10);
			m.box({ 0.05f, dashTop + 0.012f, dashBack + 0.07f }, { 0.012f, 0.014f, 0.012f }, kBlack);
			dial(m, { 0.05f, dashTop + 0.056f, dashBack + 0.065f }, 0.036f, kWhite, kRed, 0.45f);
			break;
		case Dash::CentreSpeedo: // the Mini's big central clock, flanked by two small ones
			m.box({ 0, gaugeY - 0.005f, faceZ - 0.003f }, { 0.165f, 0.058f, 0.004f }, kBlack);
			dial(m, { 0, gaugeY + 0.012f, faceZ - 0.008f }, 0.072f, kWhite, kRed, 0.55f);
			dial(m, { 0.115f, gaugeY - 0.01f, faceZ - 0.008f }, 0.033f, kWhite, kBlack, 0.4f);
			dial(m, { -0.115f, gaugeY - 0.01f, faceZ - 0.008f }, 0.033f, kWhite, kBlack, 0.65f);
			break;
		case Dash::DialBank: // a plate of small clocks
			m.box({ -0.01f, gaugeY, faceZ - 0.003f }, { 0.21f, 0.052f, 0.004f }, spec.style == 7 ? kAlloy : kBlack);
			for (int i = 0; i < 5; ++i) dial(m, { 0.15f - i * 0.078f, gaugeY, faceZ - 0.008f }, i == 2 ? 0.038f : 0.032f, kBlack, kAmber, 0.3f + 0.11f * i);
			break;
		case Dash::Screen: // data display, with engine-map and light buttons
			m.box({ -0.01f, gaugeY, faceZ - 0.008f }, { 0.11f, 0.058f, 0.012f }, kBlack);
			m.box({ -0.01f, gaugeY, faceZ - 0.0215f }, { 0.096f, 0.045f, 0.001f }, rgb(16, 34, 44));
			digits(lit, { 0.07f, gaugeY + 0.01f, faceZ - 0.024f }, "92", 0.03f, kGreen);
			digits(lit, { -0.02f, gaugeY + 0.01f, faceZ - 0.024f }, "4.6", 0.03f, kWhite);
			for (int i = 0; i < 8; ++i) stroke(lit, { 0.07f - i * 0.022f, gaugeY - 0.028f, faceZ - 0.024f }, { 0.055f - i * 0.022f, gaugeY - 0.028f, faceZ - 0.024f }, 0.006f, i < 6 ? kGreen : kRed);
			for (int i = 0; i < 3; ++i) for (float x : { 0.14f, -0.16f })
				tube(m, { x, gaugeY + 0.032f - i * 0.032f, faceZ }, { x, gaugeY + 0.032f - i * 0.032f, faceZ - 0.012f }, 0.011f, i == 0 ? kRed : i == 1 ? kYellow : kBlue, 10);
			break;
		default: break;
		}
		// Switch panel: toggles, fuses, the red kill switch.
		{
			const pe::Color plate = st.modern ? kBlack : spec.style == 1 || spec.style == 5 ? rgb(52, 48, 46) : kSteel;
			m.box({ -0.01f, switchY, faceZ - 0.008f }, { 0.17f, 0.042f, 0.01f }, plate);
			toggles(m, { 0.035f, switchY + 0.006f, faceZ - 0.019f }, 5, 0.043f);
			tube(m, { -0.135f, switchY, faceZ - 0.018f }, { -0.135f, switchY, faceZ - 0.028f }, 0.024f, kYellow, 12);
			m.box({ -0.135f, switchY, faceZ - 0.036f }, { 0.007f, 0.022f, 0.008f }, kRed);
			for (int i = 0; i < 6; ++i) m.box({ 0.1f - i * 0.026f, switchY - 0.03f, faceZ - 0.02f }, { 0.008f, 0.006f, 0.002f }, i % 2 ? kRed : kBlue);
		}

		// --- Co-driver's side: tripmeter or roadbook, map light, foot brace ---
		{
			const float x = -0.38f;
			switch (st.nav) {
			case Nav::Halda: // two clockwork drums in an alloy case
				m.box({ x, dashTop - 0.075f, faceZ - 0.02f }, { 0.1f, 0.052f, 0.022f }, kAlloy);
				dial(m, { x + 0.048f, dashTop - 0.075f, faceZ - 0.043f }, 0.041f, kWhite, kBlack, 0.2f);
				dial(m, { x - 0.048f, dashTop - 0.075f, faceZ - 0.043f }, 0.041f, kBlack, kWhite, 0.7f);
				break;
			case Nav::Digital:
				m.box({ x, dashTop - 0.072f, faceZ - 0.022f }, { 0.095f, 0.052f, 0.024f }, kBlack);
				m.box({ x, dashTop - 0.06f, faceZ - 0.047f }, { 0.078f, 0.028f, 0.001f }, rgb(20, 16, 10));
				digits(lit, { x + 0.062f, dashTop - 0.06f, faceZ - 0.05f }, "12.48", 0.032f, kAmber);
				for (int i = 0; i < 3; ++i) m.box({ x + 0.05f - i * 0.05f, dashTop - 0.106f, faceZ - 0.048f }, { 0.016f, 0.009f, 0.003f }, i == 1 ? kRed : kSteel);
				break;
			case Nav::Roadbook: // scrolling roadbook under two repeater screens
				m.box({ x, dashTop - 0.11f, faceZ - 0.035f }, { 0.09f, 0.09f, 0.035f }, kAlloy);
				m.box({ x, dashTop - 0.11f, faceZ - 0.071f }, { 0.07f, 0.074f, 0.001f }, kWhite);
				for (int i = 0; i < 5; ++i) {
					m.box({ x, dashTop - 0.06f - i * 0.028f, faceZ - 0.0725f }, { 0.07f, 0.001f, 0.001f }, kBlack);
					stroke(m, { x, dashTop - 0.082f - i * 0.028f, faceZ - 0.0735f }, { x + (i % 2 ? -0.015f : 0.015f), dashTop - 0.066f - i * 0.028f, faceZ - 0.0735f }, 0.0025f, kBlack);
				}
				for (float sx : { -1.0f, 1.0f }) tube(m, { x + sx * 0.098f, dashTop - 0.11f, faceZ - 0.035f }, { x + sx * 0.118f, dashTop - 0.11f, faceZ - 0.035f }, 0.022f, kBlack, 10);
				m.box({ x - 0.19f, dashTop - 0.075f, faceZ - 0.02f }, { 0.075f, 0.048f, 0.02f }, kBlack);
				digits(lit, { x - 0.14f, dashTop - 0.064f, faceZ - 0.042f }, "237", 0.028f, kGreen);
				digits(lit, { x - 0.14f, dashTop - 0.098f, faceZ - 0.042f }, "84.2", 0.022f, kAmber);
				break;
			}
			// Intercom box and a gooseneck map light.
			m.box({ x + 0.17f, dashTop - 0.17f, faceZ - 0.016f }, { 0.045f, 0.028f, 0.018f }, kBlack);
			tube(m, { x + 0.02f, dashTop - 0.17f, faceZ - 0.032f }, { x + 0.02f, dashTop - 0.17f, faceZ - 0.046f }, 0.009f, kAlloy);
			const pe::Vec3 a = { x - 0.13f, dashTop - 0.015f, dashBack - 0.01f }, b = a + pe::Vec3{ 0, 0.07f, -0.03f }, c = b + pe::Vec3{ 0.05f, 0.015f, -0.05f };
			tube(m, a, b, 0.006f, kAlloy, 6);
			tube(m, b, c, 0.006f, kAlloy, 6);
			tube(m, c, c + pe::Vec3{ 0.02f, -0.012f, -0.02f }, 0.016f, kBlack);
			// Angled foot brace.
			m.boxTransformed({ 0.19f, 0.008f, 0.11f }, maths::move({ x, floorY + 0.08f, dashBack - 0.06f }) * maths::turnX(-0.7f), kAlloy);
		}

		// --- Pedals: clutch, brake, throttle (drilled alloy) ---
		for (int i = 0; i < 3; ++i) {
			const float x = k.hub.x + 0.11f - i * 0.11f, w = i == 2 ? 0.025f : 0.035f, h = i == 2 ? 0.08f : 0.045f;
			const pe::Vec3 pad = { x, floorY + 0.13f, dashBack - 0.04f };
			m.boxTransformed({ w, h, 0.006f }, maths::move(pad) * maths::turnX(0.35f), kAlloy);
			tube(m, pad + pe::Vec3{ 0, 0, 0.01f }, pad + pe::Vec3{ 0, 0.09f, 0.08f }, 0.007f, kSteel, 6);
			for (float y : { -0.5f, 0.5f }) disc(m, pad + pe::Vec3{ 0, y * h, -0.008f + y * h * 0.36f }, 0.009f, kBlack, 8);
		}
		m.boxTransformed({ 0.04f, 0.007f, 0.09f }, maths::move({ k.hub.x + 0.19f, floorY + 0.08f, dashBack - 0.07f }) * maths::turnX(-0.7f), kAlloy);

		// --- Tunnel, gear lever and hydraulic handbrake ---
		const float tunTop = seatTop + 0.06f;
		m.box({ 0, (floorY + tunTop) * 0.5f, (eyeZ - 0.4f + dashBack) * 0.5f }, { 0.09f, (tunTop - floorY) * 0.5f, (dashBack - eyeZ + 0.4f) * 0.5f }, st.carpet);
		m.box({ 0.02f, tunTop + 0.004f, eyeZ + 0.19f }, { 0.065f, 0.004f, 0.24f }, st.modern ? kBlack : kSteel);
		out.gearPivot = { 0.04f, tunTop, eyeZ + 0.3f };
		out.handbrakePivot = { 0.13f, tunTop, eyeZ + 0.07f };
		{
			const pe::Vec3 p = out.gearPivot;
			MeshBuilder& g = out.gearLever;
			if (st.gear == Gear::HPattern) {
				// Leather gaiter, a long stick and a round knob.
				m.cylinder(p, 0.045f, 0.017f, 0.065f, 10, kBlack);
				tube(g, p, p + pe::Vec3{ 0, 0.22f, 0 }, 0.009f, kAlloy);
				const pe::Color knob = spec.style == 5 || spec.style == 1 ? rgb(92, 58, 34) : kBlack;
				g.cylinder(p + pe::Vec3{ 0, 0.205f, 0 }, 0.017f, 0.028f, 0.025f, 10, knob);
				g.cylinder(p + pe::Vec3{ 0, 0.23f, 0 }, 0.028f, 0.012f, 0.025f, 10, knob);
				out.gearKnob = { 0, 0.23f, -0.01f };
			}
			else {
				// Sequential: a tall alloy lever in an open bracket, with a long grip.
				for (float x : { -0.035f, 0.035f }) m.box(p + pe::Vec3{ x, 0.03f, 0 }, { 0.006f, 0.032f, 0.045f }, kAlloy);
				tube(g, p, p + pe::Vec3{ 0, 0.22f, 0 }, 0.012f, kAlloy);
				tube(g, p + pe::Vec3{ 0, 0.21f, 0 }, p + pe::Vec3{ 0, 0.31f, 0 }, 0.022f, spec.style == 6 ? kRed : kBlack, 10);
				out.gearKnob = { 0, 0.27f, -0.01f };
			}
		}
		{
			const pe::Vec3 p = out.handbrakePivot;
			const pe::Mat4 lean = maths::move(p) * maths::turnX(-0.35f);
			const auto at = [&](float y) { return maths::at(lean, pe::Vec3{ 0, y, 0 }); };
			m.box(p + pe::Vec3{ 0, 0.012f, 0.01f }, { 0.022f, 0.014f, 0.04f }, kAlloy);
			tube(m, p + pe::Vec3{ 0, 0.03f, 0.07f }, p + pe::Vec3{ 0, 0.03f, 0.0f }, 0.014f, kSteel);   // master cylinder
			tube(out.handbrake, at(0.0f), at(0.3f), 0.011f, st.modern ? kAlloy : kRed);
			tube(out.handbrake, at(0.21f), at(0.3f), 0.019f, kBlack, 10);
			out.handGrip = { 0, 0.25f, -0.09f };
		}

		// --- Seats: deep buckets with shoulder and head supports ---
		for (float sx : { 1.0f, -1.0f }) {
			const float x = sx * 0.38f;
			const float backTop = std::min(eyeY + 0.07f, rearY(eyeZ - 0.52f) - 0.03f);
			const float shoulderY = eyeY - 0.2f;
			m.box({ x, (floorY + seatTop) * 0.5f, eyeZ - 0.2f }, { 0.19f, (seatTop - floorY) * 0.5f, 0.24f }, st.seat);
			m.box({ x, seatTop + 0.003f, eyeZ - 0.2f }, { 0.08f, 0.004f, 0.235f }, st.seatTrim);
			for (float bx : { 0.19f, -0.19f }) {
				m.box({ x + bx, seatTop + 0.04f, eyeZ - 0.22f }, { 0.03f, 0.055f, 0.22f }, st.seat);
				// Side of the back, deeper round the ribs and the shoulders.
				m.box({ x + bx, (seatTop + shoulderY) * 0.5f, eyeZ - 0.4f }, { 0.03f, (shoulderY - seatTop) * 0.5f, 0.07f }, st.seat);
				m.box({ x + bx, shoulderY - 0.04f, eyeZ - 0.38f }, { 0.033f, 0.06f, 0.09f }, st.seatTrim);
			}
			m.box({ x, (seatTop + backTop) * 0.5f, eyeZ - 0.47f }, { 0.19f, (backTop - seatTop) * 0.5f, 0.04f }, st.seat);
			m.box({ x, (floorY + backTop) * 0.5f, eyeZ - 0.525f }, { 0.2f, (backTop - floorY) * 0.5f - 0.01f, 0.014f }, kBlack);   // the shell
			// Head supports.
			const float headY = std::min(eyeY - 0.01f, backTop - 0.06f);
			for (float bx : { 0.165f, -0.165f })
				m.box({ x + bx, headY, eyeZ - (st.modern ? 0.34f : 0.4f) }, { 0.022f, 0.06f, st.modern ? 0.11f : 0.05f }, st.seat);
			// Harness slots and straps down the back of the seat.
			for (float bx : { 0.065f, -0.065f }) {
				m.box({ x + bx, shoulderY + 0.02f, eyeZ - 0.428f }, { 0.038f, 0.02f, 0.003f }, kBlack);
				tube(m, { x + bx, shoulderY + 0.02f, eyeZ - 0.54f }, { x + bx, floorY + 0.06f, eyeZ - 0.62f }, 0.016f, st.harness, 4);
				// Worn: over the shoulders, to the buckle.
				crew.box({ x + bx, (seatTop + 0.14f + shoulderY) * 0.5f, eyeZ - 0.156f }, { 0.026f, std::max(0.01f, (shoulderY - seatTop - 0.14f) * 0.5f), 0.004f }, st.harness);
				crew.box({ x + bx, shoulderY + 0.003f, eyeZ - 0.23f }, { 0.026f, 0.004f, 0.078f }, st.harness);
			}
			crew.box({ x, seatTop + 0.15f, eyeZ - 0.154f }, { 0.175f, 0.024f, 0.005f }, st.harness);
			crew.box({ x, seatTop + 0.15f, eyeZ - 0.147f }, { 0.033f, 0.033f, 0.006f }, kAlloy);
			// Head and neck restraint collar.
			for (float bx : { 0.075f, -0.075f }) crew.box({ x + bx, shoulderY + 0.014f, eyeZ - 0.26f }, { 0.018f, 0.014f, 0.08f }, kBlack);
		}

		// --- Roll cage ---
		const float hoopZ = eyeZ - 0.55f, hoopTop = std::min(roofY - 0.05f, rearY(hoopZ) - 0.04f);
		const float railX = std::min(W - 0.16f, W - 0.14f - k.roofInset);
		const float footX = W - 0.14f, R = 0.022f;
		const float frontZ = k.cabFront - k.frontSlope - 0.02f;   // where the screen meets the roof
		const float stayZ = std::max(k.cabBack + 0.12f, hoopZ - 0.65f);
		const pe::Vec3 hoopL = { railX, hoopTop, hoopZ }, hoopR = { -railX, hoopTop, hoopZ };
		for (float sx : { 1.0f, -1.0f }) {
			// The body's A-pillars: slim posts along the windscreen corners.
			tube(m, { sx * (W - 0.12f), belt + 0.03f, k.cabFront - 0.03f }, { sx * (W - 0.13f - k.roofInset * 0.5f), roofY - 0.05f, k.cabFront - k.frontSlope + 0.02f }, 0.024f, bodyPost, 6);
			const pe::Vec3 foot = { sx * footX, floorY, hoopZ }, waist = { sx * footX, belt - 0.02f, hoopZ }, top = { sx * railX, hoopTop, hoopZ };
			tube(m, foot, waist, R, st.cage);
			tube(m, waist, top, R, st.cage);
			m.box(foot + pe::Vec3{ 0, 0.005f, 0 }, { 0.045f, 0.006f, 0.045f }, kSteel);
			// Rear stays down to the suspension towers.
			tube(m, top, { sx * (W - 0.24f), floorY + 0.12f, stayZ }, R, st.cage);
			if (!st.doorCage) continue;
			// Front legs beside the screen pillars, and the roof rails.
			const pe::Vec3 aFoot = { sx * (W - 0.135f), floorY, k.cabFront - 0.09f }, aWaist = { sx * (W - 0.14f), belt + 0.01f, k.cabFront - 0.085f };
			const pe::Vec3 aTop = { sx * (railX + 0.01f), roofY - 0.048f, frontZ };
			tube(m, aFoot, aWaist, R, st.cage);
			tube(m, aWaist, aTop, R, st.cage);
			tube(m, aTop, top, R, st.cage);
			m.box(aFoot + pe::Vec3{ 0, 0.005f, 0 }, { 0.045f, 0.006f, 0.045f }, kSteel);
			// Crossed door bars, with a gusset and a foam pad.
			const float x = sx * (W - 0.132f);
			tube(m, { x, belt - 0.03f, hoopZ }, { x, floorY + 0.05f, k.cabFront - 0.13f }, R * 0.85f, st.cage);
			tube(m, { x, floorY + 0.05f, hoopZ }, { x, belt - 0.03f, k.cabFront - 0.13f }, R * 0.85f, st.cage);
			if (st.modern) m.box({ x - sx * 0.012f, belt - 0.11f, eyeZ - 0.24f }, { 0.03f, 0.075f, 0.14f }, st.seatTrim);
		}
		tube(m, hoopL, hoopR, R, st.cage);
		tube(m, { footX, belt - 0.16f, hoopZ }, { -footX, belt - 0.16f, hoopZ }, R * 0.85f, st.cage);   // harness bar
		tube(m, hoopL, { -(W - 0.24f), floorY + 0.12f, stayZ }, R * 0.85f, st.cage);
		tube(m, { footX, floorY + 0.05f, hoopZ }, { -railX, hoopTop, hoopZ }, R * 0.85f, st.cage);
		if (st.doorCage) {
			tube(m, { railX + 0.01f, roofY - 0.048f, frontZ }, { -(railX + 0.01f), roofY - 0.048f, frontZ }, R, st.cage);   // header
			tube(m, { railX + 0.01f, roofY - 0.048f, frontZ }, hoopR, R * 0.85f, st.cage);                                   // roof cross
			tube(m, { -(railX + 0.01f), roofY - 0.048f, frontZ }, hoopL, R * 0.85f, st.cage);
		}

		// Window nets behind the A-pillars.
		if (st.modern)
			for (float sx : { 1.0f, -1.0f }) {
				const float zf = eyeZ - 0.08f, zb = std::max(hoopZ + 0.06f, eyeZ - 0.46f);
				const float low = belt + 0.02f, high = std::min(eyeY + 0.1f, roofY - 0.08f);
				const auto px = [&](float y) {
					return sx * glm::mix(W - 0.115f, railX + 0.02f, std::clamp((y - belt) / std::max(0.1f, roofY - belt), 0.0f, 1.0f));
				};
				for (int i = 0; i <= 3; ++i) {
					const float y = glm::mix(low, high, i / 3.0f);
					tube(m, { px(y), y, zb }, { px(y), y, zf }, 0.005f, kBlack, 4);
				}
				for (int i = 0; i <= 4; ++i) {
					const float z = glm::mix(zb, zf, i / 4.0f);
					tube(m, { px(low), low, z }, { px(high), high, z }, 0.005f, kBlack, 4);
				}
			}

		// Rear-view mirror on the header.
		{
			const float z = k.cabFront - k.frontSlope + 0.05f, y = std::min(roofY - 0.11f, screenY(z) - 0.07f);
			tube(m, { 0, y, z }, { 0, roofY - 0.06f, z - 0.02f }, 0.006f, kBlack, 6);
			m.box({ 0, y, z }, { 0.085f, 0.028f, 0.012f }, kBlack);
			m.box({ 0, y, z - 0.013f }, { 0.076f, 0.021f, 0.001f }, rgb(120, 146, 160));
		}

		// --- Behind the seats: extinguisher, spare wheel, tools ---
		{
			const float room = hoopZ - k.cabBack;
			const pe::Vec3 bottle = { -0.38f, floorY + 0.085f, eyeZ - 0.7f };
			tube(m, bottle + pe::Vec3{ -0.16f, 0, 0 }, bottle + pe::Vec3{ 0.16f, 0, 0 }, 0.068f, kRed, 12);
			tube(m, bottle + pe::Vec3{ 0.16f, 0, 0 }, bottle + pe::Vec3{ 0.2f, 0, 0 }, 0.022f, kAlloy);
			tube(m, bottle + pe::Vec3{ 0.2f, 0, 0 }, { -0.1f, floorY + 0.02f, eyeZ - 0.3f }, 0.008f, kAlloy, 6);
			for (float x : { -0.08f, 0.08f }) m.box(bottle + pe::Vec3{ x, -0.01f, 0 }, { 0.012f, 0.075f, 0.075f }, kSteel);
			if (st.spare && room > 0.45f) {
				const float r = std::min(spec.wheelRadius, room * 0.5f - 0.03f);
				const pe::Vec3 c = { 0.3f, floorY + 0.14f, (hoopZ + k.cabBack) * 0.5f - 0.04f };
				m.cylinder(c + pe::Vec3{ 0, -0.09f, 0 }, r, r, 0.18f, 18, kBlack);
				m.cylinder(c + pe::Vec3{ 0, 0.09f, 0 }, r * 0.62f, r * 0.62f, 0.006f, 14, kSteel);
				m.cylinder(c + pe::Vec3{ 0, 0.096f, 0 }, r * 0.14f, r * 0.14f, 0.025f, 8, kAlloy);
				m.box(c + pe::Vec3{ 0, 0.103f, 0 }, { r + 0.03f, 0.008f, 0.022f }, st.harness);   // the strap holding it down
				m.box({ -0.32f, floorY + 0.05f, c.z - 0.06f }, { 0.2f, 0.05f, 0.09f }, rgb(70, 74, 60));   // tool roll
			}
		}

		// --- Steering wheel (origin at the hub; -z faces the driver) ---
		{
			MeshBuilder& s = out.steer;
			const float r = st.wheel == Wheel::Thin ? 0.172f : st.wheel == Wheel::FlatBottom ? 0.145f : 0.155f;
			const float thick = st.wheel == Wheel::Thin ? 0.011f : 0.018f;
			const float dish = st.wheel == Wheel::DeepDish ? 0.055f : st.wheel == Wheel::Thin ? 0.03f : 0.015f;
			const int segs = 28;
			const auto point = [&](int i) {
				const float a = 2 * maths::kPi * i / segs;
				float y = std::sin(a) * r;
				if (st.wheel == Wheel::FlatBottom) y = std::max(y, -r * 0.72f);
				return pe::Vec3{ std::cos(a) * r, y, 0 };
			};
			for (int i = 0; i < segs; ++i) tube(s, point(i), point(i + 1), thick, st.rim);
			const pe::Vec3 boss = { 0, 0, dish };
			const auto spoke = [&](float x, float y, float width) {
				const pe::Vec3 end = { x, y, 0 }, side = maths::unit(pe::Vec3{ -y, x, 0 }) * width;
				tube(s, boss + side, end + side, 0.007f, st.spoke, 6);
				tube(s, boss - side, end - side, 0.007f, st.spoke, 6);
				tube(s, boss, end, 0.006f, st.spoke, 6);
			};
			if (st.wheel == Wheel::Thin) { spoke(r * 0.93f, -r * 0.3f, 0.008f); spoke(-r * 0.93f, -r * 0.3f, 0.008f); }
			else {
				spoke(r, -0.005f, 0.013f); spoke(-r, -0.005f, 0.013f);
				spoke(0, st.wheel == Wheel::FlatBottom ? -r * 0.72f : -r, 0.013f);
			}
			tube(s, boss + pe::Vec3{ 0, 0, 0.035f }, boss + pe::Vec3{ 0, 0, -0.008f }, 0.044f, kBlack, 14);
			disc(s, boss + pe::Vec3{ 0, 0, -0.0095f }, 0.026f, spec.style == 5 ? kAlloy : st.marker, 14);
			for (int i = 0; i < 6; ++i) { // boss screws
				const float a = 2 * maths::kPi * i / 6;
				disc(s, boss + pe::Vec3{ std::cos(a) * 0.035f, std::sin(a) * 0.035f, -0.01f }, 0.004f, kAlloy, 6);
			}
			if (st.modern || st.wheel == Wheel::FlatBottom) // radio, pit and display buttons
				for (float sx : { 1.0f, -1.0f }) for (int i = 0; i < 2; ++i) {
					const pe::Vec3 p = { sx * (0.062f + i * 0.034f), 0.014f - i * 0.004f, dish * (1.0f - (0.062f + i * 0.034f) / r) - 0.012f };
					tube(s, p + pe::Vec3{ 0, 0, 0.012f }, p, 0.01f, i ? (sx > 0 ? kBlue : kGreen) : (sx > 0 ? kRed : kYellow), 10);
				}
			// Straight-ahead mark.
			tube(s, { -0.011f, r, 0 }, { 0.011f, r, 0 }, thick + 0.0015f, st.marker);
			out.wheelRadius = r;
		}

		// Which material each colour is.
		std::unordered_map<std::uint32_t, Tex> mats;
		for (pe::Color c : { st.carpet, st.seat, st.seatTrim, st.harness, flock, liner }) mats[key(c)] = Tex::Fabric;
		for (pe::Color c : { kAlloy, kSteel, st.cage }) mats[key(c)] = Tex::Metal;
		mats[key(bodyPost)] = Tex::Paint;
		out.pick = [mats](pe::Color c, pe::Vec3, pe::Vec3) {
			const auto it = mats.find(key(c));
			return it == mats.end() ? Tex::Plastic : it->second;
		};
	}
}
