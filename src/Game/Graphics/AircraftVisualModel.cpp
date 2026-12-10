#include "AircraftVisualModel.h"
#include "../../engine/Graphics/Model/Object3dCommon.h"
#include "../../engine/Graphics/Model/ModelManager.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_set>
using namespace DawnEngine;

namespace {
	constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

	inline float SmoothStep01(float t) {
		t = std::clamp(t, 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	inline Quaternion MakeBoneRotY(float angleRad) {
		const float half = 0.5f * angleRad;
		return { 0.0f, std::sin(half), 0.0f, std::cos(half) };
	}
}

void AircraftVisualModel::Initialize(Object3dCommon* object3dCommon, Camera* camera) {
	object3dCommon_ = object3dCommon;
	camera_ = camera;
}

void AircraftVisualModel::SetCamera(Camera* camera) {
	camera_ = camera;
	for (auto& [part, node] : partNodes_) {
		if (node.object) {
			node.object->SetCamera(camera);
		}
	}
}

void AircraftVisualModel::SetModelForPart(DamagePart part, const std::string& modelFilePath, const std::string& targetNodeName) {
	Model* model = ModelManager::GetInstance()->FindModel(modelFilePath);
	if (!model) {
		ModelManager::GetInstance()->LoadModel(modelFilePath);
		model = ModelManager::GetInstance()->FindModel(modelFilePath);
	}
	SetModelForPart(part, model, targetNodeName);
}

void AircraftVisualModel::SetModelForPart(DamagePart part, Model* model, const std::string& targetNodeName) {
	std::vector<std::string> names;
	if (!targetNodeName.empty()) {
		names.push_back(targetNodeName);
	}
	SetModelForPart(part, model, names);
}

void AircraftVisualModel::SetModelForPart(DamagePart part, Model* model, const std::vector<std::string>& targetNodeNames) {
	auto& node = partNodes_[part];
	if (!node.object) {
		node.object = std::make_unique<Object3d>();
		node.object->Initialize(object3dCommon_);
		if (camera_) {
			node.object->SetCamera(camera_);
		}
	}
	node.object->SetModel(model);
	node.object->SetTargetNodeNames(targetNodeNames);
	if (node.object->GetModel()) {
		node.object->GetModel()->SetShininess(32.0f);
		node.object->GetModel()->SetSpecularIntensity(0.50f);
		node.object->GetModel()->SetEnvironmentCoefficient(0.15f); // 落ち着いたミリタリー機体金属感
	}
}

static const Model::Node* FindMatchingNode(const Model::Node& node, const std::string& baseName) {
	// 完全一致、または Blender の自動連番サフィックスに一致
	if (node.name == baseName || node.name.starts_with(baseName + ".")) {
		return &node;
	}
	for (const auto& child : node.children) {
		if (const Model::Node* found = FindMatchingNode(child, baseName)) {
			return found;
		}
	}
	return nullptr;
}

static void CollectSubtreeNodesExcept(const Model::Node& node,
                                      const std::unordered_set<std::string>& otherPartRootNames,
                                      std::vector<std::string>& outNodeNames) {
	outNodeNames.push_back(node.name);
	for (const auto& child : node.children) {
		// 他の部位のルートノードに該当する場合は、その部位の担当になるため収集しない
		if (otherPartRootNames.contains(child.name)) {
			continue;
		}
		CollectSubtreeNodesExcept(child, otherPartRootNames, outNodeNames);
	}
}

void AircraftVisualModel::SetupFromSingleModel(const std::string& modelFilePath) {
	isGearExtendedRestPose_ = (modelFilePath.find("_wg") != std::string::npos);
	Model* model = ModelManager::GetInstance()->FindModel(modelFilePath);
	if (!model) {
		ModelManager::GetInstance()->LoadModel(modelFilePath);
		model = ModelManager::GetInstance()->FindModel(modelFilePath);
	}
	SetupFromSingleModel(model);
}

void AircraftVisualModel::SetupFromSingleModel(Model* model) {
	if (!model) return;

	// 部位と対応する一般的なノード名のマッピング
	std::unordered_map<DamagePart, std::string> nameMap = {
		{DamagePart::Fuse, "Fuse"},
		{DamagePart::Engine1, "Engine1"},
		{DamagePart::Propeller1, "Propeller1"},
		{DamagePart::Wing_L, "Wing_L"},
		{DamagePart::Wing_R, "Wing_R"},
		{DamagePart::Wing1_L, "Wing1_L"},
		{DamagePart::Wing1_R, "Wing1_R"},
		{DamagePart::Wing2_L, "Wing2_L"},
		{DamagePart::Wing2_R, "Wing2_R"},
		{DamagePart::Tail, "Tail"},
		{DamagePart::Rudder, "Rudder"},
		{DamagePart::Elevator0, "Elevator_L"},
		{DamagePart::Elevator1, "Elevator_R"}
	};

	const auto& rootNode = model->GetModelData().rootNode;

	// 1. 各部位に対応する実ノードを特定
	std::unordered_map<DamagePart, const Model::Node*> matchedNodes;
	std::unordered_set<std::string> matchedRootNames;

	for (const auto& [part, baseName] : nameMap) {
		if (const Model::Node* node = FindMatchingNode(rootNode, baseName)) {
			matchedNodes[part] = node;
			matchedRootNames.insert(node->name);
		}
	}

	// 2. 各部位について、サブツリー内の付随ノードも含めて登録
	for (const auto& [part, node] : matchedNodes) {
		std::vector<std::string> partNodeNames;
		CollectSubtreeNodesExcept(*node, matchedRootNames, partNodeNames);
		SetModelForPart(part, model, partNodeNames);
	}
}

void AircraftVisualModel::SetPartLocalTransform(DamagePart part, const Vector3& scale, const Vector3& rotate, const Vector3& translate) {
	auto& node = partNodes_[part];
	node.localTransform.scale = scale;
	node.localTransform.rotate = rotate;
	node.localTransform.translate = translate;
}

void AircraftVisualModel::SetPartVisible(DamagePart part, bool visible) {
	auto it = partNodes_.find(part);
	if (it != partNodes_.end()) {
		it->second.isVisible = visible;
	}
}

bool AircraftVisualModel::IsPartVisible(DamagePart part) const {
	auto it = partNodes_.find(part);
	if (it != partNodes_.end()) {
		return it->second.isVisible;
	}
	return false;
}

void AircraftVisualModel::ResetAllPartsVisible() {
	for (auto& [part, node] : partNodes_) {
		node.isVisible = true;
	}
	flapsDetached_ = false;
	gearDetached_ = false;
	gearLegsDetached_ = { false, false, false };
	aileronLeftDetached_ = false;
	aileronRightDetached_ = false;
}

void AircraftVisualModel::Clear() {
	partNodes_.clear();
	isGearExtendedRestPose_ = false;
	flapsDetached_ = false;
	gearDetached_ = false;
	gearLegsDetached_ = { false, false, false };
	aileronLeftDetached_ = false;
	aileronRightDetached_ = false;
	targetControlState_ = {};
	currentControlState_ = {};
}

void AircraftVisualModel::SetAileronDetached(bool isLeft, bool detached) {
	if (isLeft) {
		aileronLeftDetached_ = detached;
	} else {
		aileronRightDetached_ = detached;
	}
}

bool AircraftVisualModel::IsAileronDetached(bool isLeft) const {
	return isLeft ? aileronLeftDetached_ : aileronRightDetached_;
}

std::unordered_set<std::string> AircraftVisualModel::GetDetachedBoneNames() const {
	std::unordered_set<std::string> bones;
	if (flapsDetached_) {
		bones.insert("Bone_Flap_L");
		bones.insert("Bone_Flap_R");
	}
	if (gearLegsDetached_[0] || gearDetached_) {
		bones.insert("Bone_NoseGear_Strut");
		bones.insert("Bone_NoseGear_Oleo");
		bones.insert("Bone_NoseGear_Wheel");
	}
	if (gearLegsDetached_[1] || gearDetached_) {
		bones.insert("Bone_MainGear_L_Strut");
		bones.insert("Bone_MainGear_L_Oleo");
		bones.insert("Bone_MainGear_L_WheelFork");
		bones.insert("Bone_MainGear_L_Wheel");
		bones.insert("Bone_MainGear_L_Door_Outer");
	}
	if (gearLegsDetached_[2] || gearDetached_) {
		bones.insert("Bone_MainGear_R_Strut");
		bones.insert("Bone_MainGear_R_Oleo");
		bones.insert("Bone_MainGear_R_WheelFork");
		bones.insert("Bone_MainGear_R_Wheel");
		bones.insert("Bone_MainGear_R_Door_Outer");
	}
	if (aileronLeftDetached_) {
		bones.insert("Bone_Aileron_L");
	}
	if (aileronRightDetached_) {
		bones.insert("Bone_Aileron_R");
	}
	return bones;
}

Model* AircraftVisualModel::GetPrimaryModel() const {
	for (const auto& [part, node] : partNodes_) {
		if (node.object && node.object->GetModel()) {
			return node.object->GetModel();
		}
	}
	return nullptr;
}

Model* AircraftVisualModel::GetPartModel(DamagePart part) const {
	auto it = partNodes_.find(part);
	if (it != partNodes_.end() && it->second.object) {
		return it->second.object->GetModel();
	}
	return nullptr;
}

std::vector<std::string> AircraftVisualModel::GetPartNodeNames(DamagePart part) const {
	auto it = partNodes_.find(part);
	if (it != partNodes_.end() && it->second.object) {
		return it->second.object->GetTargetNodeNames();
	}
	return {};
}

bool AircraftVisualModel::HasPart(DamagePart part) const {
	auto it = partNodes_.find(part);
	return it != partNodes_.end() && it->second.object != nullptr;
}

void AircraftVisualModel::Update(const Matrix4x4& parentWorldMatrix, float deltaTime) {
	// 動翼入力のアクチュエータ追従スムージング (deltaTime <= 0.0f のWVP再同期呼び出しではスナップさせない)
	if (deltaTime > 0.0f) {
		auto AdvanceSurface = [deltaTime](float current, float target, float maxRate, float response) {
			const float clampedTarget = std::clamp(target, -1.0f, 1.0f);
			const float diff = clampedTarget - current;
			const float expStep = diff * (1.0f - std::exp(-response * deltaTime));
			const float maxStep = maxRate * deltaTime;
			return current + std::clamp(expStep, -maxStep, maxStep);
		};
		constexpr float kSurfaceMaxRate = 5.5f;   // 最大作動速度 (units/sec)
		constexpr float kSurfaceResponse = 12.0f; // 目標付近の滑らかな減衰
		currentControlState_.pitch = AdvanceSurface(currentControlState_.pitch, targetControlState_.pitch, kSurfaceMaxRate, kSurfaceResponse);
		currentControlState_.roll  = AdvanceSurface(currentControlState_.roll,  targetControlState_.roll,  kSurfaceMaxRate, kSurfaceResponse);
		currentControlState_.yaw   = AdvanceSurface(currentControlState_.yaw,   targetControlState_.yaw,   kSurfaceMaxRate, kSurfaceResponse);
	}
	currentControlState_.flap = std::clamp(targetControlState_.flap, 0.0f, 1.0f);
	currentControlState_.airBrake = std::clamp(targetControlState_.airBrake, 0.0f, 1.0f);
	currentControlState_.gear = std::clamp(targetControlState_.gear, 0.0f, 1.0f);
	currentControlState_.canopy = std::clamp(targetControlState_.canopy, 0.0f, 1.0f);
	currentControlState_.throttle = std::clamp(targetControlState_.throttle, 0.0f, 2.0f);
	currentControlState_.wheelSpinRad = targetControlState_.wheelSpinRad;
	for (int i = 0; i < 3; ++i) {
		currentControlState_.wheelSpinRadLegs[i] = targetControlState_.wheelSpinRadLegs[i];
		const float targetComp = std::clamp(targetControlState_.oleoCompression[i], 0.0f, 0.28f);
		if (deltaTime > 0.0f) {
			currentControlState_.oleoCompression[i] += (targetComp - currentControlState_.oleoCompression[i]) * (1.0f - std::exp(-24.0f * deltaTime));
		} else {
			currentControlState_.oleoCompression[i] = targetComp;
		}
	}
	if (deltaTime > 0.0f) {
		currentControlState_.noseSteerRad += (targetControlState_.noseSteerRad - currentControlState_.noseSteerRad) * (1.0f - std::exp(-18.0f * deltaTime));
	} else {
		currentControlState_.noseSteerRad = targetControlState_.noseSteerRad;
	}
	currentControlState_.mach = (std::max)(0.0f, targetControlState_.mach);

	// プロペラ回転角の更新
	if (deltaTime > 0.0f && propellerRpm_ > 0.001f) {
		float revPerSec = propellerRpm_ / 60.0f;
		propellerAngle_ += revPerSec * 2.0f * std::numbers::pi_v<float> * deltaTime;
		if (propellerAngle_ > 2.0f * std::numbers::pi_v<float>) {
			propellerAngle_ -= 2.0f * std::numbers::pi_v<float>;
		}
	}

	Matrix4x4 baseRotateMatrix = MakeAffineMatrix({ 1.0f, 1.0f, 1.0f }, baseRotation_, { 0.0f, 0.0f, 0.0f });
	Matrix4x4 adjustedParentMatrix = Multiply(baseRotateMatrix, parentWorldMatrix);

	for (auto& [part, node] : partNodes_) {
		if (!node.object || !node.isVisible) {
			continue;
		}

		// ローカル回転の計算
		Vector3 localRot = node.localTransform.rotate;
		if (part == DamagePart::Propeller1) {
			localRot.z += propellerAngle_; // Roll軸周りに回転
		}

		Matrix4x4 localMatrix = MakeAffineMatrix(node.localTransform.scale, localRot, node.localTransform.translate);
		node.currentWorldMatrix = Multiply(localMatrix, adjustedParentMatrix);

		node.object->UpdateWithWorldMatrix(node.currentWorldMatrix);
	}
}

void AircraftVisualModel::ApplyBoneOverrides(Model* primaryModel, const ControlSurfaceState& state, bool applyDetachedHiding) const {
	if (!primaryModel || !primaryModel->HasBones()) {
		return;
	}

	primaryModel->ClearBoneOverrides();

	// 1. フラップ・エルロン・スタビレーター・ラダー・エアブレーキ
	primaryModel->SetBoneLocalRotation("Bone_Flap_L", MakeBoneRotY(42.0f * kDegToRad * state.flap));
	primaryModel->SetBoneLocalRotation("Bone_Flap_R", MakeBoneRotY(42.0f * kDegToRad * state.flap));

	primaryModel->SetBoneLocalRotation("Bone_Aileron_L", MakeBoneRotY(22.0f * kDegToRad * state.roll));
	primaryModel->SetBoneLocalRotation("Bone_Aileron_R", MakeBoneRotY(-22.0f * kDegToRad * state.roll));

	primaryModel->SetBoneLocalRotation("Bone_Elevator_L", MakeBoneRotY(20.0f * kDegToRad * state.pitch));
	primaryModel->SetBoneLocalRotation("Bone_Elevator_R", MakeBoneRotY(20.0f * kDegToRad * state.pitch));

	primaryModel->SetBoneLocalRotation("Bone_Rudder", MakeBoneRotY(24.0f * kDegToRad * state.yaw));

	const float brakeAng = 38.0f * kDegToRad * state.airBrake;
	primaryModel->SetBoneLocalRotation("Bone_Airbrake_FL", MakeBoneRotY(brakeAng));
	primaryModel->SetBoneLocalRotation("Bone_Airbrake_FR", MakeBoneRotY(brakeAng));
	primaryModel->SetBoneLocalRotation("Bone_Airbrake_Rear", MakeBoneRotY(brakeAng));

	// 2. キャノピー開閉・ショックコーン（マッハ連動）・可変排気ノズルペタル
	primaryModel->SetBoneLocalRotation("Bone_Canopy", MakeBoneRotY(72.0f * kDegToRad * state.canopy));

	const float coneT = std::clamp((state.mach - 0.8f) / 0.8f, 0.0f, 1.0f);
	primaryModel->SetBoneLocalTransform("Bone_ShockCone", { 0.0f, 0.18f * coneT, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f });

	const float thT = std::clamp(state.throttle * 0.5f, 0.0f, 1.0f);
	const float nozzleAng = (6.0f + (-14.0f - 6.0f) * thT) * kDegToRad;
	for (int k = 0; k < 8; ++k) {
		primaryModel->SetBoneLocalRotation("Bone_Nozzle_Petal_" + std::to_string(k), MakeBoneRotY(nozzleAng));
	}

	// 3. ランディングギア（展開アニメーション＋接地オレオ縮み・前輪操舵）
	const float g = state.gear;
	const float doorT = SmoothStep01(g / 0.35f);
	const float legT = SmoothStep01((g - 0.20f) / 0.80f);
	const float oleoBlend = isGearExtendedRestPose_ ? 1.0f : SmoothStep01((g - 0.78f) / 0.22f);

	if (!isGearExtendedRestPose_) {
		primaryModel->SetBoneLocalRotation("Bone_NoseGear_Strut", MakeBoneRotY(-94.0f * kDegToRad * legT));
		primaryModel->SetBoneLocalRotation("Bone_NoseGear_Door_L", MakeBoneRotY(88.0f * kDegToRad * doorT));
		primaryModel->SetBoneLocalRotation("Bone_NoseGear_Door_R", MakeBoneRotY(88.0f * kDegToRad * doorT));

		primaryModel->SetBoneLocalRotation("Bone_MainGear_L_Strut", MakeBoneRotY(88.0f * kDegToRad * legT));
		primaryModel->SetBoneLocalRotation("Bone_MainGear_L_WheelFork", MakeBoneRotY(-88.0f * kDegToRad * legT));
		primaryModel->SetBoneLocalRotation("Bone_MainGear_L_Door_Inner", MakeBoneRotY(-88.0f * kDegToRad * doorT));
		primaryModel->SetBoneLocalRotation("Bone_MainGear_L_Door_Outer", MakeBoneRotY(89.0f * kDegToRad * doorT));

		primaryModel->SetBoneLocalRotation("Bone_MainGear_R_Strut", MakeBoneRotY(88.0f * kDegToRad * legT));
		primaryModel->SetBoneLocalRotation("Bone_MainGear_R_WheelFork", MakeBoneRotY(-88.0f * kDegToRad * legT));
		primaryModel->SetBoneLocalRotation("Bone_MainGear_R_Door_Inner", MakeBoneRotY(-88.0f * kDegToRad * doorT));
		primaryModel->SetBoneLocalRotation("Bone_MainGear_R_Door_Outer", MakeBoneRotY(89.0f * kDegToRad * doorT));
	}

	const float baseNoseOleoY = isGearExtendedRestPose_ ? 0.0f : (0.42f * legT);
	const float baseMainOleoY = isGearExtendedRestPose_ ? 0.0f : (0.40f * legT);
	const float noseComp = std::clamp(state.oleoCompression[0], 0.0f, 0.28f) * oleoBlend;
	const float mainLComp = std::clamp(state.oleoCompression[1], 0.0f, 0.28f) * oleoBlend;
	const float mainRComp = std::clamp(state.oleoCompression[2], 0.0f, 0.28f) * oleoBlend;

	primaryModel->SetBoneLocalTransform(
		"Bone_NoseGear_Oleo",
		{ 0.0f, baseNoseOleoY - noseComp, 0.0f },
		MakeBoneRotY(state.noseSteerRad * oleoBlend));
	primaryModel->SetBoneLocalTransform(
		"Bone_MainGear_L_Oleo",
		{ 0.0f, baseMainOleoY - mainLComp, 0.0f },
		{ 0.0f, 0.0f, 0.0f, 1.0f });
	primaryModel->SetBoneLocalTransform(
		"Bone_MainGear_R_Oleo",
		{ 0.0f, baseMainOleoY - mainRComp, 0.0f },
		{ 0.0f, 0.0f, 0.0f, 1.0f });

	// 4. 各脚独立・正方向車輪回転 (-Y軸回転で前進方向転がり)
	const bool usePerLegSpin =
		(std::fabs(state.wheelSpinRadLegs[0]) > 1e-5f) ||
		(std::fabs(state.wheelSpinRadLegs[1]) > 1e-5f) ||
		(std::fabs(state.wheelSpinRadLegs[2]) > 1e-5f);
	const float noseSpin = usePerLegSpin ? state.wheelSpinRadLegs[0] : state.wheelSpinRad;
	const float mainLSpin = usePerLegSpin ? state.wheelSpinRadLegs[1] : state.wheelSpinRad;
	const float mainRSpin = usePerLegSpin ? state.wheelSpinRadLegs[2] : state.wheelSpinRad;
	primaryModel->SetBoneLocalRotation("Bone_NoseGear_Wheel", MakeBoneRotY(-noseSpin));
	primaryModel->SetBoneLocalRotation("Bone_MainGear_L_Wheel", MakeBoneRotY(-mainLSpin));
	primaryModel->SetBoneLocalRotation("Bone_MainGear_R_Wheel", MakeBoneRotY(-mainRSpin));

	// 5. 脱落・破損した部位の非表示化（ゼロスケール）
	if (applyDetachedHiding) {
		auto hideBone = [&](const char* name) {
			primaryModel->SetBoneLocalTransform(name, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f });
		};
		if (flapsDetached_) {
			hideBone("Bone_Flap_L");
			hideBone("Bone_Flap_R");
		}
		constexpr float kTornDoorT = 0.30f;
		if (gearLegsDetached_[0] || gearDetached_) {
			hideBone("Bone_NoseGear_Strut");
			hideBone("Bone_NoseGear_Oleo");
			hideBone("Bone_NoseGear_Wheel");
			if (!isGearExtendedRestPose_) {
				primaryModel->SetBoneLocalRotation("Bone_NoseGear_Door_L", MakeBoneRotY(88.0f * kDegToRad * kTornDoorT));
				primaryModel->SetBoneLocalRotation("Bone_NoseGear_Door_R", MakeBoneRotY(88.0f * kDegToRad * kTornDoorT));
			}
		}
		if (gearLegsDetached_[1] || gearDetached_) {
			hideBone("Bone_MainGear_L_Strut");
			hideBone("Bone_MainGear_L_Oleo");
			hideBone("Bone_MainGear_L_WheelFork");
			hideBone("Bone_MainGear_L_Wheel");
			hideBone("Bone_MainGear_L_Door_Outer");
			if (!isGearExtendedRestPose_) {
				primaryModel->SetBoneLocalRotation("Bone_MainGear_L_Door_Inner", MakeBoneRotY(-88.0f * kDegToRad * kTornDoorT));
			}
		}
		if (gearLegsDetached_[2] || gearDetached_) {
			hideBone("Bone_MainGear_R_Strut");
			hideBone("Bone_MainGear_R_Oleo");
			hideBone("Bone_MainGear_R_WheelFork");
			hideBone("Bone_MainGear_R_Wheel");
			hideBone("Bone_MainGear_R_Door_Outer");
			if (!isGearExtendedRestPose_) {
				primaryModel->SetBoneLocalRotation("Bone_MainGear_R_Door_Inner", MakeBoneRotY(-88.0f * kDegToRad * kTornDoorT));
			}
		}
		if (aileronLeftDetached_) {
			hideBone("Bone_Aileron_L");
		}
		if (aileronRightDetached_) {
			hideBone("Bone_Aileron_R");
		}
	}
}

void AircraftVisualModel::Draw() {
	Model* primaryModel = GetPrimaryModel();

	if (primaryModel && primaryModel->HasBones()) {
		ApplyBoneOverrides(primaryModel, currentControlState_, true);
		primaryModel->UpdateBoneMatrices();
	}

	for (auto& [part, node] : partNodes_) {
		if (node.object && node.isVisible) {
			node.object->Draw();
		}
	}
}

Matrix4x4 AircraftVisualModel::GetPartWorldMatrix(DamagePart part) const {
	auto it = partNodes_.find(part);
	if (it != partNodes_.end()) {
		return it->second.currentWorldMatrix;
	}
	return Identity4x4();
}

Vector3 AircraftVisualModel::GetPartWorldPosition(DamagePart part) const {
	Matrix4x4 world = GetPartWorldMatrix(part);
	return { world.m[3][0], world.m[3][1], world.m[3][2] };
}

void AircraftVisualModel::SetMaterialProperties(float shininess, float specularIntensity, float envCoefficient) {
	for (auto& [part, node] : partNodes_) {
		if (node.object && node.object->GetModel()) {
			Model* model = node.object->GetModel();
			model->SetShininess(shininess);
			model->SetSpecularIntensity(specularIntensity);
			model->SetEnvironmentCoefficient(envCoefficient);
		}
	}
}

void AircraftVisualModel::SetMaterialColor(const Vector4& color) {
	for (auto& [part, node] : partNodes_) {
		if (node.object && node.object->GetModel()) {
			Model* model = node.object->GetModel();
			model->SetColor(color);
		}
	}
}

void AircraftVisualModel::SetMaterialEmissive(const Vector3& color, float intensity) {
	for (auto& [part, node] : partNodes_) {
		if (node.object && node.object->GetModel()) {
			Model* model = node.object->GetModel();
			for (size_t i = 0; i < model->GetMaterialCount(); ++i) {
				model->SetMaterialEmissive(static_cast<uint32_t>(i), color, intensity);
			}
		}
	}
}

void AircraftVisualModel::SetMaterialEnableLighting(bool enable) {
	for (auto& [part, node] : partNodes_) {
		if (node.object && node.object->GetModel()) {
			Model* model = node.object->GetModel();
			for (size_t i = 0; i < model->GetMaterialCount(); ++i) {
				model->SetMaterialEnableLighting(static_cast<uint32_t>(i), enable);
			}
		}
	}
}

void AircraftVisualModel::SetupCanopyMaterial() {
	for (auto& [part, node] : partNodes_) {
		if (node.object && node.object->GetModel()) {
			Model* model = node.object->GetModel();
			const auto& modelData = model->GetModelData();
			for (size_t m = 0; m < modelData.materials.size(); ++m) {
				const auto& matData = modelData.materials[m];
				// キャノピー専用マテリアルのみを対象
				bool isCanopy = (m == 4 && matData.baseColor.x > 0.75f && matData.baseColor.y > 0.75f && matData.baseColor.z > 0.75f);
				if (isCanopy) {
					// 航空機用キャノピーガラス：自然なディープスモーク、滑らかなハイライト、適正な環境反射
					model->SetMaterialColor(static_cast<uint32_t>(m), { 0.08f, 0.12f, 0.16f, 0.60f });
					model->SetMaterialShininess(static_cast<uint32_t>(m), 24.0f);
					model->SetMaterialSpecularIntensity(static_cast<uint32_t>(m), 0.35f);
					model->SetMaterialEnvironmentCoefficient(static_cast<uint32_t>(m), 0.20f);
				}
			}
		}
	}
}

void AircraftVisualModel::SetCustomPipelineState(ID3D12PipelineState* pso) {
	for (auto& [part, node] : partNodes_) {
		if (node.object) {
			node.object->SetCustomPipelineState(pso);
		}
	}
}

void AircraftVisualModel::SetCustomLightingSettingsResource(ID3D12Resource* res) {
	for (auto& [part, node] : partNodes_) {
		if (node.object) {
			node.object->SetCustomLightingSettingsResource(res);
		}
	}
}

