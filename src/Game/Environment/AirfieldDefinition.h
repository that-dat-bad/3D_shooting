#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include "../../engine/base/Math/MyMath.h"
#include "../../engine/io/json.hpp"
#include "../FlightModel/GroundSurface.h"

#ifndef MYMATH_VECTOR3_JSON_DEFINED
#define MYMATH_VECTOR3_JSON_DEFINED
namespace MyMath {
	inline void to_json(nlohmann::json& j, const Vector3& v) {
		j = nlohmann::json{ {"x", v.x}, {"y", v.y}, {"z", v.z} };
	}
	inline void from_json(const nlohmann::json& j, Vector3& v) {
		j.at("x").get_to(v.x);
		j.at("y").get_to(v.y);
		j.at("z").get_to(v.z);
	}
}
#endif

enum class AirfieldStyle {
	Military,
	Regional
};

enum class AirfieldFaction {
	Ally,
	Enemy,
	Neutral
};

namespace AirfieldSpecDefaults {
	inline constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
	inline constexpr float kMinRunwayLength = 400.0f;
	inline constexpr float kMinRunwayWidth = 16.0f;
	inline constexpr float kMinBlendMargin = 20.0f;
	inline constexpr float kDeckSurfaceOffsetY = 0.22f;

	inline constexpr float kMilEndMargin = 140.0f;
	inline constexpr float kMilLeftMargin = 45.0f;
	inline constexpr float kMilRightMarginFacilities = 235.0f;
	inline constexpr float kMilRightMarginTaxiway = 135.0f;
	inline constexpr float kMilRightMarginRunwayOnly = 45.0f;

	inline constexpr float kRegEndMargin = 75.0f;
	inline constexpr float kRegLeftMargin = 28.0f;
	inline constexpr float kRegRightMarginFacilities = 135.0f;
	inline constexpr float kRegRightMarginTaxiway = 85.0f;
	inline constexpr float kRegRightMarginRunwayOnly = 28.0f;
}

inline const char* AirfieldStyleToString(AirfieldStyle style) {
	return (style == AirfieldStyle::Regional) ? "REGIONAL" : "MILITARY";
}

inline AirfieldStyle StringToAirfieldStyle(const std::string& str) {
	if (str == "REGIONAL" || str == "Regional" || str == "regional") {
		return AirfieldStyle::Regional;
	}
	return AirfieldStyle::Military;
}

inline const char* AirfieldFactionToString(AirfieldFaction faction) {
	switch (faction) {
	case AirfieldFaction::Enemy:   return "ENEMY";
	case AirfieldFaction::Neutral: return "NEUTRAL";
	default:                       return "ALLY";
	}
}

inline AirfieldFaction StringToAirfieldFaction(const std::string& str) {
	if (str == "ENEMY" || str == "Enemy" || str == "enemy") {
		return AirfieldFaction::Enemy;
	}
	if (str == "NEUTRAL" || str == "Neutral" || str == "neutral") {
		return AirfieldFaction::Neutral;
	}
	return AirfieldFaction::Ally;
}

struct AirfieldPadBounds {
	float minRight = 0.0f;
	float maxRight = 0.0f;
	float minFwd = 0.0f;
	float maxFwd = 0.0f;
};

struct AirfieldDefinition {
	std::string name = "Airfield_01";
	AirfieldStyle style = AirfieldStyle::Military;
	AirfieldFaction faction = AirfieldFaction::Ally;
	MyMath::Vector3 position{ 0.0f, 0.0f, 0.0f };
	float yawDeg = 0.0f;
	float runwayLength = 2400.0f;
	float runwayWidth = 48.0f;
	bool includeTaxiway = true;
	bool includeFacilities = true;
	bool includeLighting = true;
	bool deformTerrain = true;
	float blendMargin = 240.0f;

