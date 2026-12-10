#pragma once
#include <memory>
#include <vector>
#include "AirfieldDefinition.h"
#include "../../engine/Graphics/Model/Model.h"
#include "../../engine/Graphics/Model/Object3d.h"

namespace DawnEngine { class Object3dCommon; }
namespace DawnEngine { class Camera; }

/// <summary>
/// 飛行場（ミリタリー空軍基地 / 地方空港）のプロシージャル3Dメッシュ構築・描画・デッキ高さ判定を行うクラス
/// </summary>
class AirfieldManager {
public:
	AirfieldManager() = default;
	~AirfieldManager() = default;

	void Initialize(DawnEngine::Object3dCommon* object3dCommon, DawnEngine::Camera* camera);
	void BuildAirfields(const std::vector<AirfieldDefinition>& defs);
	void Clear();
	void Update(DawnEngine::Camera* camera);
	void Draw();

	bool QueryDeckHeightAt(float worldX, float worldZ, float& outDeckY) const;
	bool QuerySurfaceSample(float worldX, float worldZ, GroundSurfaceSample& outSample) const;
	const std::vector<AirfieldDefinition>& GetDefinitions() const { return definitions_; }
	bool HasAirfields() const { return !entries_.empty(); }

private:
	struct RuntimeAirfield {
		AirfieldDefinition def;
		std::unique_ptr<DawnEngine::Model> model;
		std::unique_ptr<DawnEngine::Object3d> object3d;
	};

	static DawnEngine::Model::ModelData GenerateAirfieldModelData(const AirfieldDefinition& def);

	DawnEngine::Object3dCommon* object3dCommon_ = nullptr;
	DawnEngine::Camera* camera_ = nullptr;
	std::vector<AirfieldDefinition> definitions_;
	std::vector<RuntimeAirfield> entries_;
};
