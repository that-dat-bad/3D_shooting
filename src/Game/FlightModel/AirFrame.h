#pragma once
#include <algorithm>
#include <cstdint>
#include <array>
#include "DamageModel.h"

// --- 外部ファイルから読み込むためのデータ構造体 ---
struct AirframeData {
	float emptyFrameMass;   // 骨組みのみの空虚重量 (kg)
	float maxInternalFuel;  // 内蔵燃料の最大容量 (kg)
	float baseDrag;         // 基本の空気抵抗係数
	float liftCoefficient;  // 揚力係数
	float wingArea;         // 翼面積 (m^2)
	float maxHealth;        // 最大耐久値
	float centerOfGravityZ; // 重心のZ位置

	// --- 揚力・失速 ---
	float criticalAoA;          // 臨界迎え角（rad）
	float maxLiftCoefficient;   // 臨界AoA時の最大CL
	float stallLiftCoefficient; // 失速後の残留CL

	// --- 誘導抵抗 ---
	float aspectRatio;          // 翼アスペクト比
	float oswaldEfficiency;     // オズワルド効率

	// --- G制限 ---
	float positiveGLimit;       // +Gリミット
	float negativeGLimit;       // -Gリミット

	// --- フラップ ---
	float flapLiftBonus;        // フラップ展開時のCL増加量
	float flapDragBonus;        // フラップ展開時のCd増加量
	float flapMaxSpeed;         // フラップが使用可能な最大速度 (m/s)
	float flapDeploySpeed;      // フラップ展開/収納速度

	// --- エアブレーキ ---
	float airBrakeDragBonus;    // エアブレーキ展開時のCd増加量
	float airBrakeDeploySpeed;  // エアブレーキ展開/収納速度

	// --- ランディングギア ---
	float gearDragBonus = 0.06f;
	float gearMaxSpeed = 145.0f;
	float gearDeploySpeed = 0.45f;
	float gearHeight = 1.94f; // 1G静的平衡時のCG地上高 (無負荷2.02m - 静的圧縮~0.08m)
	float gearMaxTravel = 0.28f;
	MyMath::Vector3 noseGearContactPos = { 0.0f, -2.021f, 4.620f };
	float noseWheelRadius = 0.241f;
	MyMath::Vector3 mainGearContactPos = { 1.660f, -2.022f, -0.820f }; // 左右対称 (±X)
	float mainWheelRadius = 0.342f;

	// --- 慣性モーメント基準 (kg*m^2) ---
	float inertiaPitch = 75000.0f;
	float inertiaRoll = 16000.0f;
	float inertiaYaw = 85000.0f;

	// --- ドラッグシュート ---
	bool  hasDragChute = true;
	float dragChuteArea = 16.0f;
	float dragChuteCd = 1.25f;
	float dragChuteMaxSpeed = 105.0f;
	float dragChuteAutoCutSpeed = 14.0f;
};

enum class GearLeg : uint8_t {
	Nose = 0,
	MainL = 1,
	MainR = 2,
	Count = 3
};

enum class DragChuteState : uint8_t {
	Stowed = 0,
	Deploying = 1,
	Deployed = 2,
	Jettisoned = 3
};

// フラップ展開段階
enum class FlapMode {
	Raised = 0,
	Combat = 1,
	Takeoff = 2,
	Landing = 3
};

// --- ダメージ部位 ---
enum class DamageZone {
	Engine,
	LeftWing,
	RightWing,
	Tail,
	FuelTank,
	Count
};

// 機体フレームクラス
class Airframe {
public:
	Airframe() : currentInternalFuel_(0.0f), currentHealth_(0.0f),
		flapPosition_(0.0f), flapDesired_(false), flapMode_(FlapMode::Raised),
		flapOverspeedTimer_(0.0f), flapDamaged_(false), flapPositionBeforeBreak_(0.0f),
		airBrakePosition_(0.0f), airBrakeDesired_(false),
		gearPosition_(0.0f), gearDesired_(false),
		gearOverspeedTimer_(0.0f), gearDamaged_(false), gearPositionBeforeBreak_(0.0f) {
		for (int32_t i = 0; i < static_cast<int32_t>(DamageZone::Count); ++i) {
			damageState_[i] = 0.0f;
		}
	}
	~Airframe() = default;

	// 初期化
	// data: 機体データ
	void Initialize(const AirframeData& data);

	// 内蔵燃料を消費
	// amount: 消費量
	void ConsumeInternalFuel(float amount);

	// ダメージ処理
	// damage: ダメージ量
	void TakeDamage(float damage);

