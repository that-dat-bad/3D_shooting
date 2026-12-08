#pragma once
#include <memory>
#include <vector>
#include "AirfieldDefinition.h"
#include "../../engine/Graphics/Model/Model.h"
#include "../../engine/Graphics/Model/Object3d.h"

class Object3dCommon;
class Camera;

/// <summary>
/// 飛行場（ミリタリー空軍基地 / 地方空港）のプロシージャル3Dメッシュ構築・描画・デッキ高さ判定を行うクラス
/// </summary>
class AirfieldManager {
public:
	AirfieldManager() = default;
	~AirfieldManager() = default;

	void Initialize(Object3dCommon* object3dCommon, Camera* camera);
	void BuildAirfields(const std::vector<AirfieldDefinition>& defs);
	void Clear();
	void Update(Camera* camera);
	void Draw();

	bool QueryDeckHeightAt(float worldX, float worldZ, float& outDeckY) const;
	bool QuerySurfaceSample(float worldX, float worldZ, GroundSurfaceSample& outSample) const;
	const std::vector<AirfieldDefinition>& GetDefinitions() const { return definitions_; }
	bool HasAirfields() const { return !entries_.empty(); }

private:
	struct RuntimeAirfield {
		AirfieldDefinition def;
		std::unique_ptr<Model> model;
		std::unique_ptr<Object3d> object3d;
	};

	static Model::ModelData GenerateAirfieldModelData(const AirfieldDefinition& def);

	Object3dCommon* object3dCommon_ = nullptr;
	Camera* camera_ = nullptr;
	std::vector<AirfieldDefinition> definitions_;
	std::vector<RuntimeAirfield> entries_;
};