	bool operator==(const AirfieldDefinition& other) const {
		auto eqf = [](float a, float b) { return std::fabs(a - b) <= 0.005f; };
		return name == other.name &&
			style == other.style &&
			faction == other.faction &&
			eqf(position.x, other.position.x) &&
			eqf(position.y, other.position.y) &&
			eqf(position.z, other.position.z) &&
			eqf(yawDeg, other.yawDeg) &&
			eqf(runwayLength, other.runwayLength) &&
			eqf(runwayWidth, other.runwayWidth) &&
			includeTaxiway == other.includeTaxiway &&
			includeFacilities == other.includeFacilities &&
			includeLighting == other.includeLighting &&
			deformTerrain == other.deformTerrain &&
			eqf(blendMargin, other.blendMargin);
	}

	bool operator!=(const AirfieldDefinition& other) const {
		return !(*this == other);
	}

	AirfieldPadBounds ComputePadBounds() const {
		using namespace AirfieldSpecDefaults;
		const float rLen = (std::max)(runwayLength, kMinRunwayLength);
		const float rWid = (std::max)(runwayWidth, kMinRunwayWidth);
		const float halfLen = rLen * 0.5f;
		const float halfWid = rWid * 0.5f;

		if (style == AirfieldStyle::Regional) {
			const float rightMargin = includeFacilities
				? kRegRightMarginFacilities
				: (includeTaxiway ? kRegRightMarginTaxiway : kRegRightMarginRunwayOnly);
			return {
				-halfWid - kRegLeftMargin,
				halfWid + rightMargin,
				-halfLen - kRegEndMargin,
				halfLen + kRegEndMargin
			};
		}

		const float rightMargin = includeFacilities
			? kMilRightMarginFacilities
			: (includeTaxiway ? kMilRightMarginTaxiway : kMilRightMarginRunwayOnly);
		return {
			-halfWid - kMilLeftMargin,
			halfWid + rightMargin,
			-halfLen - kMilEndMargin,
			halfLen + kMilEndMargin
		};
	}

	void WorldToLocal(float worldX, float worldZ, float& outRight, float& outFwd) const {
		const float yawRad = yawDeg * AirfieldSpecDefaults::kDegToRad;
		const float sinY = std::sin(yawRad);
		const float cosY = std::cos(yawRad);
		const float dx = worldX - position.x;
		const float dz = worldZ - position.z;
		outFwd = dx * sinY + dz * cosY;
		outRight = dx * cosY - dz * sinY;
	}

