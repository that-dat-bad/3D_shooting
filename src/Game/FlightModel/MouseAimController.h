#pragma once
#include <array>
#include <cstdint>
#include "math/MyMath.h"

class FlightModel;

// <summary>汎用PIDコントローラー</summary>
struct PIDController {
	float kP = 0.0f;    // 比例ゲイン
	float kI = 0.0f;    // 積分ゲイン
	float kD = 0.0f;    // 微分ゲイン

	float integral = 0.0f;      // 積分値
	float prevError = 0.0f;     // 前フレームの誤差
	float maxIntegral = 1.0f;   // 積分アンチワインドアップ上限

	// <summary>PIDのパラメータを設定</summary>
	void SetGains(float p, float i, float d, float maxI = 1.0f) {
		kP = p; kI = i; kD = d; maxIntegral = maxI;
	}

	// <summary>誤差と経過時間からPID出力を計算</summary>
	float Update(float error, float dt) {
		// 比例項
		float pTerm = kP * error;

		// 積分項
		integral += error * dt;
		if (integral > maxIntegral) { integral = maxIntegral; }
		if (integral < -maxIntegral) { integral = -maxIntegral; }
		float iTerm = kI * integral;

		// 微分項
		float derivative = 0.0f;
		if (dt > 0.0001f) {
			derivative = (error - prevError) / dt;
		}
		float dTerm = kD * derivative;

		prevError = error;

		return pTerm + iTerm + dTerm;
	}

	// <summary>状態をリセット</summary>
	void Reset() {
		integral = 0.0f;
		prevError = 0.0f;
	}
};


// <summary>
// War Thunder準拠 マウスエイム・コントローラー
// ワールド水平基準の球面座標で目標方向を更新し、PID制御で操舵入力を生成。
// </summary>
class MouseAimController {
public:
	enum class AlgorithmMode {
		CascadePD = 0,
		AnalyticalPredictor = 1,
		LegacyPID = 2
	};

	struct AircraftControlState {
		MyMath::Vector3 localAngularVelocity = { 0.0f, 0.0f, 0.0f };
		float speed = 120.0f;
		float aoa = 0.0f;
		float sideslip = 0.0f;
		float currentG = 1.0f;
		float availablePositiveG = 4.0f;
		float positiveGLimit = 8.5f;
		float negativeGLimit = -3.0f;
		float controlEfficiency = 1.0f;
		bool aoaLimiterEnabled = true;
		float maxAllowedAoA = 0.35f;
		bool isOnGround = false;
		bool isBellyOnGround = false;
		bool isGearExtended = false;
		float agl = 100.0f;
		float weightOnWheelsRatio = 0.0f;
	};

	MouseAimController() = default;
	~MouseAimController() = default;

	// <summary>初期化</summary>
	void Initialize();

	// マウスの相対移動量でワールド空間の目標方向を回転
	void UpdateTargetDirection(
		long deltaX,
		long deltaY,
		const MyMath::Vector3& camRight,
		const MyMath::Vector3& camUp,
		float fovScale = 1.0f
	);

	// 目標方向を指定の前方ベクトルにリセット
	void ResetToDirection(const MyMath::Vector3& forward);

	// 目標方向を保ったまま積分器・角速度フィルタ・Split-S状態のみリセット
	void ResetControlState();

	// PID状態を保持したまま目標方向のみを更新
	void SetTargetDirection(const MyMath::Vector3& dir);

	// インストラクター制御で操舵入力を生成
	// orientation: 機体の現在姿勢
	// deltaTime: フレーム間の経過時間
	// outPitch: 生成されたピッチ入力
	// outRoll: 生成されたロール入力
	// outYaw: 生成されたヨー入力
	// state: 機体の速度・迎え角・G余裕などの制御状態
	void CalculateSteeringInput(
		const MyMath::Quaternion& orientation,
		float deltaTime,
		float& outPitch, float& outRoll, float& outYaw,
		const AircraftControlState& state
	);

	void CalculateSteeringInput(
		const MyMath::Quaternion& orientation,
		float deltaTime,
		float& outPitch, float& outRoll, float& outYaw,
		const MyMath::Vector3& localAngularVelocity = { 0.0f, 0.0f, 0.0f }
	);

	// 有効/無効の切り替え
	void SetEnabled(bool enabled) { enabled_ = enabled; }
	bool IsEnabled() const { return enabled_; }
	void ToggleEnabled() { enabled_ = !enabled_; }

