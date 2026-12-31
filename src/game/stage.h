#pragma once
#include <pe/math/types.h>
#include <pe/math/color.h>
#include <pe/gfx/mesh.h>
#include <pe/math/rect.h>
#include <string>
#include <vector>
#include <cstdint>
#include <unordered_map>
#include "core/physicsEngine.h"
#include "core/noise.h"
#include "game/surface.h"

namespace rally {
	enum class Weather { Clear = 0, Overcast, Rain, Count };
	enum class TimeOfDay { Day = 0, Dusk, Night, Count };
	const char* weatherName(Weather w);
	const char* timeOfDayName(TimeOfDay t);

	struct SurfaceSegment { float from = 0, to = 0; Surface surface = Surface::Gravel; };
	struct Range { float from = 0, to = 0; };
	struct JumpDef { float at = 0; float height = 1.0f; };
	// Manual pace-note edit, matched to the generated note nearest `at`.
	struct NoteOverride {
		float at = 0;
		bool remove = false;
		int severity = -1;          // -1 = keep generated
		int direction = 0;          // 0 keep, -1 left, +1 right
		uint32_t modsSet = 0, modsClear = 0;
	};

	// The editable, saved description of a stage (res/data/stages/*.json).
	struct StageDef {
		std::string id = "stage";
		std::string name = "Stage";
		std::string description;
		std::string environment = "forest";  // forest | mountain | snow
		std::string event = "Season Opener";  // rally event this stage belongs to
		Surface surface = Surface::Gravel;
		float width = 6.5f;
		uint32_t seed = 1;
		float terrainAmplitude = 20.0f;
		float terrainScale = 260.0f;
		float treeDensity = 1.0f;
		std::vector<pe::Vec2> points;         // control points (x, z)
		std::vector<SurfaceSegment> surfaceSegments;
		std::vector<Range> bridges;
		std::vector<JumpDef> jumps;
		std::vector<NoteOverride> noteOverrides;
		Weather weather = Weather::Clear;
		TimeOfDay timeOfDay = TimeOfDay::Day;
	};

	bool loadStageDef(const std::string& path, StageDef& out);
	bool saveStageDef(const std::string& path, const StageDef& def);

	struct RoadSample {
		pe::Vec3 pos{};      // centre line, road surface height
		pe::Vec2 dir{};      // xz unit tangent
		pe::Vec2 right{};    // xz unit right
		float s = 0;        // distance from stage origin
		float curvature = 0;// rad/m, + = left
		Surface surface = Surface::Gravel;
		bool bridge = false;
	};

	enum class PropKind : uint8_t {
		Pine, Pine2, Birch, Birch2, Oak, Oak2, DeadTree, Rock1, Rock2, Rock3, Rock4, Stump, Log, Bush,
		Post, Spectator, Marshal,
		Flag, FlagFinish, Tent, Billboard, BarrierRed, BarrierWhite, Count
	};

	struct Prop {
		PropKind kind;
		pe::Vec3 pos;
		float yaw;
		float scale;
		pe::Color tint;
		bool collides;
	};

	// Collision size of a prop kind at scale 1 (measured from its model).
	struct PropCollision { float halfX = 0.28f, halfZ = 0.28f, height = 6.0f; };
	void setPropCollision(PropKind k, const PropCollision& c);
	const PropCollision& propCollision(PropKind k);

	struct Banner {
		pe::Vec3 pos;
		float yaw;
		float width;
		std::string text;
		pe::Color color;
		bool gantry;
	};

	struct TerrainChunk {
		pe::Mesh mesh{};
		pe::Bounds bounds{};
	};

	class Stage : public Ground {
	public:
		Stage() = default;
		~Stage();
		Stage(Stage&&) = default;
		Stage& operator=(Stage&&) = default;
		// Builds everything (samples, heightfield, meshes, props). Expensive
		// (~0.5-1.5 s) - call from a loading screen.
		bool build(const StageDef& def, Weather weather, TimeOfDay tod, bool buildMeshes = true);
		void unload();
		bool loaded() const { return !samples.empty(); }

		// --- Ground ---
		float heightAt(float x, float z) const override;
		// Height of what's drawn there (the crowned road mesh sits a few cm above
		// the physics ground) - for decals like tyre marks.
		float visualHeightAt(float x, float z) const;
		Surface surfaceAt(float x, float z) const override;
		float gripMultiplier(Surface s) const override;

		// --- Road queries ---
		float length() const { return samples.empty() ? 0.0f : samples.back().s; }
		RoadSample sampleAt(float s) const;
		// Progress (s) of the road point nearest p. `hint` (in/out) makes the
		// search local; pass -1 for a full search. lateral = signed distance
		// to the centre line (+ = right).
		float project(pe::Vec3 p, int& hint, float* lateral = nullptr) const;
		float halfWidth() const { return def.width * 0.5f; }

		// The kind of the closest solid prop within `reach` of p, if any.
		bool nearestProp(pe::Vec3 p, float reach, PropKind& kind) const;
		void nearbyStatics(pe::Vec3 p, float radius, std::vector<PhysicsEngine::StaticBox>& out) const;

		StageDef def;
		Weather weather = Weather::Clear;
		TimeOfDay timeOfDay = TimeOfDay::Day;
		std::vector<RoadSample> samples;     // 1 m spacing
		float startS = 25.0f, finishS = 0.0f;
		std::vector<float> splitS;

		// Heightfield
		float originX = 0, originZ = 0, cell = 1.5f;
		int nx = 0, nz = 0;
		std::vector<float> height;
		std::vector<int> roadIdx;
		std::vector<float> roadDist;

		// Props & rendering data
		std::vector<Prop> props;
		std::vector<Banner> banners;
		std::vector<TerrainChunk> chunks;
		pe::Mesh roadMesh[(int)Surface::Count]{};
		pe::Mesh shoulderMesh{};
		pe::Mesh markingsMesh{};
		pe::Mesh bridgeMesh{};
		pe::Mesh waterMesh{};
		bool meshesBuilt = false;
		Surface offroad = Surface::Grass;
		float baseHeight(float x, float z) const;

		// Corners with a rock/stump on the inside (pace note "don't cut").
		// x = s of the hazard, y = side (-1 left, +1 right).
		std::vector<pe::Vec2> dontCut;
		// Spectator groups (s positions) - used for "caution" notes.
		std::vector<float> spectatorS;

	private:
		Noise noise{ 1 };
		std::unordered_map<int64_t, std::vector<int>> propGrid; // collidable props, 20 m cells
		void buildSamples();
		void buildProfile();
		void buildHeightfield();
		void buildProps();
		void buildMeshes();
		float gridHeight(float x, float z) const;
		int cellIndex(float x, float z) const;
	};

	// Draws a stage map (2D) into a rectangle: road line, checkpoints, car.
	void drawStageMap(const Stage& stage, pe::Rect r, float carS, pe::Vec3 carPos, float carYaw, bool northUp);
}