	// --- フラップ ---
	void SetFlapDesired(bool desired) { SetFlapMode(desired ? FlapMode::Landing : FlapMode::Raised); }
	void SetFlapMode(FlapMode mode);
	void CycleFlapMode();
	FlapMode GetFlapMode() const { return flapMode_; }
	float GetFlapTargetPosition() const;
	float GetFlapSpeedLimit() const;
	void UpdateFlap(float deltaTime, float speed);
	float GetFlapPosition() const { return flapPosition_; }
	bool  IsFlapOverspeed(float speed) const;
	bool  IsFlapDamaged() const { return flapDamaged_; }
	void  BreakFlaps(float visualPosOverride = -1.0f);
	float GetFlapPositionBeforeBreak() const { return flapPositionBeforeBreak_; }
	float GetFlapLiftBonus() const { return flapLiftBonus_; }
	float GetFlapDragBonus() const { return flapDragBonus_; }

	// --- エアブレーキ ---
	void SetAirBrakeDesired(bool desired) { airBrakeDesired_ = desired; }
	void ToggleAirBrake() { airBrakeDesired_ = !airBrakeDesired_; }
	bool IsAirBrakeDesired() const { return airBrakeDesired_; }
	void UpdateAirBrake(float deltaTime);
	float GetAirBrakePosition() const { return airBrakePosition_; }
	float GetAirBrakeDragBonus() const { return airBrakeDragBonus_; }

	// --- ランディングギア ---
	void SetGearDesired(bool desired);
	void ToggleGear();
	void ForceGearExtended() {
		gearDesired_ = true;
		gearPosition_ = 1.0f;
		gearOverspeedTimer_ = 0.0f;
		gearDamaged_ = false;
		gearLegBroken_ = { false, false, false };
	}
	bool IsGearDesired() const { return gearDesired_; }
	void UpdateGear(float deltaTime, float speed);
	float GetGearPosition() const { return gearPosition_; }
	bool  IsGearExtended() const { return gearPosition_ >= 0.95f && !AreAllGearBroken(); }
	bool  IsGearOverspeed(float speed) const;
	bool  IsGearDamaged() const { return gearDamaged_ || IsAnyGearBroken(); }
	bool  IsGearLegBroken(GearLeg leg) const { return gearLegBroken_[static_cast<size_t>(leg)]; }
	bool  IsAnyGearBroken() const { return gearLegBroken_[0] || gearLegBroken_[1] || gearLegBroken_[2]; }
	bool  AreAllGearBroken() const { return gearLegBroken_[0] && gearLegBroken_[1] && gearLegBroken_[2]; }
	void  BreakGear(float visualPosOverride = -1.0f);
	void  BreakGearLeg(GearLeg leg, float visualPosOverride = -1.0f);
	float GetGearPositionBeforeBreak() const { return gearPositionBeforeBreak_; }
	float GetGearDragBonus() const { return gearDragBonus_; }
	float GetGearHeight() const { return gearHeight_; }
	float GetGearMaxSpeed() const { return gearMaxSpeed_; }
	float GetGearMaxTravel() const { return gearMaxTravel_; }
	const MyMath::Vector3& GetNoseGearContactPos() const { return noseGearContactPos_; }
	float GetNoseWheelRadius() const { return noseWheelRadius_; }
	const MyMath::Vector3& GetMainGearContactPos() const { return mainGearContactPos_; }
	float GetMainWheelRadius() const { return mainWheelRadius_; }
	float GetInertiaPitch() const { return inertiaPitch_; }
	float GetInertiaRoll() const { return inertiaRoll_; }
	float GetInertiaYaw() const { return inertiaYaw_; }

	// --- ドラッグシュート ---
	bool HasDragChute() const { return hasDragChute_; }
	bool CanDeployDragChute(float speed, bool nearOrOnGround) const;
	void ToggleDragChute(float speed, bool nearOrOnGround);
	void UpdateDragChute(float deltaTime, float speed, bool onGroundOrBelly, float currentThrottle);
	void JettisonDragChute();
	DragChuteState GetDragChuteState() const { return dragChuteState_; }
	float GetDragChuteDeployRatio() const { return dragChuteDeployRatio_; }
	float GetDragChuteArea() const { return dragChuteArea_; }
	float GetDragChuteCd() const { return dragChuteCd_; }

	// --- ダメージ連動 ---
	void ApplyZoneDamage(DamageZone zone, float amount);
	float GetDamageState(DamageZone zone) const;

	DamageModel& GetDamageModel() { return damageModel_; }
	const DamageModel& GetDamageModel() const { return damageModel_; }

	// ダメージ補正値
	float GetEffectiveLiftCoefficient() const;   // 翼ダメージで揚力低下
	float GetEffectiveBaseDrag() const;           // ダメージで抵抗増加
	float GetControlDamageFactor() const;         // 尾翼ダメージで操舵低下
	float GetFuelLeakRate() const;                // 燃料タンクダメージで燃料漏れ