	// マウス感度の設定
	void SetSensitivity(float sensitivity) { sensitivity_ = sensitivity; }
	float GetSensitivity() const { return sensitivity_; }

	// ワールド空間の目標方向ベクトル
	MyMath::Vector3 GetTargetDirection() const { return targetDirection_; }

	// PIDコントローラーへのアクセス
	PIDController& GetPitchPID() { return pitchPID_; }
	PIDController& GetRollPID() { return rollPID_; }
	PIDController& GetYawPID() { return yawPID_; }
	PIDController& GetBankPID() { return bankPID_; }

	// アルゴリズム切替とゲイン・テレメトリ
	void SetAlgorithmMode(AlgorithmMode mode) { algorithmMode_ = mode; }
	AlgorithmMode GetAlgorithmMode() const { return algorithmMode_; }

	float& GetCascadeRollKpRef() { return cascadeRollKp_; }
	float& GetCascadeRollKdRef() { return cascadeRollKd_; }
	float& GetCascadePitchKpRef() { return cascadePitchKp_; }
	float& GetCascadePitchKdRef() { return cascadePitchKd_; }
	float& GetCascadeYawKpRef() { return cascadeYawKp_; }
	float& GetCascadeYawKdRef() { return cascadeYawKd_; }
	int32_t& GetPredictionStepsRef() { return predictionSteps_; }
	float& GetPredictionStepDtRef() { return predictionStepDt_; }

	float GetLastAngleErrorDeg() const { return lastAngleErrorDeg_; }
	const std::array<float, 180>& GetErrorHistory() const { return errorHistory_; }
	int32_t GetHistoryOffset() const { return historyIndex_; }

private:
	bool enabled_ = true;

	// マウス感度
	float sensitivity_ = 0.022f;
	float smoothedYawDelta_ = 0.0f;
	float smoothedPitchDelta_ = 0.0f;

	// ワールド水平基準の方位角・仰角
	float targetYaw_ = 0.0f;
	float targetPitch_ = 0.0f;

	// ワールド空間の目標方向
	MyMath::Vector3 targetDirection_ = { 0.0f, 0.0f, 1.0f };
	// 垂直通過時の水平基準ベクトル
	MyMath::Vector3 transportedHorizonUp_ = { 0.0f, 1.0f, 0.0f };

	// コーディネートターンの閾値
	float coordinatedTurnThreshold_ = 0.03f;

	// === PIDコントローラー ===
	PIDController pitchPID_;   // ピッチ誤差 → ピッチ入力
	PIDController rollPID_;    // バンク誤差 → ロール入力
	PIDController yawPID_;     // ヨー誤差 → ヨー入力
	PIDController bankPID_;    // 水平復帰用ロール

	// Virtual Instructor カスケード制御と予測ループの設定・テレメトリ
	AlgorithmMode algorithmMode_ = AlgorithmMode::CascadePD;
	float cascadeRollKp_ = 5.80f;
	float cascadeRollKd_ = 0.28f;
	float cascadePitchKp_ = 5.40f;
	float cascadePitchKi_ = 2.80f;
	float cascadePitchKd_ = 0.48f;
	float cascadeYawKp_ = 5.40f;
	float cascadeYawKi_ = 3.20f;
	float cascadeYawKd_ = 0.48f;
	float cascadePitchIntegral_ = 0.0f;
	float cascadeYawIntegral_ = 0.0f;
	float bankElevIntegral_ = 0.0f;
	bool  inSplitS_ = false;
	float splitSSign_ = 1.0f;
	bool  hasPrevTargetDirection_ = false;
	MyMath::Vector3 prevTargetDirection_ = { 0.0f, 0.0f, 1.0f };
	MyMath::Vector3 filteredTargetAngVel_ = { 0.0f, 0.0f, 0.0f };
	int32_t   predictionSteps_ = 6;
	float predictionStepDt_ = 0.012f;
	float lastAngleErrorDeg_ = 0.0f;
	std::array<float, 180> errorHistory_{};
	int32_t historyIndex_ = 0;

	void RecordErrorTelemetry(float angleErrorRad);
	MyMath::Quaternion IntegrateOrientationStep(
		const MyMath::Quaternion& orientation,
		const MyMath::Vector3& localAngularVelocity,
		float dtStep
	) const;

	// ヘルパー関数
	MyMath::Vector3 GetForwardFromOrientation(const MyMath::Quaternion& q) const;
	MyMath::Vector3 GetUpFromOrientation(const MyMath::Quaternion& q) const;
	MyMath::Vector3 GetRightFromOrientation(const MyMath::Quaternion& q) const;
};