	float ComputeGradingWeight(float worldX, float worldZ) const {
		if (!deformTerrain) {
			return 0.0f;
		}
		const AirfieldPadBounds bounds = ComputePadBounds();
		const float blend = (std::max)(blendMargin, AirfieldSpecDefaults::kMinBlendMargin);
		float localRight = 0.0f;
		float localFwd = 0.0f;
		WorldToLocal(worldX, worldZ, localRight, localFwd);

		const float overR = (std::max)(0.0f, (std::max)(bounds.minRight - localRight, localRight - bounds.maxRight));
		const float overF = (std::max)(0.0f, (std::max)(bounds.minFwd - localFwd, localFwd - bounds.maxFwd));
		const float distOut = std::hypot(overR, overF);
		if (distOut <= 0.0f) {
			return 1.0f;
		}
		if (distOut >= blend) {
			return 0.0f;
		}
		const float u = distOut / blend;
		const float s = u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);
		return 1.0f - s;
	}

	bool QuerySurfaceSample(float worldX, float worldZ, GroundSurfaceSample& outSample) const {
		using namespace AirfieldSpecDefaults;
		const float rLen = (std::max)(runwayLength, kMinRunwayLength);
		const float rWid = (std::max)(runwayWidth, kMinRunwayWidth);
		const float halfLen = rLen * 0.5f;
		const float halfWid = rWid * 0.5f;
		const bool isReg = (style == AirfieldStyle::Regional);
		const AirfieldPadBounds bounds = ComputePadBounds();

		float localRight = 0.0f;
		float localFwd = 0.0f;
		WorldToLocal(worldX, worldZ, localRight, localFwd);

		auto rectDist = [](float r, float f, float r0, float r1, float f0, float f1) -> float {
			const float dr = (std::max)(0.0f, (std::max)(r0 - r, r - r1));
			const float df = (std::max)(0.0f, (std::max)(f0 - f, f - f1));
			return std::hypot(dr, df);
		};

		float distRunway = rectDist(localRight, localFwd, -halfWid, halfWid, -halfLen, halfLen);
		if (!isReg) {
			for (float endSign : { -1.0f, 1.0f }) {
				const float overF = endSign * (halfLen + 36.0f);
				distRunway = (std::min)(distRunway, rectDist(localRight, localFwd, -halfWid, halfWid, overF - 28.0f, overF + 28.0f));
			}
		}

		float distApron = 1e9f;
		if (includeTaxiway) {
			if (!isReg) {
				const float taxiR = halfWid + 81.0f;
				const float taxiHalfW = 12.0f;
				distApron = (std::min)(distApron, rectDist(localRight, localFwd, taxiR - taxiHalfW, taxiR + taxiHalfW, -halfLen + 20.0f, halfLen - 20.0f));
				const float conns[4] = { -halfLen + 45.0f, -halfLen * 0.30f, halfLen * 0.30f, halfLen - 45.0f };
				for (float cf : conns) {
					distApron = (std::min)(distApron, rectDist(localRight, localFwd, halfWid, taxiR, cf - 11.0f, cf + 11.0f));
				}
				distApron = (std::min)(distApron, rectDist(localRight, localFwd, taxiR + taxiHalfW, halfWid + 165.0f, -halfLen * 0.55f, halfLen * 0.55f));
			} else {
				const float apronR0 = halfWid + 34.0f;
				const float apronR1 = halfWid + 78.0f;
				const float apronLen = (std::min)(220.0f, rLen * 0.38f);
				distApron = (std::min)(distApron, rectDist(localRight, localFwd, apronR0, apronR1, -apronLen * 0.5f, apronLen * 0.5f));
				for (float cf : { -apronLen * 0.36f, apronLen * 0.36f }) {
					distApron = (std::min)(distApron, rectDist(localRight, localFwd, halfWid, apronR0, cf - 8.5f, cf + 8.5f));
				}
				for (float endSign : { -1.0f, 1.0f }) {
					const float pf = endSign * (halfLen - 22.0f);
					distApron = (std::min)(distApron, rectDist(localRight, localFwd, halfWid, halfWid + 18.0f, pf - 18.0f, pf + 18.0f));
				}
			}
		}

		// 基礎パッド矩形（AirfieldManager.cpp の 0.96 スケールと一致）
		const float padCenterR = (bounds.minRight + bounds.maxRight) * 0.5f;
		const float padCenterF = (bounds.minFwd + bounds.maxFwd) * 0.5f;
		const float padHalfW = (bounds.maxRight - bounds.minRight) * 0.48f;
		const float padHalfL = (bounds.maxFwd - bounds.minFwd) * 0.48f;
		const float distPad = rectDist(localRight, localFwd, padCenterR - padHalfW, padCenterR + padHalfW, padCenterF - padHalfL, padCenterF + padHalfL);

		const float minPavedDist = (std::min)(distRunway, distApron);
		constexpr float kFoundationTopOffset = 0.14f;
		constexpr float kRampWidth = 3.0f;

		if (minPavedDist <= 0.0f) {
			outSample.heightY = position.y + kDeckSurfaceOffsetY;
			outSample.normal = { 0.0f, 1.0f, 0.0f };
			outSample.material = (distRunway <= distApron) ? SurfaceMaterial::PavedRunway : SurfaceMaterial::Apron;
			outSample.roughness = (outSample.material == SurfaceMaterial::PavedRunway) ? 0.02f : 0.04f;
			return true;
		}
		if (minPavedDist < kRampWidth) {
			const float t = minPavedDist / kRampWidth;
			const float s = t * t * (3.0f - 2.0f * t);
			const float baseOff = (distPad <= 0.0f) ? kFoundationTopOffset : 0.0f;
			outSample.heightY = position.y + kDeckSurfaceOffsetY + (baseOff - kDeckSurfaceOffsetY) * s;
			outSample.normal = { 0.0f, 1.0f, 0.0f };
			outSample.material = (t < 0.35f) ? SurfaceMaterial::Apron : SurfaceMaterial::DirtGrass;
			outSample.roughness = (t < 0.35f) ? 0.08f : 0.25f;
			return true;
		}
		if (distPad <= 0.0f) {
			outSample.heightY = position.y + kFoundationTopOffset;
			outSample.normal = { 0.0f, 1.0f, 0.0f };
			outSample.material = SurfaceMaterial::DirtGrass;
			outSample.roughness = 0.24f;
			return true;
		}
		if (distPad < kRampWidth) {
			const float t = distPad / kRampWidth;
			const float s = t * t * (3.0f - 2.0f * t);
			outSample.heightY = position.y + kFoundationTopOffset * (1.0f - s);
			outSample.normal = { 0.0f, 1.0f, 0.0f };
			outSample.material = SurfaceMaterial::DirtGrass;
			outSample.roughness = 0.28f;
			return true;
		}
		return false;
	}

	bool QueryPavedDeckHeight(float worldX, float worldZ, float& outDeckY) const {
		GroundSurfaceSample sample{};
		if (QuerySurfaceSample(worldX, worldZ, sample) &&
			(sample.material == SurfaceMaterial::PavedRunway || sample.material == SurfaceMaterial::Apron)) {
			outDeckY = sample.heightY;
			return true;
		}
		return false;
	}

	float GetExpandedGradingHalfExtent() const {
		const AirfieldPadBounds b = ComputePadBounds();
		const float maxPad = (std::max)({
			std::fabs(b.minRight),
			std::fabs(b.maxRight),
			std::fabs(b.minFwd),
			std::fabs(b.maxFwd)
		});
		return maxPad + (std::max)(blendMargin, AirfieldSpecDefaults::kMinBlendMargin) + 20.0f;
	}
};