	// --- アクセッサ ---
	float GetTotalMass() const;

	float GetCurrentInternalFuel() const { return currentInternalFuel_; }
	float GetMaxInternalFuel() const { return maxInternalFuel_; }
	float GetBaseDrag() const { return baseDrag_; }
	float GetLiftCoefficient() const { return liftCoefficient_; }
	float GetWingArea() const { return wingArea_; }
	float GetCurrentHealth() const { return currentHealth_; }
	float GetMaxHealth() const { return maxHealth_; }
	float GetCenterOfGravityZ() const { return centerOfGravityZ_; }
	bool  IsDestroyed() const;

	// 揚力・失速
	float GetCriticalAoA() const { return criticalAoA_; }
	float GetMaxLiftCoefficient() const { return maxLiftCoefficient_; }
	float GetStallLiftCoefficient() const { return stallLiftCoefficient_; }

	// 誘導抵抗
	float GetAspectRatio() const { return aspectRatio_; }
	float GetOswaldEfficiency() const { return oswaldEfficiency_; }

	float GetPositiveGLimit() const { return positiveGLimit_; }
	float GetNegativeGLimit() const { return negativeGLimit_; }

private:
	// --- 物理スペック ---
	float emptyFrameMass_ = 0.0f;      // 骨組みのみの空虚重量 (kg)
	float maxInternalFuel_ = 0.0f;     // 内蔵燃料の最大容量 (kg)
	float baseDrag_ = 0.0f;            // 基本空気抵抗係数
	float liftCoefficient_ = 0.0f;     // 揚力係数
	float wingArea_ = 0.0f;            // 翼面積 (m^2)
	float maxHealth_ = 0.0f;           // 最大耐久値
	float centerOfGravityZ_ = 0.0f;    // 重心位置

	// 揚力・失速
	float criticalAoA_ = 0.0f;
	float maxLiftCoefficient_ = 0.0f;
	float stallLiftCoefficient_ = 0.0f;

	// 誘導抵抗
	float aspectRatio_ = 0.0f;
	float oswaldEfficiency_ = 0.0f;

	float positiveGLimit_ = 0.0f;
	float negativeGLimit_ = 0.0f;

	// フラップ
	float flapLiftBonus_ = 0.0f;
	float flapDragBonus_ = 0.0f;
	float flapMaxSpeed_ = 0.0f;
	float flapDeploySpeed_ = 0.0f;

	// エアブレーキ
	float airBrakeDragBonus_ = 0.0f;
	float airBrakeDeploySpeed_ = 0.0f;

	// ランディングギア
	float gearDragBonus_ = 0.06f;
	float gearMaxSpeed_ = 145.0f;
	float gearDeploySpeed_ = 0.45f;
	float gearHeight_ = 1.94f;
	float gearMaxTravel_ = 0.28f;
	MyMath::Vector3 noseGearContactPos_ = { 0.0f, -2.021f, 4.620f };
	float noseWheelRadius_ = 0.241f;
	MyMath::Vector3 mainGearContactPos_ = { 1.660f, -2.022f, -0.820f };
	float mainWheelRadius_ = 0.342f;
	float inertiaPitch_ = 75000.0f;
	float inertiaRoll_ = 16000.0f;
	float inertiaYaw_ = 85000.0f;

	// ドラッグシュート
	bool  hasDragChute_ = true;
	float dragChuteArea_ = 16.0f;
	float dragChuteCd_ = 1.25f;
	float dragChuteMaxSpeed_ = 105.0f;
	float dragChuteAutoCutSpeed_ = 14.0f;

	// --- 現在の状態 ---
	float currentInternalFuel_; // 現在の内蔵燃料 (kg)
	float currentHealth_;       // 現在の耐久値

	// フラップ状態
	float flapPosition_;        // 0.0 ～ 1.0
	bool  flapDesired_;
	FlapMode flapMode_;
	float flapOverspeedTimer_;
	bool  flapDamaged_;
	float flapPositionBeforeBreak_;

	// エアブレーキ状態
	float airBrakePosition_;    // 0.0 ～ 1.0
	bool  airBrakeDesired_;

	// ランディングギア状態
	float gearPosition_;
	bool  gearDesired_;
	float gearOverspeedTimer_;
	bool  gearDamaged_;
	float gearPositionBeforeBreak_;
	std::array<bool, 3> gearLegBroken_{ { false, false, false } };

	// ドラッグシュート状態
	DragChuteState dragChuteState_ = DragChuteState::Stowed;
	float dragChuteDeployRatio_ = 0.0f;
	float dragChuteLowSpeedTimer_ = 0.0f;

	// ダメージ状態
	float damageState_[static_cast<int32_t>(DamageZone::Count)];

	// 詳細パーツダメージモデル
	DamageModel damageModel_;
};

