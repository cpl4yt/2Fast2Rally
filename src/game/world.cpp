#include "game/world.h"
#include "core/app.h"
#include "game/meshBuilder.h"
#include "core/noise.h"
#include "core/ui.h"
#include "core/log.h"
#include <pe/render/modelFile.h>
#include <cmath>
#include <algorithm>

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
uniform vec3 lampPos;
uniform vec3 lampDir;
uniform float lampIntensity;
uniform float wetness;
uniform float emissive;
uniform float alphaCut;
vec4 surface() {
    vec4 tex = texture(albedo, vUv) * vColor;
    vec4 base = tex * tint;
    if (base.a < alphaCut) discard;
    vec3 n = normalize(vNormal);
    if (!gl_FrontFacing) n = -n;
    vec3 V = normalize(viewPos - vPosition);
    float ndl = max(dot(n, sunDir), 0.0);
    float hemi = 0.55 + 0.45 * n.y;
    vec3 light = ambient * hemi + sunColor * ndl;
    vec3 toL = lampPos - vPosition;
    float dist = length(toL);
    vec3 L = toL / max(dist, 0.001);
    float spot = smoothstep(0.80, 0.94, dot(-L, lampDir));
    float lamp = lampIntensity * spot * max(dot(n, L), 0.0) * 40.0 / (8.0 + dist * dist * 0.06);
    light += vec3(1.0, 0.95, 0.82) * lamp;
    vec3 col = base.rgb * light;
    float up = clamp(n.y, 0.0, 1.0);
    if (wetness > 0.0) {
        col *= 1.0 - 0.28 * wetness * up;
        vec3 R = reflect(-sunDir, n);
        float sp = pow(max(dot(R, V), 0.0), 20.0);
        col += sunColor * sp * 0.3 * wetness * up;
    }
    col = mix(col, base.rgb, emissive);
    float d = length(viewPos - vPosition);
    float f = 1.0 - exp(-pow(d * fogDensity, 1.5));
    col = mix(col, hazeColor, clamp(f, 0.0, 1.0));
    return vec4(clamp(col, 0.0, 1.0) / max(tint.rgb, vec3(1.0 / 510.0)), tex.a);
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

		pe::Material makeMat(const pe::Shader& sh, const pe::Texture& tex) {
			pe::Material m;
			m.shader = &sh;
			m.texture = &tex;
			return m;
		}

		struct PropFile { const char* path; float height; };
		const PropFile kPropFiles[] = {
			{ "res/models/pine1.glb", 13.0f }, { "res/models/pine2.glb", 11.0f },
			{ "res/models/birch1.glb", 11.0f }, { "res/models/birch2.glb", 10.0f },
			{ "res/models/oak1.glb", 9.5f }, { "res/models/oak2.glb", 8.5f },
			{ "res/models/deadTree2.glb", 8.0f },
			{ "res/models/rock1.glb", 1.3f }, { "res/models/rock2.glb", 1.2f },
			{ "res/models/rock3.glb", 1.1f }, { "res/models/rock4.glb", 1.4f },
			{ "res/models/stump.glb", 0.6f }, { "res/models/log.glb", 0.5f },
			{ "res/models/grassTall.glb", 0.8f },
		};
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
		if (!pe::Renderer3D::loadShader(shader_, kSurface)) { log::error("world: shader failed"); return false; }
		renderer().lighting.enabled = false;
		setEmissive(0); setAlphaCut(0.01f);

		white_.create(pe::Image::solid(4, 4, pe::Color{}));
		// White, fading out from the middle to the edge.
		pe::Image soft = pe::Image::solid(64, 64, pe::Color{});
		for (int y = 0; y < 64; ++y)
			for (int x = 0; x < 64; ++x)
				soft.pixels[(size_t)(y * 64 + x) * 4 + 3] = (unsigned char)(255 * std::clamp(1.0f - std::hypot(x - 32.0f, y - 32.0f) / 32.0f, 0.0f, 1.0f));
		particle_.create(soft);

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

		// Prop models (from Prairie), normalised to sensible real-world sizes.
		for (const PropFile& pf : kPropFiles) {
			pe::ModelData data;
			pe::Model m;
			float s = 1.0f, yo = 0.0f;
			if (pe::loadModelData(pf.path, data) && m.create(data)) {
				pe::Bounds bb = data.bounds();
				float h = bb.max.y - bb.min.y;
				if (h > 0.001f) s = pf.height / h;
				yo = -bb.min.y * s;
				for (pe::Material& mat : m.materials) { mat.shader = &shader_; mat.doubleSided = true; }
			}
			else log::warn("world: could not load %s", pf.path);
			propModels_.push_back(std::move(m));
			propScale_.push_back(s);
			propYOffset_.push_back(yo);

			// Collision size from the model itself.
			PropKind kind = (PropKind)(propModels_.size() - 1);
			if (!data.empty() && kind != PropKind::GrassTall) {
				pe::Bounds bb = data.bounds();
				bool tree = kind <= PropKind::DeadTree;
				if (tree) {
					// Trunk radius: vertices in a band above the root flare,
					// 35th percentile of their distance from the trunk axis.
					std::vector<float> d;
					for (const pe::ModelData::Part& part : data.parts) {
						for (const pe::Vertex& vertex : part.mesh.vertices) {
							const pe::Vec3 p = vertex.position;
							float y = p.y * s + yo;
							if (y < 1.0f || y > 2.6f) continue;
							d.push_back(std::sqrt(p.x * p.x + p.z * p.z) * s);
						}
					}
					float r = 0.3f;
					if (!d.empty()) {
						std::sort(d.begin(), d.end());
						r = d[(size_t)(d.size() * 0.35f)];
					}
					r = std::clamp(r, 0.12f, 1.1f); // the big pines really are ~2 m across
					setPropCollision(kind, { r, r, 6.0f });
					log::info("world: %s trunk radius %.2f m", pf.path, r);
				}
				else {
					float hx = (bb.max.x - bb.min.x) * 0.5f * s * 0.85f, hz = (bb.max.z - bb.min.z) * 0.5f * s * 0.85f;
					setPropCollision(kind, { hx, hz, (bb.max.y - bb.min.y) * s });
				}
			}
		}
		pe::Material propMat = makeMat(shader_, white_);
		propMat.doubleSided = true;
		// Marker post: red/white bands.
		{
			MeshBuilder mb;
			for (int i = 0; i < 4; ++i)
				mb.cylinder({ 0, i * 0.3f, 0 }, 0.07f, 0.07f, 0.3f, 8, (i % 2) ? pe::Color{ 245, 245, 245, 255 } : pe::Color{ 210, 30, 30, 255 });
			pe::Model m;
			m.create(mb.data, propMat);
			propModels_.push_back(std::move(m)); propScale_.push_back(1.0f); propYOffset_.push_back(0.0f);
		}
		// Spectators: tinted body + untinted head.
		{
			MeshBuilder body;
			pe::Color legs = { 55, 58, 70, 255 };
			body.box({ -0.12f, 0.45f, 0 }, { 0.09f, 0.45f, 0.1f }, legs);
			body.box({ 0.12f, 0.45f, 0 }, { 0.09f, 0.45f, 0.1f }, legs);
			body.box({ 0, 1.2f, 0 }, { 0.26f, 0.33f, 0.15f }, pe::Color{});
			body.box({ -0.33f, 1.18f, 0 }, { 0.07f, 0.3f, 0.08f }, pe::Color{});
			body.box({ 0.33f, 1.18f, 0 }, { 0.07f, 0.3f, 0.08f }, pe::Color{});
			spectatorBody_.create(body.data, propMat);
			propMat.color = { 225, 185, 160, 255 };
			spectatorHead_.create(pe::MeshData::sphere(0.13f, 8, 8), propMat);
			propModels_.emplace_back();   // drawn as those two propScale_.push_back(1.0f); propYOffset_.push_back(0.0f);
		}
		ready_ = true;
		return true;
	}

	void World::shutdown() {
		if (!ready_) return;
		setStage(nullptr);
		propModels_.clear();
		spectatorBody_.destroy();
		spectatorHead_.destroy();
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
	void World::setAlphaCut(float a) { set("alphaCut", a); }
	void World::setFogDensity(float d) { set("fogDensity", d); }

	void World::setStage(const Stage* stage) {
		bannerRT_.clear();
		for (pe::Mesh* m : { &gantryMesh_, &bannerQuad_, &hillsMesh_ }) m->destroy();
		stage_ = stage;
		if (!stage) return;

		env_ = makeEnvironment(stage->def.environment, stage->weather, stage->timeOfDay);
		terrainMat_.texture = stage->def.environment == "snow" ? &snow_ : &grass_;
		shoulderMat_.texture = stage->def.environment == "snow" ? &snowRoad_ : &gravel_;

		// Banner textures (text rendered once).
		for (const Banner& b : stage->banners) {
			pe::RenderTarget& rt = bannerRT_.emplace_back();
			rt.create(512, 128);
			beginPicture(rt, b.color);
			pe::ui::canvas().rect({ 0, 0, 512, 10 }, pe::Color{});
			pe::ui::canvas().rect({ 0, 118, 512, 10 }, pe::Color{});
			pe::Vec2 sz = ui::measure(b.text, 84, true);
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
			if (b.gantry) {
				float hw = b.width * 0.5f;
				for (float sx : { -hw, hw }) {
					pe::Vec3 c = P({ sx, 2.8f, 0 });
					g.box(c, { 0.18f, 2.8f, 0.18f }, post, b.yaw);
				}
				g.box(P({ 0, 5.75f, 0 }), { hw + 0.2f, 0.18f, 0.2f }, post, b.yaw);
			}
			else {
				float off = stage->halfWidth() + 2.2f;
				g.box(P({ -off, 1.2f, 0 }), { 0.07f, 1.2f, 0.07f }, post, b.yaw);
			}
		}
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
				h.quad(b0, b1, t1, t0, col);
			}
			hillsMesh_ = h.upload();
		}
	}

	void World::beginFrame(const pe::Camera& cam, pe::Vec3 lampPos, pe::Vec3 lampDir, bool lampsOn, float lampScale) {
		set("viewPos", cam.position);
		set("sunDir", env_.sunDir);
		set("sunColor", env_.sunColor);
		set("ambient", env_.ambient);
		set("hazeColor", colorVec(env_.fogColor));
		set("fogDensity", env_.fogDensity);
		set("lampPos", lampPos);
		set("lampDir", lampDir);
		set("lampIntensity", lampsOn ? env_.lampIntensity * lampScale : 0.0f);
		set("wetness", env_.wetness);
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
				unsigned char b = (unsigned char)(120 + (i * 37) % 135);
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

	void World::drawStage(const pe::Camera& cam, float drawDistance) {
		if (!stage_ || !stage_->meshesBuilt) return;
		pe::Vec3 fwd = maths::unit(cam.target - cam.position);
		pe::Mat4 I = pe::Mat4(1.0f);

		pe::Material bothSides = plainMat_;
		bothSides.doubleSided = true;

		// Far hills: much thinner fog so they read as distant silhouettes.
		if (hillsMesh_) {
			setFogDensity(env_.fogDensity * 0.18f);
			setEmissive(0.55f);
			renderer().draw(hillsMesh_, I, bothSides);
			setEmissive(0.0f);
			setFogDensity(env_.fogDensity);
		}

		for (const TerrainChunk& c : stage_->chunks) {
			pe::Vec3 center = (c.bounds.min + c.bounds.max) * 0.5f;
			float radius = glm::distance(c.bounds.min, c.bounds.max) * 0.5f;
			pe::Vec3 to = center - cam.position;
			float dist = glm::length(to);
			if (dist - radius > drawDistance) continue;
			if (glm::dot(to, fwd) < -radius) continue;
			renderer().draw(c.mesh, I, terrainMat_);
		}
		for (int i = 0; i < (int)Surface::Count; ++i)
			if (stage_->roadMesh[i]) renderer().draw(stage_->roadMesh[i], I, roadMat_[i]);
		if (stage_->shoulderMesh) renderer().draw(stage_->shoulderMesh, I, shoulderMat_);
		if (stage_->markingsMesh) renderer().draw(stage_->markingsMesh, I, plainMat_);
		if (stage_->bridgeMesh) renderer().draw(stage_->bridgeMesh, I, plainMat_);
		if (gantryMesh_) renderer().draw(gantryMesh_, I, plainMat_);

		// Banners.
		setEmissive(0.35f);
		for (size_t i = 0; i < stage_->banners.size() && i < bannerRT_.size(); ++i) {
			const Banner& b = stage_->banners[i];
			bothSides.texture = &bannerRT_[i].color();
			pe::Mat4 m;
			if (b.gantry) {
				m = maths::move({ 0, 4.9f, 0 }) * maths::size({ b.width - 0.6f, 1.3f, 1.0f });
			}
			else {
				float off = stage_->halfWidth() + 2.2f;
				m = maths::move({ -off, 2.5f, -0.05f }) * maths::size({ 2.6f, 0.65f, 1.0f });
			}
			m = maths::move({ b.pos.x, b.pos.y, b.pos.z }) * maths::turnY(b.yaw) * m;
			renderer().draw(bannerQuad_, m, bothSides);
		}
		setEmissive(0.0f);

		drawProps(cam, drawDistance);
	}

	void World::drawProps(const pe::Camera& cam, float drawDistance) {
		pe::Vec3 fwd = maths::unit(cam.target - cam.position);
		float dd2 = drawDistance * drawDistance;
		float grassD2 = std::min(dd2, 90.0f * 90.0f);
		setAlphaCut(0.5f);
		double t = pe::Window::time();
		for (const Prop& p : stage_->props) {
			pe::Vec3 to = p.pos - cam.position;
			float d2 = to.x * to.x + to.z * to.z;
			if (d2 > dd2) continue;
			if (p.kind == PropKind::GrassTall && d2 > grassD2) continue;
			if (glm::dot(to, fwd) < -16.0f) continue;
			int k = (int)p.kind;
			if (p.kind == PropKind::Spectator) {
				float bob = (float)std::fabs(std::sin(t * 3.0 + p.pos.x)) * 0.05f;
				pe::Vec3 pos = { p.pos.x, p.pos.y + bob, p.pos.z };
				renderer().draw(spectatorBody_, maths::move(pos) * maths::turnY(p.yaw) * maths::size(pe::Vec3(p.scale)), p.tint);
				renderer().draw(spectatorHead_, maths::move({ pos.x, pos.y + 1.68f * p.scale, pos.z }) * maths::size(pe::Vec3(p.scale)));
				continue;
			}
			pe::Model& m = propModel(p.kind);
			if (!m) continue;
			float s = propScale_[k] * p.scale;
			pe::Vec3 pos = { p.pos.x, p.pos.y + propYOffset_[k] * p.scale, p.pos.z };
			renderer().draw(m, maths::move(pos) * maths::turnY(p.yaw) * maths::size(pe::Vec3(s)), p.tint);
		}
		setAlphaCut(0.01f);
	}

	void World::drawWater() {
		if (!stage_ || !stage_->waterMesh) return;
		pe::Material bothSides = plainMat_;
		bothSides.doubleSided = true;
		renderer().draw(stage_->waterMesh, pe::Mat4(1.0f), bothSides);
	}
}
