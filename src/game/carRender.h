#pragma once
#include <pe/math/types.h>
#include <pe/math/color.h>
#include <pe/gfx/model.h>
#include <pe/gfx/renderTarget.h>
#include "game/surfaces.h"
#include "game/carSpec.h"
#include "game/vehicle.h"
#include <array>
#include <chrono>
#include <string>
#include <vector>

namespace rally {
	class World;
	struct CarLights;

	enum class CarView { Exterior, Interior };

	// Procedurally modelled low-poly rally car (no asset files): lofted body,
	// glass, wheels, lights (which break), interior, and the two crew.
	class CarRenderer {
	public:
		void build(const CarSpec& spec);
		void unload();
		// dt advances wheel spin; lampsOn lights the headlights/pod.
		// viewerSeat: whose eyes the camera is at (0 driver, 1 co-driver), so that head isn't drawn.
		void draw(World& world, const CarVisual& v, float dt, bool lampsOn, CarView view, int viewerSeat = -1);
		// The shine of the lamps and brake lights, over everything solid.
		void drawGlow(World& world, const CarVisual& v, const pe::Camera& cam);
		void turnPage() { page_ = 0; }   // the co-driver's book
		// Instrument cluster on the dashboard behind the steering wheel, showing
		// tex (a render texture of the gauges). Cockpit view only.
		void drawCluster(World& world, const CarVisual& v, const pe::Texture& tex);

		// Local-space camera anchors.
		pe::Vec3 driverEye() const { return driverEye_; }
		pe::Vec3 codriverEye() const { return codriverEye_; }
		pe::Vec3 bonnetEye() const { return bonnetEye_; }
		// What the lamps throw on the world: World::beginFrame() wants it before anything is drawn.
		CarLights lights(const CarVisual& v) const;
		const CarSpec& spec() const { return spec_; }

	private:
		CarSpec spec_;
		// Optional imported body (res/models/cars), in its own paint.
		pe::Model modelBody_, modelLower_, modelWheel_;
		std::vector<pe::MeshData> restBody_, restLower_;   // their parts undamaged
		bool loadDentable(const std::string& path, pe::Model& model, std::vector<pe::MeshData>& rest);
		// Reshapes the bodywork; only does anything when the damage has changed.
		enum class Bodywork { Model, ModelLower, Built, Cabin, Cracks, Count };
		void applyDents(const CarDents& dents, Bodywork which);
		std::array<CarDents, (int)Bodywork::Count> dents_{};   // what each is shaped to now
		std::array<std::chrono::steady_clock::time_point, (int)Bodywork::Count> shapedAt_{};
		int leftHeadlight_ = 0, leftHeadlightLower_ = 0;       // how many indices of the headlights are the left one's
		TexturedMesh cracks_[3];         // in the windscreen, one more the worse it gets
		bool modelNumber_ = false;       // it has its number painted on
		pe::Vec3 modelLamps_[3]{};       // left headlight, left taillight, the row of extra ones
		void drawModel(World& world, pe::Model& model, const pe::Mat4& m, const CarVisual& v, bool lampsOn, pe::Color tint);
		bool modelMode_ = false;
		pe::Mat4 modelM_{};              // model space -> car space
		float modelWheelScale_ = 1.0f;
		float numberX_ = 0, numberY_ = 0, numberZ_ = 0;
		TexturedMesh body_, cabin_, glass_, wheel_, interior_, lit_, crew_, steering_, headL_, headR_, pod_, tail_;
		pe::Mesh numberQuad_{};
		pe::RenderTarget numberRT_{};
		void drawCabin(World& world, const CarVisual& v, const pe::Mat4& body, pe::Material& mat, int viewerSeat);
		void moveCrew(const CarVisual& v, float dt);
		TexturedMesh heads_[2], limb_, gearLever_, handbrake_, bookPage_;   // the parts that move; limb_ is a unit cube
		pe::Vec3 neck_[2]{}, gearPivot_{}, handbrakePivot_{}, bookSpine_{}, cowl_{}, glassUp_{};
		pe::Color suit_[2]{};
		pe::Vec3 gearKnob_{}, handGrip_{};   // where the hand goes, from the pivots
		float wheelRadius_ = 0.15f;
		pe::Vec3 tailAt_{};   // the left taillight
		float belt_ = 0.4f, shoulderY_ = 0, seatZ_ = 0;
		pe::Vec3 lastVelocity_{ 0.0f };
		float leanSide_ = 0, leanFront_ = 0;   // how far the heads are thrown, in radians
		int lastGear_ = 1;
		float leverOff_ = 0;                   // seconds since the gear lever came off
		float shift_ = 1, pull_ = 0, page_ = 1, wiper_ = 0, brakeGlow_ = 0, clock_ = 0;
		float spin_[4]{};
		pe::Vec3 driverEye_{}, codriverEye_{}, bonnetEye_{};
		pe::Vec3 hubLocal_{}, clusterLocal_{};
		pe::Mesh clusterQuad_{};
		bool roundLights_ = false;
		pe::Vec3 lamp_{ 0.0f }, podAt_{ 0.0f };   // the middle of the left headlight, and of the row of spots
		bool built_ = false;
	};
}
