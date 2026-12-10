#pragma once
#define _USE_MATH_DEFINES
#include <cmath>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <memory>
#include <vector>
#include <array>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include "../FlightModel/DamageModel.h"
#include "../../engine/Graphics/Model/Object3d.h"

namespace DawnEngine { class Object3dCommon; }
namespace DawnEngine { class Camera; }

// 機体のビジュアルモデル
class AircraftVisualModel {
public:
	AircraftVisualModel() = default;
	~AircraftVisualModel() = default;

	// 初期化
	void Initialize(DawnEngine::Object3dCommon* object3dCommon, DawnEngine::Camera* camera);

	// カメラの再設定
	void SetCamera(DawnEngine::Camera* camera);

	// パーツモデルの設定
	void SetModelForPart(DamagePart part, const std::string& modelFilePath, const std::string& targetNodeName = "");
	void SetModelForPart(DamagePart part, DawnEngine::Model* model, const std::string& targetNodeName = "");
	void SetModelForPart(DamagePart part, DawnEngine::Model* model, const std::vector<std::string>& targetNodeNames);

	// 単一のモデルファイルから標準的なノード名で一括セットアップ
	void SetupFromSingleModel(const std::string& modelFilePath);
	void SetupFromSingleModel(DawnEngine::Model* model);

	// パーツのローカルオフセット設定
	void SetPartLocalTransform(DamagePart part, const Vector3& scale, const Vector3& rotate, const Vector3& translate);

	// パーツの表示状態制御
	void SetPartVisible(DamagePart part, bool visible);
	bool IsPartVisible(DamagePart part) const;
	// 全パーツを可視状態にリセット
	void ResetAllPartsVisible();

	// 登録済みパーツをクリア（モデル再読み込み時用）
	void Clear();

	// 指定パーツがロード済みか判定
	bool HasPart(DamagePart part) const;

	// 登録されているパーツ数を取得
	size_t GetPartCount() const { return partNodes_.size(); }

	// プロペラ回転速度の設定 (rad/sec)
	void SetPropellerRpm(float rpm) { propellerRpm_ = rpm; }

	// モデル全体の向き補正の設定 (rad)
	void SetBaseRotation(const Vector3& rotate) { baseRotation_ = rotate; }
	Vector3 GetBaseRotation() const { return baseRotation_; }

	// 更新 (deltaTime <= 0.0f の場合は動翼アクチュエータ補間を進めず行列更新のみ行う)
	void Update(const Matrix4x4& parentWorldMatrix, float deltaTime);

	// 描画
	void Draw();

	// 指定パーツの最新ワールド行列を取得
	Matrix4x4 GetPartWorldMatrix(DamagePart part) const;

	// 指定パーツの最新ワールド座標を取得
	Vector3 GetPartWorldPosition(DamagePart part) const;

	// モデルおよびノード参照アクセッサ
	DawnEngine::Model* GetPrimaryModel() const;
	DawnEngine::Model* GetPartModel(DamagePart part) const;
	std::vector<std::string> GetPartNodeNames(DamagePart part) const;

	// 破損・脱落したボーン部位の非表示制御
	void SetFlapsDetached(bool detached) { flapsDetached_ = detached; }
	bool AreFlapsDetached() const { return flapsDetached_; }
	void SetGearDetached(bool detached) {
		gearDetached_ = detached;
		gearLegsDetached_[0] = detached;
		gearLegsDetached_[1] = detached;
		gearLegsDetached_[2] = detached;
	}
	bool IsGearDetached() const { return gearDetached_; }
	void SetGearLegDetached(int legIndex, bool detached) {
		if (legIndex >= 0 && legIndex < 3) {
			gearLegsDetached_[legIndex] = detached;
			gearDetached_ = gearLegsDetached_[0] && gearLegsDetached_[1] && gearLegsDetached_[2];
		}
	}
	bool IsGearLegDetached(int legIndex) const {
		return (legIndex >= 0 && legIndex < 3) ? gearLegsDetached_[legIndex] : false;
	}
	void SetAileronDetached(bool isLeft, bool detached);
	bool IsAileronDetached(bool isLeft) const;
	std::unordered_set<std::string> GetDetachedBoneNames() const;

