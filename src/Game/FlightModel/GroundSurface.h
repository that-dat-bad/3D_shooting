#pragma once
#include <cstdint>
#include "../../engine/base/Math/Vector3.h"

enum class SurfaceMaterial : uint8_t {
	PavedRunway = 0,
	Apron = 1,
	DirtGrass = 2,
	Water = 3
};

struct GroundSurfaceSample {
	float heightY = 0.0f;
	MyMath::Vector3 normal = { 0.0f, 1.0f, 0.0f };
	SurfaceMaterial material = SurfaceMaterial::DirtGrass;
	float roughness = 0.30f;
	bool hasWater = false;
	float waterY = 0.0f;
	float waterDepth = 0.0f;
};
