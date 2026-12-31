#pragma once
#include <pe/gfx/mesh.h>
#include "game/stage.h"

namespace rally {
	// The trees, rocks, stumps, logs and bushes (res/models/nature, made by
	// tools/importmodels.js). Real size, standing on y = 0. Their colours are in the
	// vertices; Tex::Foliage goes over all of them, so any number can be put together
	// in one mesh.
	constexpr int kSceneryVariants = 2;
	bool isScenery(PropKind kind);
	bool isTree(PropKind kind);
	// `simple`: the same shape in far fewer triangles, for a distance.
	pe::MeshData sceneryMesh(PropKind kind, int variant, bool snow, bool simple);
	int sceneryVariant(const Prop& p);   // by where it stands, so the same for everyone
	// What a car hits.
	PropCollision sceneryCollision(PropKind kind);

	// Adds a copy of `mesh`, moved by `place` (which may turn and scale evenly) and tinted.
	void appendMesh(pe::MeshData& to, const pe::MeshData& mesh, const pe::Mat4& place, pe::Color tint);
}