	// 全パーツのマテリアルパラメータを設定
	void SetMaterialProperties(float shininess, float specularIntensity, float envCoefficient);

	// 全パーツのベースカラー乗算色を設定
	void SetMaterialColor(const Vector4& color);

	// 全パーツのエミッシブ自発光を設定
	void SetMaterialEmissive(const Vector3& color, float intensity);

	// 全パーツのライティング有効・無効を設定
	void SetMaterialEnableLighting(bool enable);

	// 全パーツにカスタムパイプラインステートを設定
	void SetCustomPipelineState(ID3D12PipelineState* pso);

	// 全パーツにカスタム定数バッファを設定
	void SetCustomLightingSettingsResource(ID3D12Resource* res);

	// コクピットキャノピーのマテリアル設定
	void SetupCanopyMaterial();

	// 動翼・フラップ・エアブレーキ・降着装置・キャノピー等のボーン制御状態
	struct ControlSurfaceState {
		float pitch = 0.0f;        // -1.0(機首下げ) ~ +1.0(機首上げ)
		float roll = 0.0f;         // -1.0(左ロール) ~ +1.0(右ロール)
		float yaw = 0.0f;          // -1.0(左ヨー)   ~ +1.0(右ヨー)
		float flap = 0.0f;         // 0.0(収納) ~ 1.0(全開)
		float airBrake = 0.0f;     // 0.0(収納) ~ 1.0(全開)
		float gear = 0.0f;         // 0.0(収納) ~ 1.0(展開)
		float canopy = 0.0f;       // 0.0(閉)   ~ 1.0(開)
		float throttle = 0.0f;     // 0.0 ~ 2.0(WEP)
		float wheelSpinRad = 0.0f; // 車輪回転角 (rad・フォールバック用)
		float wheelSpinRadLegs[3] = { 0.0f, 0.0f, 0.0f }; // 脚別車輪回転角 [Nose, MainL, MainR]
		float oleoCompression[3] = { 0.0f, 0.0f, 0.0f };  // 脚別オレオ沈み込み (m) [Nose, MainL, MainR]
		float noseSteerRad = 0.0f; // 前輪操舵角 (rad)
		float mach = 0.0f;         // マッハ数（ショックコーン制御用）
	};
	void SetControlSurfaceState(const ControlSurfaceState& state) { targetControlState_ = state; }
	const ControlSurfaceState& GetControlSurfaceState() const { return currentControlState_; }
	void ApplyBoneOverrides(DawnEngine::Model* primaryModel, const ControlSurfaceState& state, bool applyDetachedHiding) const;

private:
	struct PartNode {
		std::unique_ptr<DawnEngine::Object3d> object = nullptr;
		Transform localTransform = { {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f} };
		Matrix4x4 currentWorldMatrix = Identity4x4();
		bool isVisible = true;
	};

	DawnEngine::Object3dCommon* object3dCommon_ = nullptr;
	DawnEngine::Camera* camera_ = nullptr;
	std::unordered_map<DamagePart, PartNode> partNodes_;

	Vector3 baseRotation_ = { 0.0f, static_cast<float>(M_PI), 0.0f }; // デフォルトは前後逆補正
	float propellerAngle_ = 0.0f;
	float propellerRpm_ = 2000.0f; // デフォルトRPM
	bool isGearExtendedRestPose_ = false;
	bool flapsDetached_ = false;
	bool gearDetached_ = false;
	std::array<bool, 3> gearLegsDetached_ = { false, false, false };
	bool aileronLeftDetached_ = false;
	bool aileronRightDetached_ = false;
	ControlSurfaceState targetControlState_{};
	ControlSurfaceState currentControlState_{};
};
