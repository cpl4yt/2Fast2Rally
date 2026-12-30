#pragma once
#include <pe/math/types.h>
#include <pe/math/color.h>
#include <pe/gfx/model.h>
#include <pe/gfx/renderTarget.h>
#include "game/carSpec.h"
#include "game/vehicle.h"

namespace rally {
	class World;

	enum class CarView { Exterior, Interior };

	// Procedurally modelled low-poly rally car (no asset files): lofted body,
	// glass, wheels, lights (which break), interior, and the two crew.
	class CarRenderer {
	public:
		void build(const CarSpec& spec);
		void unload();
		// dt advances wheel spin; lampsOn lights the headlights/pod.
		void draw(World& world, const CarVisual& v, float dt, bool lampsOn, CarView view);
		// Instrument cluster on the dashboard behind the steering wheel, showing
		// tex (a render texture of the gauges). Cockpit view only.
		void drawCluster(World& world, const CarVisual& v, const pe::Texture& tex);

		// Local-space camera anchors.
		pe::Vec3 driverEye() const { return driverEye_; }
		pe::Vec3 codriverEye() const { return codriverEye_; }
		pe::Vec3 bonnetEye() const { return bonnetEye_; }
		pe::Vec3 headlightLocal() const { return { 0.0f, 0.05f, spec_.halfExtents.z + 0.1f }; }
		const CarSpec& spec() const { return spec_; }

	private:
		CarSpec spec_;
		// Optional imported body (res/models/cars): colours come from one palette texture.
		pe::Model modelBody_{}, modelLower_{}, modelWheel_{};
		pe::Texture atlas_{};
		bool modelMode_ = false;
		pe::Mat4 modelM_{};              // model space -> car space
		float modelWheelScale_ = 1.0f;
		float numberX_ = 0, numberY_ = 0, numberZ_ = 0;
		pe::Mesh body_{}, cabin_{}, glass_{}, wheel_{}, interior_{}, crew_{}, steering_{}, headL_{}, headR_{}, pod_{}, tail_{}, numberQuad_{};
		pe::RenderTarget numberRT_{};
		float spin_[4]{};
		pe::Vec3 driverEye_{}, codriverEye_{}, bonnetEye_{};
		pe::Vec3 hubLocal_{}, clusterLocal_{};
		pe::Mesh clusterQuad_{};
		bool built_ = false;
	};
}