inline void to_json(nlohmann::json& j, const AirfieldDefinition& a) {
	j = nlohmann::json{
		{"name", a.name},
		{"style", AirfieldStyleToString(a.style)},
		{"faction", AirfieldFactionToString(a.faction)},
		{"position", a.position},
		{"yawDeg", a.yawDeg},
		{"runwayLength", a.runwayLength},
		{"runwayWidth", a.runwayWidth},
		{"includeTaxiway", a.includeTaxiway},
		{"includeFacilities", a.includeFacilities},
		{"includeLighting", a.includeLighting},
		{"deformTerrain", a.deformTerrain},
		{"blendMargin", a.blendMargin}
	};
}

inline void from_json(const nlohmann::json& j, AirfieldDefinition& a) {
	if (j.contains("name") && j["name"].is_string()) a.name = j["name"].get<std::string>();
	if (j.contains("style") && j["style"].is_string()) a.style = StringToAirfieldStyle(j["style"].get<std::string>());
	if (j.contains("faction") && j["faction"].is_string()) a.faction = StringToAirfieldFaction(j["faction"].get<std::string>());
	if (j.contains("position") && j["position"].is_object()) a.position = j["position"].get<MyMath::Vector3>();
	if (j.contains("yawDeg")) a.yawDeg = j["yawDeg"].get<float>();
	if (j.contains("runwayLength")) a.runwayLength = j["runwayLength"].get<float>();
	if (j.contains("runwayWidth")) a.runwayWidth = j["runwayWidth"].get<float>();
	if (j.contains("includeTaxiway")) a.includeTaxiway = j["includeTaxiway"].get<bool>();
	if (j.contains("includeFacilities")) a.includeFacilities = j["includeFacilities"].get<bool>();
	if (j.contains("includeLighting")) a.includeLighting = j["includeLighting"].get<bool>();
	if (j.contains("deformTerrain")) a.deformTerrain = j["deformTerrain"].get<bool>();
	if (j.contains("blendMargin")) a.blendMargin = j["blendMargin"].get<float>();
}
