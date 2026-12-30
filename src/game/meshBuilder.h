#pragma once
#include <pe/render/meshBuilder.h>
#include "core/maths.h"

namespace rally {
	// The engine's, plus a shortcut onto the GPU.
	struct MeshBuilder : pe::MeshBuilder {
		pe::Mesh upload() const {
			pe::Mesh m;
			if (!empty()) m.upload(data);
			return m;
		}
	};
}
