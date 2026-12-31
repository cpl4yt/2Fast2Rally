#include "game/world.h"
#include "core/app.h"
#include "game/meshBuilder.h"
#include "core/noise.h"
#include "core/anim.h"
#include "core/flat.h"
#include "core/ui.h"
#include "core/log.h"
#include "core/settings.h"
#include "game/scenery.h"
#include <pe/render/modelFile.h>
#include <cmath>
#include <algorithm>
#include <map>

namespace rally {
	namespace {
		// The game lights its own surfaces (the engine's lighting is off, so what
		// this returns is what shows). The engine multiplies the result by the
		// material's colour, `tint`, which has to go in before the light and the
		// fog instead: so it is used here and divided out at the end.
		const char* kSurface = R"(
uniform vec3 viewPos;
uniform vec3 sunDir;
uniform vec3 sunColor;
uniform vec3 ambient;
uniform vec3 hazeColor;
uniform float fogDensity;
uniform sampler2D beams;
uniform float lampsLit;
uniform vec4 lamps[4];     // position, strength
uniform vec4 lampBeam[4];  // corner in beams, tangent of the cone's half angle, fall-off
uniform vec3 lampAhead;
uniform vec3 lampRight;
uniform vec3 lampUp;
uniform float wetness;
uniform float emissive;
uniform float overbright;   // lamps: past white, for HDR to bloom
uniform float alphaCut;
#ifdef EFFECTS
uniform float gloss;      // paint and glass: how much of the sky shows in them
uniform float relief;     // ground: depth taken from the texture's light and dark, in metres
uniform float useShadows;
#else
// Fixed at nothing, so the compiler leaves out all that hangs on them.
const float gloss = 0.0, relief = 0.0, useShadows = 0.0;
#endif
uniform vec3 skyLow;
uniform vec3 skyHigh;
// What a mirror would show looking along r.
vec3 skyAt(vec3 r) {
    vec3 sky = mix(skyLow, skyHigh, 1.0 - pow(1.0 - clamp(r.y, 0.0, 1.0), 3.0));
    return mix(sky, ambient * 0.35, clamp(-r.y * 5.0, 0.0, 1.0));
}
vec3 lampLight(vec3 n) {
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        if (lamps[i].w <= 0.0) continue;
        vec3 to = vPosition - lamps[i].xyz;
        float ahead = dot(to, lampAhead) * (i == 3 ? -1.0 : 1.0);
        if (ahead < 0.02) continue;
        vec2 p = vec2(dot(to, lampRight), dot(to, lampUp)) / (ahead * lampBeam[i].z);
        float r2 = dot(p, p);
        if (r2 >= 1.0) continue;
        vec3 pattern = textureLod(beams, lampBeam[i].xy + (p * vec2(0.25, -0.25) + 0.25), 0.0).rgb;
        float d2 = dot(to, to);
        float facing = max(dot(n, -to) / sqrt(d2), 0.0);
        sum += pattern * (1.0 - smoothstep(0.7, 1.0, r2)) * lamps[i].w * facing * 40.0 / (8.0 + d2 * lampBeam[i].w);
    }
    return sum;
}
vec4 surface() {
    // Trunks and stone have textures of their own, marked far along u (scenery.cpp).
    vec4 tex = (vUv.x > 3000.0 ? texture(extra1, vUv) : vUv.x > 1500.0 ? texture(extra0, vUv) : texture(albedo, vUv)) * vColor;
    vec4 base = tex * tint;
    if (base.a < alphaCut) discard;
    vec3 n = normalize(vNormal);
    if (!gl_FrontFacing) n = -n;
    vec3 V = normalize(viewPos - vPosition);
    vec3 flatN = n;
    if (relief > 0.0) {
        // Brighter is higher. Fades with distance, before it turns to noise.
        float h = dot(tex.rgb, vec3(0.299, 0.587, 0.114));
        float depth = relief * clamp(1.0 - length(viewPos - vPosition) / 45.0, 0.0, 1.0);
        vec3 dpx = dFdx(vPosition), dpy = dFdy(vPosition);
        vec3 r1 = cross(dpy, n), r2 = cross(n, dpx);
        float det = dot(dpx, r1);
        vec3 slope = sign(det) * (dFdx(h) * r1 + dFdy(h) * r2) * depth;
        n = normalize(abs(det) * n - slope + n * 1e-9);
    }
    float sun = useShadows > 0.0 ? sunReaching(flatN) : 1.0;
    float ndl = max(dot(n, sunDir), 0.0) * sun;
    float hemi = 0.55 + 0.45 * n.y;
    vec3 light = ambient * hemi + sunColor * ndl;
    if (lampsLit > 0.0) light += lampLight(n);
    vec3 col = base.rgb * light;
    float up = clamp(n.y, 0.0, 1.0);
    if (wetness > 0.0) {
        col *= 1.0 - 0.28 * wetness * up;
        vec3 R = reflect(-sunDir, n);
        float sp = pow(max(dot(R, V), 0.0), 20.0);
        col += sunColor * sp * 0.3 * wetness * up * sun;
        if (relief > 0.0) {
            // A film of water on the ground: the sky in it, most at a glance.
            vec3 wetN = normalize(mix(n, flatN, 0.7));
            float glance = pow(1.0 - clamp(dot(wetN, V), 0.0, 1.0), 5.0);
            col = mix(col, skyAt(reflect(-V, wetN)), wetness * up * (0.05 + 0.6 * glance));
        }
    }
    float spark = 0.0;
    if (gloss > 0.0) {
        vec3 R = reflect(-V, n);
        float glance = pow(1.0 - clamp(dot(n, V), 0.0, 1.0), 5.0);
        col = mix(col, skyAt(R), gloss * (0.08 + 0.6 * glance));
        spark = pow(max(dot(R, sunDir), 0.0), 90.0) * gloss * sun;
        col += sunColor * spark;
    }
    col = mix(col, base.rgb, emissive);
    float d = length(viewPos - vPosition);
    float f = 1.0 - exp(-pow(d * fogDensity, 1.5));
    col = mix(col, hazeColor, clamp(f, 0.0, 1.0));
    return vec4(clamp(col, 0.0, 1.0) * (1.0 + overbright + spark * (1.0 - f)) / max(tint.rgb, vec3(1.0 / 510.0)), tex.a);
}
)";

		pe::Vec3 colorVec(pe::Color c, float k = 1.0f) { return { c.r / 255.0f * k, c.g / 255.0f * k, c.b / 255.0f * k }; }

		pe::Texture makeNoiseTexture(int size, pe::Color a, pe::Color b, float scale, uint32_t seed, float grain) {
			pe::Image img = pe::Image::solid(size, size, a);
			Noise n(seed);
			Rng rng(seed);
			for (int y = 0; y < size; ++y)
				for (int x = 0; x < size; ++x) {
					// Tileable: sample noise on a torus-ish domain via wrapped coords.
					float fx = (float)x / size, fy = (float)y / size;
					float v = 0.5f + 0.5f * n.fbm(std::cos(fx * 2 * maths::kPi) * scale + std::sin(fy * 2 * maths::kPi) * 0.37f * scale,
						std::sin(fx * 2 * maths::kPi) * scale + std::cos(fy * 2 * maths::kPi) * scale, 4);
					v = std::clamp(v + (rng.uniform() - 0.5f) * grain, 0.0f, 1.0f);
					const pe::Color c = { (unsigned char)(a.r + (b.r - a.r) * v), (unsigned char)(a.g + (b.g - a.g) * v),
										 (unsigned char)(a.b + (b.b - a.b) * v), 255 };
					std::copy_n(&c.r, 4, &img.pixels[(size_t)(y * size + x) * 4]);
				}
			pe::Texture t;
			t.create(img, pe::Filter::Linear, true);
			return t;
		}

		pe::Texture loadTex(const char* path, pe::Color tint = pe::Color{}) {
			pe::Image img = pe::loadImage(path);
			if (img.empty()) img = pe::Image::solid(4, 4, tint);
			else for (size_t i = 0; i < img.pixels.size(); i += 4) {
				img.pixels[i] = (unsigned char)(img.pixels[i] * tint.r / 255);
				img.pixels[i + 1] = (unsigned char)(img.pixels[i + 1] * tint.g / 255);
				img.pixels[i + 2] = (unsigned char)(img.pixels[i + 2] * tint.b / 255);
			}
			pe::Texture t;
			t.create(img, pe::Filter::Linear, true);
			return t;
		}

		constexpr int kBeamUnit = 6;   // clear of the renderer's own textures

		// The light patterns side by side in one texture, in the order of Beam.
		pe::Texture loadBeams() {
			const int n = 256;
			pe::Image all = pe::Image::solid(n * 2, n * 2, pe::Color{ 0, 0, 0, 255 });
			const char* names[(int)Beam::Count] = { "round", "square", "spot", "tail" };
			for (int i = 0; i < (int)Beam::Count; ++i) {
				const std::string path = std::string("res/textures/light_") + names[i] + ".png";
				pe::Image img = pe::loadImage(path);
				if (img.empty()) {
					log::warn("world: could not load %s", path.c_str());
					img = pe::Image::solid(4, 4, i == (int)Beam::Tail ? pe::Color{ 160, 10, 5, 255 } : pe::Color{ 160, 152, 130, 255 });
				}
				for (int y = 0; y < n; ++y)
					for (int x = 0; x < n; ++x)
						std::copy_n(&img.pixels[(size_t)(y * img.height / n * img.width + x * img.width / n) * 4], 3,
							&all.pixels[(size_t)((y + i / 2 * n) * n * 2 + x + i % 2 * n) * 4]);
			}
			pe::Texture t;
			t.create(all);
			return t;
		}

		pe::Material makeMat(const pe::Shader& sh, const pe::Texture& tex) {
			pe::Material m;
			m.shader = &sh;
			m.texture = &tex;
			return m;
		}

		// PropKind::Flag on. Made their real size (tools/importmodels.js).
		const char* kTracksideFiles[] = { "flag", "flag_finish", "tent", "billboard", "barrier_red", "barrier_white" };
		const char* kSpectatorFiles[] = { "casual_male", "casual_female", "casual2_male", "casual2_female", "casual3_male", "casual3_female", "casual_bald" };
		const char* kMarshalFiles[] = { "worker_male", "worker_female" };
		constexpr float kGantryWidth = 12.6f;   // over its legs
	}

	Environment makeEnvironment(const std::string& envName, Weather w, TimeOfDay t) {
		Environment e{};
		bool snow = envName == "snow";
		if (t == TimeOfDay::Day) {
			e.skyTop = { 70, 130, 210, 255 };
			e.skyHorizon = { 185, 210, 235, 255 };
			e.sunDir = maths::unit(pe::Vec3{ 0.45f, 0.75f, 0.35f });
			e.sunColor = { 1.0f, 0.95f, 0.85f };
			e.ambient = { 0.48f, 0.52f, 0.62f };
			e.fogDensity = 0.0016f;
			e.lampIntensity = 0.0f;
		}
		else if (t == TimeOfDay::Dusk) {
			e.skyTop = { 38, 46, 92, 255 };
			e.skyHorizon = { 235, 135, 80, 255 };
			e.sunDir = maths::unit(pe::Vec3{ 0.85f, 0.14f, 0.2f });
			e.sunColor = { 1.0f, 0.55f, 0.32f };
			e.ambient = { 0.22f, 0.22f, 0.32f };
			e.fogDensity = 0.0019f;
			e.lampIntensity = 1.0f;
		}
		else {
			// Night: moonlight + the car's lights do the work.
			e.skyTop = { 6, 8, 18, 255 };
			e.skyHorizon = { 22, 28, 46, 255 };
			e.sunDir = maths::unit(pe::Vec3{ -0.4f, 0.6f, 0.3f });
			e.sunColor = { 0.16f, 0.19f, 0.28f };
			e.ambient = { 0.09f, 0.1f, 0.15f };
			e.fogDensity = 0.0024f;
			e.lampIntensity = 1.7f;
			e.night = true;
		}
		if (w == Weather::Overcast || w == Weather::Rain) {
			float dark = w == Weather::Rain ? 0.75f : 0.9f;
			auto gray = [&](pe::Color c, float k) {
				int g = (int)((c.r + c.g + c.b) / 3.0f);
				return pe::Color{ (unsigned char)((c.r * 0.3f + g * 0.7f) * k), (unsigned char)((c.g * 0.3f + g * 0.7f) * k), (unsigned char)((c.b * 0.3f + g * 0.7f + 6) * k), 255 };
			};
			e.skyTop = gray(e.skyTop, dark);
			e.skyHorizon = gray(e.skyHorizon, dark);
			e.sunColor = e.sunColor * (w == Weather::Rain ? 0.25f : 0.4f);
			e.ambient = e.ambient * 1.25f;
			e.fogDensity *= w == Weather::Rain ? 2.4f : 1.6f;
			if (w == Weather::Rain) {
				e.precipitation = true;
				e.snowfall = snow;
				e.wetness = snow ? 0.0f : 1.0f;
				if (t == TimeOfDay::Day) e.lampIntensity = 0.5f;
			}
		}
		if (snow) e.ambient = e.ambient * 0.95f;
		e.fogColor = e.skyHorizon;
		return e;
	}

	bool World::init() {
		if (!loadSurface()) return false;
		renderer().lighting.enabled = false;
		setEmissive(0); setAlphaCut(0.01f);

		white_.create(pe::Image::solid(4, 4, pe::Color{}));
		// White, fading out from the middle to the edge.
		pe::Image soft = pe::Image::solid(64, 64, pe::Color{});
		for (int y = 0; y < 64; ++y)
			for (int x = 0; x < 64; ++x)
				soft.pixels[(size_t)(y * 64 + x) * 4 + 3] = (unsigned char)(255 * std::clamp(1.0f - std::hypot(x - 32.0f, y - 32.0f) / 32.0f, 0.0f, 1.0f));
		particle_.create(soft);

		surfaces_.load();
		beams_ = loadBeams();
		grass_ = loadTex("res/textures/grass.png");
		gravel_ = loadTex("res/textures/gravel.png", pe::Color{ 255, 228, 195, 255 });
		dirt_ = loadTex("res/textures/dirt.png");
		// Optional photo textures (see ASSETS.md); otherwise tinted/procedural stand-ins.
		mud_ = fileExists("res/textures/mud.png") ? loadTex("res/textures/mud.png") : loadTex("res/textures/dirt.png", pe::Color{ 150, 120, 95, 255 });
		snow_ = fileExists("res/textures/snow.png") ? loadTex("res/textures/snow.png")
			: makeNoiseTexture(256, pe::Color{ 225, 232, 245, 255 }, pe::Color{ 255, 255, 255, 255 }, 3.0f, 11, 0.12f);
		snowRoad_ = fileExists("res/textures/snow_road.png") ? loadTex("res/textures/snow_road.png")
			: makeNoiseTexture(256, pe::Color{ 196, 202, 214, 255 }, pe::Color{ 238, 242, 250, 255 }, 5.0f, 12, 0.25f);
		tarmac_ = fileExists("res/textures/tarmac.png") ? loadTex("res/textures/tarmac.png")
			: makeNoiseTexture(256, pe::Color{ 48, 48, 52, 255 }, pe::Color{ 88, 88, 92, 255 }, 6.0f, 13, 0.6f);

		terrainMat_ = makeMat(shader_, grass_);
		const pe::Texture* roadTex[(int)Surface::Count] = { &tarmac_, &gravel_, &snowRoad_, &mud_, &grass_, &dirt_ };
		for (int i = 0; i < (int)Surface::Count; ++i) roadMat_[i] = makeMat(shader_, *roadTex[i]);
		shoulderMat_ = makeMat(shader_, gravel_);
		plainMat_ = makeMat(shader_, white_);
		colorMat_ = makeMat(shader_, white_);

		// Trees and rocks, near and far. All of them are one material.
		foliageMat_ = makeMat(shader_, surfaces_[Tex::Foliage]);
		bark_ = loadTex("res/textures/bark.png");
		stone_ = loadTex("res/textures/stone.png");
		foliageMat_.extra[0] = &bark_;
		foliageMat_.extra[1] = &stone_;
		// Again, now that the ground's textures are there.
		loadSurface();
		grassMat_ = foliageMat_;
		{
			pe::Image soft = pe::Image::solid(64, 64, pe::Color{});
			for (int y = 0; y < 64; ++y)
				for (int x = 0; x < 64; ++x) {
					const float dx = (x + 0.5f) / 32.0f - 1.0f, dy = (y + 0.5f) / 32.0f - 1.0f;
					const float k = std::max(0.0f, 1.0f - std::sqrt(dx * dx + dy * dy));
					soft.pixels[(size_t)(y * 64 + x) * 4 + 3] = (std::uint8_t)(255 * k * k * (3 - 2 * k));
				}
			blob_.create(soft, pe::Filter::Linear, false);
		}
		shadeMat_ = makeMat(shader_, blob_);
		shadeMat_.depthWrite = false;
		shadeMat_.doubleSided = true;
		for (int k = 0; isScenery((PropKind)k); ++k) {
			const PropKind kind = (PropKind)k;
			propModels_.emplace_back();   // keeps its place: these are drawn from scenery_
			for (int snow = 0; snow < 2; ++snow) for (int i = 0; i < kSceneryVariants; ++i) {
				Scenery& s = scenery_[snow].emplace_back();
				s.near.upload(sceneryMesh(kind, i, snow == 1, false));
				s.farData = sceneryMesh(kind, i, snow == 1, true);
				s.far.upload(s.farData);
			}
			setPropCollision(kind, sceneryCollision(kind));
		}
		pe::Material propMat = makeMat(shader_, white_);
		propMat.doubleSided = true;
		// Marker post: red/white bands.
		{
			MeshBuilder mb;
			for (int i = 0; i < 4; ++i)
				mb.cylinder({ 0, i * 0.3f, 0 }, 0.07f, 0.07f, 0.3f, 8, (i % 2) ? pe::Color{ 245, 245, 245, 255 } : pe::Color{ 210, 30, 30, 255 });
			uvsAlongFaces(mb.data, 0.8f);
			propMat.texture = &surfaces_[Tex::Paint];
			pe::Model m;
			m.create(mb.data, propMat);
			propModels_.push_back(std::move(m));
		}
		// People stand in for their two kinds: they move, so they are drawn on their own.
		for (int i = 0; i < 2; ++i) propModels_.emplace_back();
		const auto people = [&](auto& files, std::vector<std::unique_ptr<Person>>& out) {
			for (const char* name : files) {
				auto person = std::make_unique<Person>();
				const std::string path = std::string("res/models/people/") + name + ".fbx";
				if (!person->model.load(path, { "Idle", "Victory" })) { log::warn("world: could not load %s", path.c_str()); continue; }
				person->model.applyShader(&shader_);
				person->idle = person->model.findClipNamed("Idle");
				person->cheer = person->model.findClipNamed("Victory");
				person->skin = person->model.materialIndex("Skin");
				person->face = person->model.materialIndex("Face");
				person->shirt = person->model.materialIndex("Shirt");
				out.push_back(std::move(person));
			}
		};
		people(kSpectatorFiles, spectators_);
		people(kMarshalFiles, marshals_);
		const auto trackside = [&](const std::string& name) {
			pe::Model m;
			const std::string path = "res/models/trackside/" + name + ".glb";
			if (!pe::loadModel(path, m)) log::warn("world: could not load %s", path.c_str());
			for (pe::Material& mat : m.materials) { mat.shader = &shader_; mat.doubleSided = true; }
			return m;
		};
		for (const char* name : kTracksideFiles) propModels_.push_back(trackside(name));
		gantry_[0] = trackside("gantry_start");
		gantry_[1] = trackside("gantry_finish");
		{
			// A flat layer of cloud over the camera, thinning out towards its rim.
			pe::MeshData sky;
			const float radius = 4200.0f;
			const int rings = 8, sides = 32;
			for (int r = 0; r <= rings; ++r)
				for (int s = 0; s <= sides; ++s) {
					const float d = radius * r / rings, a = 2 * maths::kPi * s / sides;
					const float x = std::cos(a) * d, z = std::sin(a) * d, k = 1.0f - (float)r / rings;
					sky.vertices.push_back({ { x, 0, z }, { 0, -1, 0 }, pe::Vec2(x, z) / 2600.0f, { 255, 255, 255, (unsigned char)(255 * std::min(1.0f, k * 1.6f)) } });
				}
			for (int r = 0; r < rings; ++r)
				for (int s = 0; s < sides; ++s) {
					const std::uint32_t a = r * (sides + 1) + s, b = a + sides + 1;
					sky.indices.insert(sky.indices.end(), { a, b, b + 1, a, b + 1, a + 1 });
				}
			cloudMesh_.upload(sky);
		}
		ready_ = true;
		return true;
	}

	void World::shutdown() {
		if (!ready_) return;
		setStage(nullptr);
		propModels_.clear();
		for (auto& s : scenery_) s.clear();
		spectators_.clear();
		marshals_.clear();
		for (pe::Model& g : gantry_) g.destroy();
		cloudMesh_.destroy();
		surfaces_.destroy();
		beams_.destroy();
		for (pe::Texture* t : { &white_, &grass_, &gravel_, &dirt_, &snow_, &tarmac_, &snowRoad_, &mud_, &particle_ }) t->destroy();
		shader_.destroy();
		ready_ = false;
	}

	pe::Model& World::propModel(PropKind k) {
		int i = (int)k;
		if (i >= (int)propModels_.size()) i = 0;
		return propModels_[i];
	}

	void World::set(const char* uniform, float value) { shader_.use(); shader_.set(uniform, value); }
	void World::set(const char* uniform, pe::Vec3 value) { shader_.use(); shader_.set(uniform, value); }
	void World::setEmissive(float e) { set("emissive", e); }
	void World::setGlow(float g) { set("overbright", settings().lightingEffects ? g : 0.0f); }
	void World::setGloss(float g) { set("gloss", settings().lightingEffects ? g : 0.0f); }
	void World::setShadowed(bool on) { set("useShadows", on && settings().lightingEffects ? 1.0f : 0.0f); }

	void World::drawShadows(pe::Vec3 focus, const std::function<void()>& others) {
		pe::LightingSettings& l = renderer().lighting;
		const bool on = settings().lightingEffects && stage_ && stage_->meshesBuilt;
		l.shadows = on ? pe::ShadowQuality::Medium : pe::ShadowQuality::Off;
		l.shadowsForSurfaces = true;
		l.sunDirection = env_.sunDir;
		l.shadowExtent = 16.0f;        // crisp round the car...
		l.farShadowExtent = 90.0f;     // ...and there at all much farther out
		l.shadowStrength = 0.85f;
		// The distant scenery stands still: drawn again only every few metres.
		l.farShadowStep = 8.0f;
		renderer().drawShadows(focus, [&] {
			const pe::Mat4 I(1.0f);
			const pe::Vec2 at(focus.x, focus.z);
			// Not the ground: it hides little sun and is most of the triangles.
			if (stage_->bridgeMesh) renderer().draw(stage_->bridgeMesh, I, plainMat_);
			if (gantryMesh_) renderer().draw(gantryMesh_, I, plainMat_);
			const bool distant = renderer().drawingFarShadows();
			const float reach = distant ? l.farShadowExtent + 20.0f : l.shadowExtent * 2.0f;
			for (const PropCell& c : cells_) {
				const float away = glm::distance(at, glm::clamp(at, c.min, c.max));
				if (away > reach) continue;
				// Far off, each square's one mesh of trees and rocks is enough.
				if (distant) { if (c.far) renderer().draw(c.far, I, foliageMat_); continue; }
				for (const Prop* p : c.scenery)
					renderer().draw(sceneryOf(*p).near, maths::move(p->pos) * maths::turnY(p->yaw) * maths::size(pe::Vec3(p->scale)), foliageMat_);
				for (const Prop* p : c.others)
					if (p->kind != PropKind::Spectator && p->kind != PropKind::Marshal)
						renderer().draw(propModel(p->kind), maths::move(p->pos) * maths::turnY(p->yaw) * maths::size(pe::Vec3(p->scale)));
			}
			// What moves stays out of the far map, which is kept between frames.
			if (others && !distant) others();
		});
		setShadowed(on);
	}

	void World::setAlphaCut(float a) { set("alphaCut", a); }
	void World::setFogDensity(float d) { set("fogDensity", d); }

	void World::setStage(const Stage* stage) {
		bannerRT_.clear();
		cells_.clear();
		renderer().redrawFarShadows();
		for (pe::Mesh* m : { &gantryMesh_, &bannerQuad_, &hillsMesh_ }) m->destroy();
		stage_ = stage;
		if (!stage) return;

		env_ = makeEnvironment(stage->def.environment, stage->weather, stage->timeOfDay);
		terrainMat_.texture = stage->def.environment == "snow" ? &snow_ : &grass_;
		shoulderMat_.texture = stage->def.environment == "snow" ? &snowRoad_ : &gravel_;

		buildCells();

		// Banner textures (text rendered once).
		for (const Banner& b : stage->banners) {
			pe::RenderTarget& rt = bannerRT_.emplace_back();
			rt.create(512, 128);
			beginPicture(rt, b.color);
			pe::ui::canvas().rect({ 0, 0, 512, 10 }, pe::Color{});
			pe::ui::canvas().rect({ 0, 118, 512, 10 }, pe::Color{});
			pe::Vec2 sz = ui::measure(b.text, 84, true);
			// Creases and weave of the cloth it is printed on.
			for (int x = 0; x < 512; x += 128)
				pe::ui::canvas().image(surfaces_[Tex::Fabric], { (float)x, 0, 128, 128 }, { 0, 0, 1, 1 }, pe::Color{ 150, 150, 150, 70 });
			pe::ui::canvas().text(ui::titleFont(), b.text, { 256 - sz.x * 0.5f, 64 - sz.y * 0.5f }, pe::Color{}, 84, 1.5f);
			endPicture();
		}
		MeshBuilder q;
		// Unit quad facing -z/+z, v flipped for render textures.
		q.quad({ -0.5f, -0.5f, 0 }, { 0.5f, -0.5f, 0 }, { 0.5f, 0.5f, 0 }, { -0.5f, 0.5f, 0 }, pe::Color{}, { 1, 0 }, { 0, 0 }, { 0, 1 }, { 1, 1 });
		bannerQuad_ = q.upload();

		MeshBuilder g;
		pe::Color post = { 70, 70, 78, 255 };
		for (const Banner& b : stage->banners) {
			pe::Mat4 m = maths::move({ b.pos.x, b.pos.y, b.pos.z }) * maths::turnY(b.yaw);
			auto P = [&](pe::Vec3 l) { return maths::at(m, l); };
			if (!b.gantry) {
				float off = stage->halfWidth() + 2.2f;
				g.box(P({ -off, 1.2f, 0 }), { 0.07f, 1.2f, 0.07f }, post, b.yaw);
			}
		}
		uvsAlongFaces(g.data, 0.8f);
		gantryMesh_ = g.upload();

		// Far hills ring, hazy silhouettes beyond the playable terrain.
		{
			float minX = 1e9f, minZ = 1e9f, maxX = -1e9f, maxZ = -1e9f;
			for (auto& s : stage->samples) {
				minX = std::min(minX, s.pos.x); maxX = std::max(maxX, s.pos.x);
				minZ = std::min(minZ, s.pos.z); maxZ = std::max(maxZ, s.pos.z);
			}
			pe::Vec2 c = { (minX + maxX) * 0.5f, (minZ + maxZ) * 0.5f };
			float R = std::max(maxX - minX, maxZ - minZ) * 0.5f + 1100.0f;
			float baseY = stage->samples.empty() ? 0 : stage->samples[0].pos.y - 40.0f;
			const std::string& e = stage->def.environment;
			pe::Color col = e == "snow" ? pe::Color{ 215, 222, 236, 255 } : e == "mountain" ? pe::Color{ 105, 115, 120, 255 } : pe::Color{ 62, 88, 66, 255 };
			Noise n(stage->def.seed + 5);
			MeshBuilder h;
			int segs = 160;
			for (int i = 0; i < segs; ++i) {
				float a0 = 2 * maths::kPi * i / segs, a1 = 2 * maths::kPi * (i + 1) / segs;
				float amp = e == "mountain" ? 420.0f : 170.0f;
				float h0 = 40 + amp * (0.5f + 0.5f * n.fbm(std::cos(a0) * 3, std::sin(a0) * 3, 4));
				float h1 = 40 + amp * (0.5f + 0.5f * n.fbm(std::cos(a1) * 3, std::sin(a1) * 3, 4));
				pe::Vec3 b0 = { c.x + std::cos(a0) * R, baseY, c.y + std::sin(a0) * R };
				pe::Vec3 b1 = { c.x + std::cos(a1) * R, baseY, c.y + std::sin(a1) * R };
				pe::Vec3 t0 = { b0.x, baseY + h0, b0.z }, t1 = { b1.x, baseY + h1, b1.z };
				// Face inward (toward the stage).
				// Rounded to whole repeats round the ring; v is height, so nothing is stretched.
				const float tile = e == "forest" ? 260.0f : 700.0f, repeats = std::round(2 * maths::kPi * R / tile);
				const float u0 = repeats * i / segs, u1 = repeats * (i + 1) / segs;
				h.quad(b0, b1, t1, t0, col, { u0, 0 }, { u1, 0 }, { u1, -h1 / tile }, { u0, -h0 / tile });
			}
			hillsMesh_ = h.upload();
		}
	}

	// Built with or without the lighting effects' code, as the setting says.
	bool World::loadSurface() {
		shaderEffects_ = settings().lightingEffects;
		const std::string surface = std::string(shaderEffects_ ? "#define EFFECTS\n" : "") + kSurface;
		// Sharp road into the distance, with the effects on.
		for (pe::Texture* t : { &grass_, &gravel_, &dirt_, &mud_, &snow_, &snowRoad_, &tarmac_ }) t->setAnisotropy(shaderEffects_ ? 8 : 1);
		if (pe::Renderer3D::loadShader(shader_, surface.c_str())) return true;
		log::error("world: shader failed");
		return false;
	}

	void World::beginFrame(const pe::Camera& cam, const CarLights* lights) {
		if (shaderEffects_ != settings().lightingEffects) loadSurface();
		set("viewPos", cam.position);
		set("sunDir", env_.sunDir);
		set("sunColor", env_.sunColor);
		set("ambient", env_.ambient);
		set("hazeColor", colorVec(env_.fogColor));
		set("fogDensity", env_.fogDensity);
		const float lit = lights ? env_.lampIntensity : 0.0f;
		set("lampsLit", lit);
		if (lit > 0.0f) {
			set("lampAhead", lights->ahead);
			set("lampRight", lights->right);
			set("lampUp", lights->up);
			const char* lampNames[] = { "lamps[0]", "lamps[1]", "lamps[2]", "lamps[3]" };
			const char* beamNames[] = { "lampBeam[0]", "lampBeam[1]", "lampBeam[2]", "lampBeam[3]" };
			for (int i = 0; i < 4; ++i) {
				const CarLights::Lamp& l = lights->lamps[i];
				const int b = (int)l.beam;
				const float wide[] = { 0.75f, 0.85f, 0.45f, 1.6f }, fallOff[] = { 0.06f, 0.06f, 0.03f, 3.0f };
				shader_.set(lampNames[i], pe::Vec4(l.position, l.strength * lit));
				shader_.set(beamNames[i], pe::Vec4(b % 2 * 0.5f, b / 2 * 0.5f, wide[b], fallOff[b]));
			}
		}
		// Always bound: a shader's textures may not share a unit with another kind.
		shader_.set("beams", kBeamUnit);
		beams_.bind(kBeamUnit);
		white_.bind(0);   // leaves unit 0 the active one
		set("wetness", env_.wetness);
		set("skyLow", colorVec(env_.skyHorizon));
		set("skyHigh", colorVec(env_.skyTop));
		setGloss(0.0f);
		setShadowed(false);   // until drawShadows() has made this frame's
		set("relief", 0.0f);
		setEmissive(0.0f);
		setAlphaCut(0.01f);
	}

	void World::drawSky(const pe::Camera& cam) const {
		const float w = pe::ui::screenSize().x, h = pe::ui::screenSize().y;
		pe::Vec3 f = cam.target - cam.position;
		f.y = 0;
		f = maths::unit(f);
		pe::Vec2 hz = shapes::onScreen((cam.position + f * 2000.0f), cam);
		const float hy = std::clamp(std::trunc(hz.y), 0.0f, h);
		shapes::gradientV({ 0, 0, w, std::max(1.0f, hy) }, env_.skyTop, env_.skyHorizon);
		pe::ui::canvas().rect({ 0, hy, w, h - hy }, env_.skyHorizon);
		if (env_.night && !env_.precipitation) {
			// Stars: fixed directions on the sky dome, projected each frame.
			static std::vector<pe::Vec3> stars;
			if (stars.empty()) {
				Rng r(77);
				for (int i = 0; i < 500; ++i) {
					float a = r.range(0, 2 * maths::kPi), y = r.range(0.08f, 1.0f);
					float rr = std::sqrt(1 - y * y);
					stars.push_back({ std::cos(a) * rr, y, std::sin(a) * rr });
				}
			}
			pe::Vec3 fwd0 = maths::unit(cam.target - cam.position);
			for (size_t i = 0; i < stars.size(); ++i) {
				if (glm::dot(stars[i], fwd0) < 0.2f) continue;
				pe::Vec2 sp = shapes::onScreen((cam.position + stars[i] * 1500.0f), cam);
				if (sp.y > hy) continue;
				const float twinkle = 0.75f + 0.25f * std::sin((float)pe::Window::time() * (1.5f + (i % 5)) + i * 1.7f);
				unsigned char b = (unsigned char)((120 + (i * 37) % 135) * twinkle);
				pe::ui::canvas().rect(shapes::pixels(sp.x, sp.y, (i % 7 == 0) ? 2.0f : 1.0f, (i % 7 == 0) ? 2.0f : 1.0f), pe::Color{ b, b, (unsigned char)std::min(255, b + 20), 255 });
			}
			return;
		}
		// Sun glow.
		pe::Vec3 sunW = cam.position + env_.sunDir * 2000.0f;
		pe::Vec3 toSun = sunW - cam.position;
		pe::Vec3 fwd = maths::unit(cam.target - cam.position);
		if (glm::dot(toSun, fwd) > 0) {
			pe::Vec2 sp = shapes::onScreen(sunW, cam);
			float k = env_.sunColor.x;
			pe::Color glow = { 255, (unsigned char)(220 * std::min(1.0f, env_.sunColor.y / std::max(0.01f, k))), 170, (unsigned char)(120 * std::min(1.0f, k)) };
			const float r = h * 0.18f;
			pe::ui::canvas().image(particle_, { sp.x - r, sp.y - r, r * 2, r * 2 }, { 0, 0, 1, 1 }, glow);
			pe::ui::canvas().circle(sp, h * 0.022f, pe::Color{ 255, 250, 230, (unsigned char)(255 * std::min(1.0f, k * 1.2f)) });
		}
	}

	void World::drawClouds(const pe::Camera& cam) {
		pe::Material m = colorMat_;
		m.texture = &surfaces_[Tex::Clouds];
		m.doubleSided = true;
		m.depthWrite = false;
		// Lit by the sky they are in: a little brighter than the horizon.
		const auto lift = [](unsigned char c) { return (unsigned char)(c + (255 - c) * (c / 255.0f) * 0.6f); };
		const pe::Color h = env_.skyHorizon;
		m.color = { lift(h.r), lift(h.g), lift(h.b), 215 };
		setFogDensity(0.0f);
		setEmissive(1.0f);
		renderer().draw(cloudMesh_, maths::move(cam.position + pe::Vec3(0, 520, 0)), m);
		setEmissive(0.0f);
		setFogDensity(env_.fogDensity);
	}

	namespace {
		void addShade(pe::MeshData& to, const Stage& stage, pe::Vec3 at, float radius, float strength);
	}

	void World::drawStage(const pe::Camera& cam, float drawDistance) {
		if (!stage_ || !stage_->meshesBuilt) return;
		pe::Vec3 fwd = maths::unit(cam.target - cam.position);
		pe::Mat4 I = pe::Mat4(1.0f);

		pe::Material bothSides = plainMat_;
		bothSides.doubleSided = true;
		const auto plain = [&](Tex t) {
			pe::Material m = plainMat_;
			m.texture = &surfaces_[t];
			return m;
		};
		// Nearest first: what they hide isn't shaded.
		static std::vector<std::pair<float, const TerrainChunk*>> ground;
		ground.clear();
		for (const TerrainChunk& c : stage_->chunks) {
			pe::Vec3 center = (c.bounds.min + c.bounds.max) * 0.5f;
			float radius = glm::distance(c.bounds.min, c.bounds.max) * 0.5f;
			pe::Vec3 to = center - cam.position;
			float dist = glm::length(to);
			if (dist - radius > drawDistance) continue;
			if (glm::dot(to, fwd) < -radius) continue;
			ground.push_back({ dist, &c });
		}
		std::sort(ground.begin(), ground.end());
		const bool deep = settings().lightingEffects;
		set("relief", deep ? 0.05f : 0.0f);
		for (const auto& [dist, c] : ground) renderer().draw(c->mesh, I, terrainMat_);
		set("relief", deep ? 0.035f : 0.0f);
		for (int i = 0; i < (int)Surface::Count; ++i)
			if (stage_->roadMesh[i]) renderer().draw(stage_->roadMesh[i], I, roadMat_[i]);
		if (stage_->shoulderMesh) renderer().draw(stage_->shoulderMesh, I, shoulderMat_);
		set("relief", 0.0f);
		if (stage_->markingsMesh) renderer().draw(stage_->markingsMesh, I, plain(Tex::RoadPaint));
		if (stage_->bridgeMesh) renderer().draw(stage_->bridgeMesh, I, plain(stage_->def.environment == "mountain" ? Tex::Concrete : Tex::Wood));
		if (gantryMesh_) renderer().draw(gantryMesh_, I, plain(Tex::Metal));

		for (const Banner& b : stage_->banners)
			if (b.gantry) renderer().draw(gantry_[&b == &stage_->banners.front() ? 0 : 1], maths::move({ b.pos.x, b.pos.y - 0.2f, b.pos.z }) * maths::turnY(b.yaw) * maths::size({ (b.width + 1.6f) / kGantryWidth, 1.0f, 1.0f }), pe::Color{});

		// Banners.
		setEmissive(0.35f);
		for (size_t i = 0; i < stage_->banners.size() && i < bannerRT_.size(); ++i) {
			const Banner& b = stage_->banners[i];
			// They swing from their top edge.
			const float gust = (float)pe::Window::time() * 1.7f + b.pos.x;
			const pe::Mat4 swing = maths::move({ 0, 0.5f, 0 }) * maths::turnX((b.gantry ? 0.05f : 0.14f) * (std::sin(gust) + 0.4f * std::sin(gust * 2.7f))) * maths::move({ 0, -0.5f, 0 });
			bothSides.texture = &bannerRT_[i].color();
			pe::Mat4 m;
			if (b.gantry) {
				m = maths::move({ 0, 4.9f, 0 }) * maths::size({ b.width - 0.6f, 1.3f, 1.3f }) * swing;
			}
			else {
				float off = stage_->halfWidth() + 2.2f;
				m = maths::move({ -off, 2.5f, -0.05f }) * maths::size({ 2.6f, 0.65f, 0.65f }) * swing;
			}
			m = maths::move({ b.pos.x, b.pos.y, b.pos.z }) * maths::turnY(b.yaw) * m;
			renderer().draw(bannerQuad_, m, bothSides);
		}
		setEmissive(0.0f);

		// Soft dark under things, and grass at the roadside, near enough to see.
		if (settings().lightingEffects) {
			const pe::Vec2 eye(cam.position.x, cam.position.z);
			for (const PropCell& c : cells_) {
				const float away = glm::distance(eye, glm::clamp(eye, c.min, c.max));
				if (away > 70.0f) continue;
				if (c.shade) renderer().draw(c.shade, I, shadeMat_);
				if (c.grass && away < 40.0f) renderer().draw(c.grass, I, grassMat_);
			}
			// Under the car, fading as it leaves the ground.
			const float clear = carPos_.y - stage_->visualHeightAt(carPos_.x, carPos_.z);
			const float strength = 0.6f * std::clamp(1.0f - (clear - 0.6f) / 1.5f, 0.0f, 1.0f);
			if (strength > 0.01f) {
				pe::MeshData under;
				addShade(under, *stage_, carPos_, 2.3f, strength);
				carShade_.upload(under);
				renderer().draw(carShade_, I, shadeMat_);
			}
		}

		drawProps(cam, drawDistance);

		// Last, so what is in front of them costs nothing twice.
		drawClouds(cam);
		// Far hills: much thinner fog so they read as distant silhouettes.
		if (hillsMesh_) {
			setFogDensity(env_.fogDensity * 0.18f);
			setEmissive(0.55f);
			bothSides.texture = &surfaces_[stage_->def.environment == "forest" ? Tex::HillsForest : Tex::HillsRock];
			renderer().draw(hillsMesh_, I, bothSides);
			setEmissive(0.0f);
			setFogDensity(env_.fogDensity);
		}
	}

	const World::Scenery& World::sceneryOf(const Prop& p) const {
		return scenery_[stage_->def.environment == "snow"][(int)p.kind * kSceneryVariants + sceneryVariant(p)];
	}

	namespace {
		// A soft round patch laid on the ground, following it.
		void addShade(pe::MeshData& to, const Stage& stage, pe::Vec3 at, float radius, float strength) {
			const uint32_t first = (uint32_t)to.vertices.size();
			for (int j = 0; j < 3; ++j)
				for (int i = 0; i < 3; ++i) {
					pe::Vertex v{};
					v.position = { at.x + (i - 1) * radius, 0.0f, at.z + (j - 1) * radius };
					v.position.y = stage.visualHeightAt(v.position.x, v.position.z) + 0.04f;
					v.normal = { 0.0f, 1.0f, 0.0f };
					v.uv = { i * 0.5f, j * 0.5f };
					v.color = { 0, 0, 0, (unsigned char)(255 * strength) };
					to.vertices.push_back(v);
				}
			for (int j = 0; j < 2; ++j)
				for (int i = 0; i < 2; ++i) {
					const uint32_t a = first + j * 3 + i;
					for (uint32_t k : { a, a + 3, a + 1, a + 1, a + 3, a + 4 }) to.indices.push_back(k);
				}
		}

		// A few blades, each one triangle. The same every time for the same seed.
		void addTuft(pe::MeshData& to, pe::Vec3 at, uint32_t seed) {
			Rng rng(seed);
			for (int b = 0; b < 6; ++b) {
				const float turn = rng.range(0.0f, 2 * maths::kPi), tall = rng.range(0.16f, 0.42f), wide = rng.range(0.018f, 0.032f);
				const pe::Vec3 out(std::cos(turn), 0.0f, std::sin(turn)), side(-out.z, 0.0f, out.x);
				const pe::Vec3 foot = at + out * rng.range(0.0f, 0.16f);
				const int shade = (int)rng.range(0.0f, 34.0f);
				const uint32_t first = (uint32_t)to.vertices.size();
				const pe::Vec3 p[3] = { foot - side * wide, foot + side * wide, foot + out * tall * 0.45f + pe::Vec3(0.0f, tall, 0.0f) };
				for (int k = 0; k < 3; ++k) {
					pe::Vertex v{};
					v.position = p[k];
					v.normal = { 0.0f, 1.0f, 0.0f };   // lit like the ground it grows from
					v.uv = { 0.0f, 0.0f };             // the plain corner of foliage.png
					const int up = k == 2 ? 46 : 0;
					v.color = { (unsigned char)(62 + shade + up), (unsigned char)(84 + shade + up), (unsigned char)(34 + shade / 2), 255 };
					to.vertices.push_back(v);
				}
				// Both windings, so it is lit from above whichever way it is seen: a
				// double-sided surface would turn the normal down on its back.
				for (uint32_t k : { 0u, 1u, 2u, 0u, 2u, 1u }) to.indices.push_back(first + k);
			}
		}
	}

	// Sorts the stage's props into squares, with the far trees of each in one mesh.
	void World::buildCells() {
		constexpr float kCell = 48.0f;
		std::map<std::pair<int, int>, PropCell> grid;
		std::map<std::pair<int, int>, pe::MeshData> meshes, grass, shade;
		const auto cellOf = [&](pe::Vec3 p) {
			const std::pair<int, int> at = { (int)std::floor(p.x / kCell), (int)std::floor(p.z / kCell) };
			PropCell& c = grid[at];
			c.min = pe::Vec2((float)at.first, (float)at.second) * kCell;
			c.max = c.min + pe::Vec2(kCell);
			return at;
		};
		for (const Prop& p : stage_->props) {
			// Darker where it stands on the ground.
			float round = 0.0f;
			if (isTree(p.kind)) round = 1.5f;
			else if (p.kind == PropKind::Bush) round = 0.9f;
			else if (isScenery(p.kind)) round = 1.1f;
			else if (p.kind == PropKind::Post) round = 0.3f;
			else if (p.kind == PropKind::Spectator || p.kind == PropKind::Marshal) round = 0.45f;
			if (round > 0.0f) addShade(shade[cellOf(p.pos)], *stage_, p.pos, round * p.scale, 0.55f);
			const std::pair<int, int> at = { (int)std::floor(p.pos.x / kCell), (int)std::floor(p.pos.z / kCell) };
			PropCell& c = grid[at];
			c.min = pe::Vec2((float)at.first, (float)at.second) * kCell;
			c.max = c.min + pe::Vec2(kCell);
			if (!isScenery(p.kind)) { c.others.push_back(&p); continue; }
			c.scenery.push_back(&p);
			appendMesh(meshes[at], sceneryOf(p).farData, maths::move(p.pos) * maths::turnY(p.yaw) * maths::size(pe::Vec3(p.scale)), p.tint);
		}
		// Grass along the verges, where there is earth for it.
		if (stage_->def.environment != "snow") {
			const float half = stage_->halfWidth();
			uint32_t seed = 9001;
			for (const RoadSample& s : stage_->samples) {
				for (int i = 0; i < 9; ++i) {
					Rng rng(seed += 7);
					const float off = (i % 2 ? 1.0f : -1.0f) * (half + 0.9f + std::pow(rng.uniform(), 1.6f) * 4.5f);
					pe::Vec3 p = { s.pos.x + s.right.x * off + rng.range(-0.5f, 0.5f), 0.0f, s.pos.z + s.right.y * off + rng.range(-0.5f, 0.5f) };
					// Not on a bridge, a road that doubles back, or rock.
					const Surface under = stage_->surfaceAt(p.x, p.z);
					if (s.bridge || (under != Surface::Grass && under != Surface::Dirt)) continue;
					p.y = stage_->visualHeightAt(p.x, p.z) - 0.02f;
					addTuft(grass[cellOf(p)], p, seed);
				}
			}
		}
		for (auto& [at, c] : grid) {
			if (const auto mesh = meshes.find(at); mesh != meshes.end()) c.far.upload(mesh->second);
			if (const auto mesh = grass.find(at); mesh != grass.end()) c.grass.upload(mesh->second);
			if (const auto mesh = shade.find(at); mesh != shade.end()) c.shade.upload(mesh->second);
			cells_.push_back(std::move(c));
		}
	}

	void World::drawProps(const pe::Camera& cam, float drawDistance) {
		const Settings& cfg = settings();
		static const float treeRange[] = { 25.0f, 60.0f, 110.0f, 180.0f }, crowdRange[] = { 0.0f, 80.0f, 300.0f };
		const float full = treeRange[std::clamp(cfg.treeDetail, 0, 3)];   // whole, swaying trees up to here
		const float people = std::min(drawDistance, crowdRange[std::clamp(cfg.crowdDetail, 0, 2)]), furniture = std::min(drawDistance, 400.0f);
		const pe::Vec3 fwd = maths::unit(cam.target - cam.position);
		const pe::Vec2 eye(cam.position.x, cam.position.z);
		const float now = (float)pe::Window::time(), wind = env_.precipitation ? 2.2f : 1.0f;
		flashes_.clear();

		static std::vector<std::pair<float, const PropCell*>> seen;   // nearest first
		seen.clear();
		for (const PropCell& c : cells_) {
			const float away = glm::distance(eye, glm::clamp(eye, c.min, c.max));
			if (away > drawDistance) continue;
			const pe::Vec2 middle = (c.min + c.max) * 0.5f - eye;
			if (middle.x * fwd.x + middle.y * fwd.z < -50.0f) continue;   // all behind
			seen.push_back({ away, &c });
		}
		std::sort(seen.begin(), seen.end());

		for (const auto& [away, c] : seen) {
			if (away > full) { if (c->far) renderer().draw(c->far, pe::Mat4(1.0f), foliageMat_); }
			else for (const Prop* p : c->scenery) {
				const pe::Vec3 to = p->pos - cam.position;
				if (glm::dot(to, fwd) < -16.0f) continue;
				const pe::Mat4 stand = maths::turnY(p->yaw) * maths::size(pe::Vec3(p->scale));
				if (to.x * to.x + to.z * to.z > full * full) { renderer().draw(sceneryOf(*p).far, maths::move(p->pos) * stand, foliageMat_, p->tint); continue; }
				pe::Mat4 lean(1.0f);   // sideways in proportion to height, so the roots stay put
				if (isTree(p->kind)) {
					const float gust = now * 1.1f + p->pos.x * 0.06f + p->pos.z * 0.045f;
					const float bend = 0.011f * wind * (0.5f + std::sin(gust) + 0.4f * std::sin(gust * 2.6f + p->yaw));
					lean[1][0] = bend; lean[1][2] = bend * 0.6f;
				}
				renderer().draw(sceneryOf(*p).near, maths::move(p->pos) * lean * stand, foliageMat_, p->tint);
			}
			if (away > furniture) continue;
			for (const Prop* p : c->others) {
				const pe::Vec3 to = p->pos - cam.position;
				const bool person = p->kind == PropKind::Spectator || p->kind == PropKind::Marshal;
				const float range = person ? people : furniture;
				if (to.x * to.x + to.z * to.z > range * range || glm::dot(to, fwd) < -16.0f) continue;
				if (person) drawPerson(*p, now);
				else renderer().draw(propModel(p->kind), maths::move(p->pos) * maths::turnY(p->yaw) * maths::size(pe::Vec3(p->scale)), p->tint);
			}
		}
	}

	void World::drawPerson(const Prop& p, float now) {
		const bool marshal = p.kind == PropKind::Marshal;
		auto& cast = marshal ? marshals_ : spectators_;
		if (cast.empty()) return;
		// Who they are comes from where they stand, so they are the same for everyone.
		const float phase = p.pos.x * 1.7f + p.pos.z;
		const unsigned who = (unsigned)(std::fabs(phase) * 37.0f);
		Person& person = *cast[who % cast.size()];

		// They turn to watch the car, and cheer as it comes past.
		const pe::Vec3 toCar = carPos_ - p.pos;
		const float away = std::sqrt(toCar.x * toCar.x + toCar.z * toCar.z);
		const float turn = std::remainder(std::atan2(toCar.x, toCar.z) - p.yaw, 2 * maths::kPi);
		const float yaw = p.yaw + turn * (1.0f - anim::smooth((away - 70.0f) / 40.0f));
		const bool cheers = !marshal && person.cheer >= 0 && away < 38.0f + (float)(who % 25);

		static const pe::Color skins[] = { { 241, 205, 178, 255 }, { 224, 178, 142, 255 }, { 198, 145, 106, 255 }, { 150, 101, 70, 255 }, { 98, 65, 47, 255 } };
		person.model.setMaterialColor(person.skin, skins[who / 7 % 5]);
		person.model.setMaterialColor(person.face, pe::Color{ 38, 30, 28, 255 });
		if (!marshal) person.model.setMaterialColor(person.shirt, p.tint);
		person.model.drawPosed(renderer(), cheers ? person.cheer : person.idle, now * (0.9f + (who % 5) * 0.06f) + phase, p.pos, yaw * maths::kRadToDeg, 1.75f * p.scale);

		// Now and then a camera goes off.
		const float beat = now * 1.6f + std::fabs(phase) * 0.37f, slot = std::floor(beat);
		const float chance = std::fabs(std::sin(slot * 12.9898f + phase * 78.233f));
		if (cheers && chance < 0.10f && beat - slot < 0.12f) flashes_.push_back({ p.pos.x, p.pos.y + 1.5f * p.scale, p.pos.z });
	}

	void World::drawAmbient(const pe::Camera& cam, float light) {
		const bool life = settings().ambientLife;
		const float now = (float)pe::Window::time();
		const pe::Vec3 right = maths::unit(glm::cross(cam.target - cam.position, cam.up)), up(0, 1, 0);
		const auto glow = [&](pe::Vec3 p, float size, pe::Color c) {
			const pe::Vec3 x = right * size, y = up * size;
			flat::quad(p - x - y, p + x - y, p + x + y, p - x + y, c);
		};
		const std::string env = stage_ ? stage_->def.environment : std::string("forest");
		const auto lit = [&](int r, int g, int b) { return pe::Color{ (unsigned char)(r * light), (unsigned char)(g * light), (unsigned char)(b * light), 255 }; };

		// Two flocks wheeling overhead.
		if (life && stage_ && !env_.night && !env_.precipitation) {
			for (int flock = 0; flock < 2; ++flock) {
				const float a = now * 0.06f * (flock ? -1.0f : 1.0f) + flock * 2.4f;
				const pe::Vec3 mid = pe::Vec3{ cam.position.x, cam.position.y + 38.0f + 14.0f * flock, cam.position.z } + pe::Vec3{ std::cos(a), 0, std::sin(a) } * (110.0f + 50.0f * flock);
				const pe::Vec3 ahead = pe::Vec3{ -std::sin(a), 0, std::cos(a) } * (flock ? -1.0f : 1.0f), side = { ahead.z, 0, -ahead.x };
				for (int i = 0; i < 9; ++i) {
					// In a V behind the leader.
					const float row = (float)((i + 1) / 2), wing = (i % 2) ? 1.0f : -1.0f;
					const pe::Vec3 p = mid - ahead * (row * 3.0f) + side * (wing * row * 2.6f) + up * (0.8f * std::sin(now * 0.9f + i));
					const float flap = std::sin(now * 8.0f + i * 1.3f) * 0.7f;
					const pe::Color c = lit(40, 42, 50);
					for (float s : { -1.0f, 1.0f }) {
						const pe::Vec3 tip = p + side * (s * 1.1f) + up * (flap * 0.9f) - ahead * 0.25f;
						flat::quad(p + ahead * 0.35f, tip, tip, p - ahead * 0.35f, c);
					}
				}
			}
			flat::draw();
		}
		// Leaves on the wind, round the camera. Each has a fixed path that wraps.
		if (life && env != "snow" && !env_.precipitation) {
			const float size = 28.0f;
			const auto wrap = [&](float v, float middle) { return middle + std::remainder(v - middle, size); };
			for (int i = 0; i < (env == "forest" ? 70 : 25); ++i) {
				const float a = i * 2.39996f, speed = 0.7f + (i % 7) * 0.09f;
				pe::Vec3 p = { i * 7.31f + now * 1.5f * speed + std::sin(now * 1.1f + a), i * 3.77f - now * 0.9f * speed, i * 11.13f + now * 0.8f * speed + std::cos(now * 0.9f + a) };
				p = { wrap(p.x, cam.position.x), wrap(p.y, cam.position.y + 6.0f), wrap(p.z, cam.position.z) };
				if (glm::distance(p, cam.position) < 2.5f) continue;   // not in the driver's face
				const float t = now * (2.0f + i % 3) + a;
				const pe::Vec3 x = pe::Vec3{ std::cos(t), 0.4f * std::sin(t * 1.3f), std::sin(t) } * 0.055f, y = pe::Vec3{ -std::sin(t) * 0.5f, std::cos(t * 0.8f), std::cos(t) * 0.5f } * 0.04f;
				const int kind = i % 3;
				flat::quad(p - x, p - y, p + x, p + y, kind == 0 ? lit(196, 120, 40) : kind == 1 ? lit(170, 150, 50) : lit(110, 130, 50));
			}
			flat::draw();
		}
		// Fireflies over the ground at night.
		if (life && env_.night && env == "forest" && !env_.precipitation) {
			for (int i = 0; i < 45; ++i) {
				const float a = i * 2.39996f, size = 50.0f;
				float x = i * 13.7f + 1.5f * std::sin(now * 0.5f + a), z = i * 29.3f + 1.5f * std::cos(now * 0.4f + a);
				x = cam.position.x + std::remainder(x - cam.position.x, size); z = cam.position.z + std::remainder(z - cam.position.z, size);
				const float y = (stage_ ? stage_->heightAt(x, z) : 0.0f) + 1.0f + 0.6f * std::sin(now * 0.8f + a * 3);
				const float pulse = std::max(0.0f, std::sin(now * 1.7f + a * 5));
				if (glm::distance({ x, y, z }, cam.position) < 3.0f) continue;   // not in the car
				glow({ x, y, z }, 0.09f, { 190, 255, 90, (unsigned char)(230 * pulse) });
			}
		}
		for (const pe::Vec3& f : flashes_) glow(f, 1.1f, { 255, 255, 255, 255 });
		flat::draw(&particle_, true, false);
	}

	void World::drawWater() {
		if (!stage_ || !stage_->waterMesh) return;
		pe::Material bothSides = plainMat_;
		bothSides.doubleSided = true;
		bothSides.texture = &surfaces_[Tex::Water];
		renderer().draw(stage_->waterMesh, pe::Mat4(1.0f), bothSides);
	}
}
