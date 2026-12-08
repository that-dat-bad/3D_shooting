#include "FlightModel.h"
#include <cmath>
#include <algorithm>

// --- 定数 ---
namespace {
	constexpr float kGravity = 9.81f;            // 重力加速度 (m/s^2)
	constexpr float kSeaLevelDensity = 1.225f;   // 海面気圧での空気密度
	constexpr float kScaleHeight = 8500.0f;      // 大気のスケールハイト (m)
	constexpr float kPi = 3.14159265358979f;

	constexpr float kPitchRate = 1.8f;           // ピッチ角速度 (rad/s) ≈ 103 deg/s
	constexpr float kRollRate = 4.2f;            // ロール角速度 rad/s
	constexpr float kYawRate = 0.9f;             // ヨー角速度 (rad/s)

	constexpr float kGDamageRate = 0.05f;        // G超過時の翼ダメージレート
	constexpr float kBlackoutOnsetG = 5.0f;      // ブラックアウト開始G
	constexpr float kRedoutOnsetG = -2.0f;       // レッドアウト開始G
	constexpr float kGEffectBuildRate = 0.1f;     // G効果の増加速度
	constexpr float kGEffectRecoveryRate = 0.5f;  // G効果の回復速度
}


// ===========================================================
// コンストラクタ
// ===========================================================
FlightModel::FlightModel()
	: position_{ 0.0f, 0.0f, 0.0f }
	, velocity_{ 0.0f, 0.0f, 0.0f }
	, acceleration_{ 0.0f, 0.0f, 0.0f }
	, orientation_{ 0.0f, 0.0f, 0.0f, 1.0f } // 単位クォータニオン
	, currentAoA_(0.0f)
	, currentSideslip_(0.0f)
	, currentG_(1.0f)
	, isStalling_(false)
	, aoaLimiterEnabled_(true)
	, aoaLimiterActive_(false)
	, blackoutFactor_(0.0f)
	, redoutFactor_(0.0f)
	, blackoutToleranceTimer_(0.0f)
	, redoutToleranceTimer_(0.0f)
	, isInvulnerable_(false)
	, gEffectsEnabled_(true)
	, isAutopilot_(false)
	, targetThrottle_(0.0f)
	, inputPitch_(0.0f)
	, inputRoll_(0.0f)
	, inputYaw_(0.0f)
{
}


// ===========================================================
// 初期化
// ===========================================================
void FlightModel::Initialize(const AirframeData& airframeData, const EngineData& engineData)
{
	airframe_.Initialize(airframeData);
	engine_.Initialize(engineData);

	// 物理ステータスをリセット
	position_ = { 0.0f, 0.0f, 0.0f };
	velocity_ = { 0.0f, 0.0f, 0.0f };
	acceleration_ = { 0.0f, 0.0f, 0.0f };
	orientation_ = { 0.0f, 0.0f, 0.0f, 1.0f };
	angularVelocity_ = { 0.0f, 0.0f, 0.0f };

	// 拡張状態のリセット
	currentAoA_ = 0.0f;
	currentSideslip_ = 0.0f;
	currentG_ = 1.0f;
	isStalling_ = false;
	aoaLimiterEnabled_ = true;
	aoaLimiterActive_ = false;
	blackoutFactor_ = 0.0f;
	redoutFactor_ = 0.0f;
	blackoutToleranceTimer_ = 0.0f;
	redoutToleranceTimer_ = 0.0f;
	isInvulnerable_ = false;
	gEffectsEnabled_ = true;
	isAutopilot_ = false;
	groundElevation_ = kDefaultGroundElevation;
	isOnGround_ = false;
	wheelBrakeInput_ = false;

	// 入力状態をリセット
	targetThrottle_ = 0.0f;
	inputPitch_ = 0.0f;
	inputRoll_ = 0.0f;
	inputYaw_ = 0.0f;
}


// ===========================================================
// 毎フレームの更新処理
// ===========================================================
void FlightModel::Update(float deltaTime)
{
	// 0. ダメージモデルの火災・漏れなどの毎フレーム経過更新
	airframe_.GetDamageModel().UpdateEffects(deltaTime);

	// 1. エンジンの更新
	engine_.Update(deltaTime, targetThrottle_);

	// 2. 燃料消費 + 燃料漏れ
	float fuelConsumption = engine_.GetFuelConsumptionRate() * deltaTime;
	float fuelLeak = airframe_.GetFuelLeakRate() * deltaTime;
	airframe_.ConsumeInternalFuel(fuelConsumption + fuelLeak);

	// 3. フラップ・エアブレーキ・ギアの更新
	float speed = MyMath::Length(velocity_);
	airframe_.UpdateFlap(deltaTime, speed);
	airframe_.UpdateAirBrake(deltaTime);
	airframe_.UpdateGear(deltaTime, speed);

	// 4. ペイロードの更新
	for (auto& payload : payloads_) {
		payload->Update(deltaTime);
	}

	// 4.5. オートパイロットモード時のバイパス
	if (isAutopilot_) {
		position_ = MyMath::Add(position_, MyMath::Multiply(deltaTime, velocity_));
		currentG_ = 1.0f;
		currentAoA_ = 0.0f;
		currentSideslip_ = 0.0f;
		isStalling_ = false;
		aoaLimiterActive_ = false;
		blackoutFactor_ = 0.0f;
		redoutFactor_ = 0.0f;
		blackoutToleranceTimer_ = 0.0f;
		redoutToleranceTimer_ = 0.0f;
		return;
	}

	// 5. AoAと横滑り角の計算
	currentAoA_ = CalculateAoA();
	currentSideslip_ = CalculateSideslip();

	// 失速判定
	isStalling_ = std::fabs(currentAoA_) > airframe_.GetCriticalAoA();

	// 6. 姿勢の更新
	UpdateOrientation(deltaTime);

	// 7. 合力を計算
	MyMath::Vector3 totalForce = CalculateTotalForce(deltaTime);

	// 8. 加速度 = 力 / 質量
	float totalMass = GetTotalMass();
	MyMath::Vector3 prevVelocity = velocity_;

	if (totalMass > 0.0f) {
		float invMass = 1.0f / totalMass;
		acceleration_ = MyMath::Multiply(invMass, totalForce);
	}

	// 9. 速度の更新
	velocity_ = MyMath::Add(velocity_, MyMath::Multiply(deltaTime, acceleration_));

	// 10. 位置の更新
	position_ = MyMath::Add(position_, MyMath::Multiply(deltaTime, velocity_));

	// 10.5. ギア接地・滑走・地面衝突判定
	inWaterContact_ = false;
	if (hasWaterSurface_ && waterDepth_ >= 1.2f) {
		inWaterContact_ = airframe_.GetDamageModel().ProcessWaterCollision(
			position_, orientation_, velocity_, angularVelocity_, deltaTime, waterElevation_, waterDepth_, false);
	}
	isOnGround_ = false;
	bool handledGearLanding = false;
	const float gearFloorY = groundElevation_ + airframe_.GetGearHeight();
	if (!inWaterContact_ && airframe_.IsGearExtended() && GetUpDirection().y > 0.75f && position_.y <= gearFloorY) {
		if (velocity_.y > -9.0f && speed < 130.0f) {
			isOnGround_ = true;
			handledGearLanding = true;
			position_.y = gearFloorY;
			if (velocity_.y < 0.0f) {
				velocity_.y = 0.0f;
			}
			const float frictionRate = wheelBrakeInput_ ? 1.8f : 0.18f;
			const float horizDamp = std::exp(-frictionRate * deltaTime);
			velocity_.x *= horizDamp;
			velocity_.z *= horizDamp;
			if (wheelBrakeInput_ && std::hypot(velocity_.x, velocity_.z) < 2.0f) {
				velocity_.x = 0.0f;
				velocity_.z = 0.0f;
			}
			const float rotDamp = std::exp(-6.0f * deltaTime);
			angularVelocity_.x *= rotDamp;
			angularVelocity_.z *= rotDamp;
		}
	}
	if (!handledGearLanding) {
		airframe_.GetDamageModel().ProcessGroundCollision(position_, orientation_, velocity_, angularVelocity_, deltaTime, groundElevation_);
	}

	// 11. G計算
	if (deltaTime > 0.0001f) {
		MyMath::Vector3 deltaV = MyMath::Subtract(velocity_, prevVelocity);
		MyMath::Vector3 accelNoGravity = MyMath::Multiply(1.0f / deltaTime, deltaV);
		// 重力を除外
		accelNoGravity = MyMath::Add(accelNoGravity, { 0.0f, kGravity, 0.0f });

		// 機体のUp軸方向のG成分
		MyMath::Vector3 up = GetUpDirection();
		currentG_ = MyMath::Dot(accelNoGravity, up) / kGravity;
	}

	// 12. G効果の更新
	UpdateGEffects(deltaTime);
}


// ===========================================================
// ペイロードの追加
// ===========================================================
void FlightModel::AddPayload(std::unique_ptr<IPayload> payload)
{
	payloads_.push_back(std::move(payload));
}


// ===========================================================
// 全武装を発射
// ===========================================================
void FlightModel::FireWeapons()
{
	for (auto& payload : payloads_) {
		payload->Fire();
	}
}


// ===========================================================
// 総質量の取得
// ===========================================================
float FlightModel::GetTotalMass() const
{
	float mass = airframe_.GetTotalMass() + engine_.GetMass();

	for (const auto& payload : payloads_) {
		mass += payload->GetWeight();
	}

	return mass;
}


// ===========================================================
// ===========================================================
float FlightModel::CalculateAirDensity(float altitude) const
{
	// 高度に応じた空気密度計算
	float alt = (std::max)(altitude, 0.0f);
	return kSeaLevelDensity * std::exp(-alt / kScaleHeight);
}


// ===========================================================
// 迎え角の計算
// ===========================================================
float FlightModel::CalculateAoA() const
{
	float speed = MyMath::Length(velocity_);
	if (speed < 1.0f) { return 0.0f; }

	MyMath::Vector3 velDir = MyMath::Normalize(velocity_);
	MyMath::Vector3 forward = GetForwardDirection();
	MyMath::Vector3 up = GetUpDirection();

	float localForwardVel = MyMath::Dot(velDir, forward);
	float localUpVel = MyMath::Dot(velDir, up);

	// ピッチ方向の迎え角を計算
	return std::atan2(-localUpVel, localForwardVel);
}

// ===========================================================
// 横滑り角の計算
// ===========================================================
float FlightModel::CalculateSideslip() const
{
	float speed = MyMath::Length(velocity_);
	if (speed < 1.0f) { return 0.0f; }

	MyMath::Vector3 velDir = MyMath::Normalize(velocity_);
	float localForwardVel = MyMath::Dot(velDir, GetForwardDirection());
	float localRightVel = MyMath::Dot(velDir, GetRightDirection());

	return std::atan2(localRightVel, (std::max)(0.1f, localForwardVel));
}


// ===========================================================
// 迎え角に応じた揚力係数の計算
// ===========================================================
float FlightModel::CalculateLiftCoefficient(float aoa) const
{
	float criticalAoA = airframe_.GetCriticalAoA();
	float maxCL = airframe_.GetMaxLiftCoefficient();
	float stallCL = airframe_.GetStallLiftCoefficient();
	float baseCL = airframe_.GetLiftCoefficient(); // 迎え角0での揚力係数

	float cl = 0.0f;
	if (aoa >= 0.0f) {
		if (aoa <= criticalAoA) {
			cl = baseCL + (maxCL - baseCL) * (aoa / criticalAoA);
		} else {
			float overStallRatio = (aoa - criticalAoA) / criticalAoA;
			overStallRatio = (std::min)(overStallRatio, 1.0f);
			cl = maxCL - (maxCL - stallCL) * overStallRatio;
		}
	} else {
		// 負の迎え角
		float absAoA = -aoa;
		if (absAoA <= criticalAoA) {
			// baseCLから始まり、負方向の最大値へ向かう
			cl = baseCL - (maxCL + baseCL) * (absAoA / criticalAoA);
		} else {
			float overStallRatio = (absAoA - criticalAoA) / criticalAoA;
			overStallRatio = (std::min)(overStallRatio, 1.0f);
			cl = -maxCL + (maxCL - stallCL) * overStallRatio;
		}
	}

	return cl;
}


// ===========================================================
// 速度依存の操舵効率
// ===========================================================
float FlightModel::CalculateControlEfficiency(float speed) const
{
	if (speed < 30.0f) { return speed / 30.0f * 0.3f; }
	if (speed < 100.0f) { return 0.3f + (speed - 30.0f) / 70.0f * 0.7f; }
	if (speed < 300.0f) { return 1.0f; }
	if (speed < 500.0f) { return 1.0f - (speed - 300.0f) / 200.0f * 0.5f; }
	return 0.5f;
}


// ===========================================================
// 現在の総合操舵効率を取得
// ===========================================================
float FlightModel::GetCurrentControlEfficiency() const
{
	const float speed = MyMath::Length(velocity_);
	float controlEff = CalculateControlEfficiency(speed);
	controlEff *= airframe_.GetControlDamageFactor();
	const float gPenalty = 1.0f - (std::max)(blackoutFactor_, redoutFactor_) * 0.8f;
	return controlEff * gPenalty;
}


// ===========================================================
// 現在動圧と迎え角上限から利用可能な最大正Gを取得
// ===========================================================
float FlightModel::GetAvailablePositiveG() const
{
	const float totalMass = GetTotalMass();
	if (totalMass <= 1.0f) {
		return 1.0f;
	}
	const float speed = MyMath::Length(velocity_);
	if (speed < 1.0f) {
		return 0.0f;
	}

	const float airDensity = CalculateAirDensity(position_.y);
	const float dynamicPressure = 0.5f * airDensity * speed * speed;
	const float wingArea = (std::max)(1.0f, airframe_.GetWingArea());
	const float maxAoA = aoaLimiterEnabled_
		? (std::max)(0.12f, airframe_.GetCriticalAoA() * 0.92f)
		: airframe_.GetCriticalAoA();

	float maxCL = CalculateLiftCoefficient(maxAoA);
	maxCL += airframe_.GetFlapPosition() * airframe_.GetFlapLiftBonus();

	const float wingDmgL = airframe_.GetDamageState(DamageZone::LeftWing);
	const float wingDmgR = airframe_.GetDamageState(DamageZone::RightWing);
	const float wingDamageFactor = 1.0f - (wingDmgL + wingDmgR) * 0.5f * 0.8f;
	maxCL *= wingDamageFactor;

	const float maxLift = dynamicPressure * (std::max)(0.0f, maxCL) * wingArea;
	const float availG = maxLift / (totalMass * kGravity);
	return std::clamp(availG, 0.0f, airframe_.GetPositiveGLimit());
}


// ===========================================================
// 合力の計算
// ===========================================================
MyMath::Vector3 FlightModel::CalculateTotalForce(float deltaTime)
{
	(void)deltaTime;

	MyMath::Vector3 totalForce = { 0.0f, 0.0f, 0.0f };
	float speed = MyMath::Length(velocity_);
	float altitude = position_.y;

	// 高度依存の空気密度
	float airDensity = CalculateAirDensity(altitude);

	// 動圧 q = 0.5 * ρ * v²
	float dynamicPressure = 0.5f * airDensity * speed * speed;
	float wingArea = airframe_.GetWingArea();


	// --- 1. 推力 ---
	float engineDamage = airframe_.GetDamageState(DamageZone::Engine);
	float thrustMag = engine_.GetThrustAtAltitude(altitude, engineDamage);
	MyMath::Vector3 forward = GetForwardDirection();
	MyMath::Vector3 thrust = MyMath::Multiply(thrustMag, forward);
	totalForce = MyMath::Add(totalForce, thrust);


	// --- 2. 重力 ---
	float totalMass = GetTotalMass();
	MyMath::Vector3 gravity = { 0.0f, -kGravity * totalMass, 0.0f };
	totalForce = MyMath::Add(totalForce, gravity);


	// --- 3. 揚力 ---
	if (speed > 1.0f) {
		float cl = CalculateLiftCoefficient(currentAoA_);

		// フラップによるCL増加
		cl += airframe_.GetFlapPosition() * airframe_.GetFlapLiftBonus();

		// 翼ダメージ補正
		float wingDmgL = airframe_.GetDamageState(DamageZone::LeftWing);
		float wingDmgR = airframe_.GetDamageState(DamageZone::RightWing);
		float wingDamageFactor = 1.0f - (wingDmgL + wingDmgR) * 0.5f * 0.8f;
		cl *= wingDamageFactor;

		float liftMag = dynamicPressure * cl * wingArea;
		MyMath::Vector3 up = GetUpDirection();
		MyMath::Vector3 lift = MyMath::Multiply(liftMag, up);
		totalForce = MyMath::Add(totalForce, lift);


		// --- 4. 誘導抵抗 ---
		float ar = airframe_.GetAspectRatio();
		float e = airframe_.GetOswaldEfficiency();
		if (ar > 0.0f && e > 0.0f) {
			float inducedCd = (cl * cl) / (kPi * ar * e);
			float inducedDragMag = dynamicPressure * inducedCd * wingArea;
			MyMath::Vector3 velDir = MyMath::Normalize(velocity_);
			MyMath::Vector3 inducedDrag = MyMath::Multiply(-inducedDragMag, velDir);
			totalForce = MyMath::Add(totalForce, inducedDrag);
		}
	}


	// --- 5. 寄生抵抗 ---
	if (speed > 0.001f) {
		float totalCd = airframe_.GetEffectiveBaseDrag();

		// フラップの追加抵抗
		totalCd += airframe_.GetFlapPosition() * airframe_.GetFlapDragBonus();

		// エアブレーキの追加抵抗
		totalCd += airframe_.GetAirBrakePosition() * airframe_.GetAirBrakeDragBonus();

		// ランディングギアの追加抵抗
		totalCd += airframe_.GetGearPosition() * airframe_.GetGearDragBonus();

		// ペイロードの追加抵抗
		for (const auto& payload : payloads_) {
			totalCd += payload->GetDragCoeff();
		}

		float parasiteDragMag = dynamicPressure * totalCd * wingArea;
		MyMath::Vector3 velDir = MyMath::Normalize(velocity_);
		MyMath::Vector3 parasiteDrag = MyMath::Multiply(-parasiteDragMag, velDir);
		totalForce = MyMath::Add(totalForce, parasiteDrag);

		// --- 6. 横滑り抵抗 ---
		MyMath::Vector3 right = GetRightDirection();
		float sideVel = MyMath::Dot(velocity_, right);
		// 横滑り速度に対する強力な抵抗をかける
		float sideDragMag = dynamicPressure * wingArea * 0.5f * (sideVel / speed) * 5.0f;
		MyMath::Vector3 sideForce = MyMath::Multiply(-sideDragMag, right);
		totalForce = MyMath::Add(totalForce, sideForce);
	}

	return totalForce;
}


// ===========================================================
// 姿勢の更新
// ===========================================================
void FlightModel::UpdateOrientation(float deltaTime)
{
	float speed = MyMath::Length(velocity_);

	// 速度・ダメージ・G効果を考慮した総合操舵効率
	float controlEff = GetCurrentControlEfficiency();

	// --- 重心と圧力中心の概念に基づくピッチモーメント計算 ---
	float airDensity = CalculateAirDensity(position_.y);
	float dynamicPressure = 0.5f * airDensity * speed * speed;
	float cl = CalculateLiftCoefficient(currentAoA_);
	float wingLiftForce = dynamicPressure * airframe_.GetWingArea() * std::fabs(cl);

	const float kNormalCPOffsetZ = -0.2f;
	float currentCPOffsetZ = kNormalCPOffsetZ;

	float stallDepth = 0.0f;
	if (isStalling_) {
		stallDepth = std::fabs(currentAoA_) - airframe_.GetCriticalAoA();
		float cgZ = airframe_.GetCenterOfGravityZ();
		if (cgZ >= 0.0f) {
			currentCPOffsetZ -= stallDepth * 5.0f;
		} else {
			currentCPOffsetZ += stallDepth * 5.0f;
		}
	}

	float wingTorque = wingLiftForce * (-currentCPOffsetZ);
	float tailTrimTorque = -(wingLiftForce * (-kNormalCPOffsetZ));
	float totalPitchTorque = wingTorque + tailTrimTorque;

	const float kInverseInertiaY = 0.00005f;
	float aerodynamicPitchMoment = totalPitchTorque * kInverseInertiaY;

	// オーバーシュートによる振動防止
	if (isStalling_ && deltaTime > 0.0001f) {
		float maxMoment = (stallDepth * 0.5f) / deltaTime;
		if (aerodynamicPitchMoment > maxMoment) {
			aerodynamicPitchMoment = maxMoment;
		}
	}

	if (currentAoA_ < 0.0f) {
		aerodynamicPitchMoment = -aerodynamicPitchMoment;
	}

	// =====================================================
	// 角加速度の計算
	// =====================================================
	// AoAリミッターによるピッチ入力制限
	float effectivePitchInput = inputPitch_;
	aoaLimiterActive_ = false;
	if (aoaLimiterEnabled_ && speed > 25.0f) {
		const float maxAllowedAoA = (std::max)(0.12f, airframe_.GetCriticalAoA() * 0.92f);
		const float softStartAoA = maxAllowedAoA * 0.84f;
		const float aoaSpan = (std::max)(0.01f, maxAllowedAoA - softStartAoA);

		if (currentAoA_ > softStartAoA) {
			const float t = std::clamp((currentAoA_ - softStartAoA) / aoaSpan, 0.0f, 1.0f);
			if (effectivePitchInput < 0.0f) {
				effectivePitchInput *= (1.0f - t);
				if (t > 0.05f) { aoaLimiterActive_ = true; }
			}
			if (currentAoA_ > maxAllowedAoA) {
				const float pushDown = std::clamp((currentAoA_ - maxAllowedAoA) * 3.0f, 0.0f, 0.6f);
				effectivePitchInput = (std::max)(effectivePitchInput, pushDown);
				aoaLimiterActive_ = true;
			}
		} else if (currentAoA_ < -softStartAoA) {
			const float t = std::clamp((-currentAoA_ - softStartAoA) / aoaSpan, 0.0f, 1.0f);
			if (effectivePitchInput > 0.0f) {
				effectivePitchInput *= (1.0f - t);
				if (t > 0.05f) { aoaLimiterActive_ = true; }
			}
			if (currentAoA_ < -maxAllowedAoA) {
				const float pullUp = -std::clamp((-currentAoA_ - maxAllowedAoA) * 3.0f, 0.0f, 0.6f);
				effectivePitchInput = (std::min)(effectivePitchInput, pullUp);
				aoaLimiterActive_ = true;
			}
		}
	}

	// 操舵入力は目標角速度への追従として作用
	float targetPitchRate = effectivePitchInput * kPitchRate * controlEff;
	float targetRollRate  = inputRoll_  * kRollRate  * controlEff;
	float targetYawRate   = inputYaw_   * kYawRate   * controlEff;

	// 空力ダンピング係数
	float dampingBase = 7.5f;
	float speedFactor = 1.0f;
	if (speed > 30.0f) {
		speedFactor = std::clamp(speed / 150.0f, 0.5f, 2.0f);
	}
	float damping = dampingBase * speedFactor;

	// 角速度を目標値に向けて滑らかに追従
	float smoothT = 1.0f - std::exp(-damping * deltaTime);

	angularVelocity_.x += (targetPitchRate - angularVelocity_.x) * smoothT;
	angularVelocity_.z += (targetRollRate  - angularVelocity_.z) * smoothT;
	angularVelocity_.y += (targetYawRate   - angularVelocity_.y) * smoothT;

	// 空力静安定: 現在速度の1G釣合い迎え角を基準にデッドバンド外のみ穏やかに復元
	if (speed > 20.0f) {
		const float aeroSpeedScale = std::clamp(speed / 120.0f, 0.25f, 1.8f);
		const float wingArea = (std::max)(1.0f, airframe_.GetWingArea());
		const float maxCL = airframe_.GetMaxLiftCoefficient();
		const float baseCL = airframe_.GetLiftCoefficient();
		const float critAoA = (std::max)(0.1f, airframe_.GetCriticalAoA());
		const float reqCL = std::clamp((GetTotalMass() * kGravity) / (std::max)(1.0f, dynamicPressure * wingArea), 0.0f, maxCL);
		const float clSlope = (std::max)(0.1f, (maxCL - baseCL) / critAoA);
		const float levelTrimAoA = std::clamp((reqCL - baseCL) / clSlope, 0.0f, critAoA * 0.65f);
		const float trimAoA = levelTrimAoA * std::clamp(GetUpDirection().y, -1.0f, 1.0f);

		constexpr float kTrimDeadband = 0.030f;
		const float aoaDiff = currentAoA_ - trimAoA;
		float aoaExcess = 0.0f;
		if (aoaDiff > kTrimDeadband) {
			aoaExcess = aoaDiff - kTrimDeadband;
		} else if (aoaDiff < -kTrimDeadband) {
			aoaExcess = aoaDiff + kTrimDeadband;
		}
		const float pitchStability = aoaLimiterEnabled_ ? 0.55f : 0.30f;
		angularVelocity_.x += aoaExcess * pitchStability * aeroSpeedScale * deltaTime;

		const float yawWeathervane = 2.0f;
		angularVelocity_.y += currentSideslip_ * yawWeathervane * aeroSpeedScale * deltaTime;
	}

	// 空力ピッチモーメントは角加速度として直接加算
	angularVelocity_.x += aerodynamicPitchMoment * deltaTime;

	// 左右翼の揚力差による空気力学的ロールモーメント計算
	float asymRoll = airframe_.GetDamageModel().GetAsymmetricRollMoment();
	if (std::fabs(asymRoll) > 0.001f && speed > 5.0f) {
		float dynamicPress = 0.5f * CalculateAirDensity(position_.y) * speed * speed;
		float totalWingLift = dynamicPress * airframe_.GetWingArea() * std::fabs(CalculateLiftCoefficient(currentAoA_));
		float wingArm = 2.5f; // 翼の中心までのモーメントアーム (m)
		
		// 右翼揚力 > 左翼揚力 の時、asymRoll > 0 となり、正の角加速度を加算して左へロール
		float rollTorque = asymRoll * (totalWingLift * 0.5f) * wingArm;
		const float kInverseInertiaZ = 0.00005f; // 慣性モーメントの逆数
		float rollAlpha = rollTorque * kInverseInertiaZ;
		
		angularVelocity_.z += rollAlpha * deltaTime;
	}

	// =====================================================
	// 角速度から姿勢を更新
	// =====================================================
	float pitchAngle = angularVelocity_.x * deltaTime;
	float rollAngle  = angularVelocity_.z * deltaTime;
	float yawAngle   = angularVelocity_.y * deltaTime;

	// ローカル軸の取得
	MyMath::Vector3 right = GetRightDirection();
	MyMath::Vector3 up = GetUpDirection();
	MyMath::Vector3 forward = GetForwardDirection();

	// 各軸回りの微小回転クォータニオンを生成して合成
	auto makeRotation = [](const MyMath::Vector3& axis, float angle) -> MyMath::Quaternion {
		float halfAngle = angle * 0.5f;
		float s = std::sin(halfAngle);
		float c = std::cos(halfAngle);
		return { axis.x * s, axis.y * s, axis.z * s, c };
	};

	// クォータニオンの乗算
	auto qMul = [](const MyMath::Quaternion& a, const MyMath::Quaternion& b) -> MyMath::Quaternion {
		return {
			a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
			a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
			a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
			a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
		};
	};

	// ピッチ → ヨー → ロール の順に回転を適用
	MyMath::Quaternion qPitch = makeRotation(right, pitchAngle);
	MyMath::Quaternion qYaw = makeRotation(up, yawAngle);
	MyMath::Quaternion qRoll = makeRotation(forward, rollAngle);

	MyMath::Quaternion combined = qMul(qRoll, qMul(qYaw, qPitch));
	orientation_ = qMul(combined, orientation_);

	// クォータニオンの正規化
	float len = std::sqrt(
		orientation_.x * orientation_.x +
		orientation_.y * orientation_.y +
		orientation_.z * orientation_.z +
		orientation_.w * orientation_.w
	);
	if (len > 0.0001f) {
		float invLen = 1.0f / len;
		orientation_.x *= invLen;
		orientation_.y *= invLen;
		orientation_.z *= invLen;
		orientation_.w *= invLen;
	}
}


// ===========================================================
// ===========================================================
void FlightModel::UpdateGEffects(float deltaTime)
{
	// G効果が無効化されている場合、またはオートパイロット時
	if (!gEffectsEnabled_ || isAutopilot_) {
		blackoutFactor_ = 0.0f;
		redoutFactor_ = 0.0f;
		blackoutToleranceTimer_ = 0.0f;
		redoutToleranceTimer_ = 0.0f;
		return;
	}

	// --- Gエフェクト進行の共通処理 ---
	auto UpdateGEffect = [&](float currentG, float onsetG, float buildRate, float& toleranceTimer, float& factor) {
		bool isTriggered = false;
		float excess = 0.0f;
		
		// 閾値判定
		if (onsetG > 0.0f && currentG > onsetG) {
			isTriggered = true;
			excess = currentG - onsetG;
		} else if (onsetG < 0.0f && currentG < onsetG) {
			isTriggered = true;
			excess = onsetG - currentG; // 超過分を正の値にする
		}

		if (isTriggered) {
			// 規定Gを超えたら、まずは猶予タイマーを進める
			toleranceTimer += deltaTime;
			if (toleranceTimer >= 0.3f) { // 0.3秒耐えたら症状が出始める
				factor += excess * buildRate * deltaTime;
			}
		} else {
			toleranceTimer -= deltaTime * 2.0f;
			toleranceTimer = (std::max)(0.0f, toleranceTimer);
			factor -= kGEffectRecoveryRate * deltaTime;
		}
		
		// 0.0 ～ 1.0 の範囲にクランプ
		factor = std::clamp(factor, 0.0f, 1.0f);
	};

	// ブラックアウトとレッドアウトを共通処理で更新
	UpdateGEffect(currentG_, kBlackoutOnsetG, kGEffectBuildRate, blackoutToleranceTimer_, blackoutFactor_);
	UpdateGEffect(currentG_, kRedoutOnsetG, kGEffectBuildRate * 1.5f, redoutToleranceTimer_, redoutFactor_);

	// --- 構造G超過ダメージ ---
	if (isInvulnerable_) {
		return;
	}

	float posLimit = airframe_.GetPositiveGLimit();
	float negLimit = airframe_.GetNegativeGLimit();

	if (currentG_ > posLimit) {
		float overG = currentG_ - posLimit;
		airframe_.ApplyZoneDamage(DamageZone::LeftWing, overG * kGDamageRate * deltaTime);
		airframe_.ApplyZoneDamage(DamageZone::RightWing, overG * kGDamageRate * deltaTime);
	}
	if (currentG_ < negLimit) {
		float overG = negLimit - currentG_;
		airframe_.ApplyZoneDamage(DamageZone::LeftWing, overG * kGDamageRate * deltaTime);
		airframe_.ApplyZoneDamage(DamageZone::RightWing, overG * kGDamageRate * deltaTime);
	}
}


// ===========================================================
// 方向ベクトルの取得
// ===========================================================
MyMath::Vector3 FlightModel::GetForwardDirection() const
{
	// クォータニオンで (0,0,1) を回転させた結果
	float x = orientation_.x;
	float y = orientation_.y;
	float z = orientation_.z;
	float w = orientation_.w;

	return {
		2.0f * (x * z + w * y),
		2.0f * (y * z - w * x),
		1.0f - 2.0f * (x * x + y * y)
	};
}

MyMath::Vector3 FlightModel::GetUpDirection() const
{
	// クォータニオンで (0,1,0) を回転させた結果
	float x = orientation_.x;
	float y = orientation_.y;
	float z = orientation_.z;
	float w = orientation_.w;

	return {
		2.0f * (x * y - w * z),
		1.0f - 2.0f * (x * x + z * z),
		2.0f * (y * z + w * x)
	};
}

MyMath::Vector3 FlightModel::GetRightDirection() const
{
	// クォータニオンで (1,0,0) を回転させた結果
	float x = orientation_.x;
	float y = orientation_.y;
	float z = orientation_.z;
	float w = orientation_.w;

	return {
		1.0f - 2.0f * (y * y + z * z),
		2.0f * (x * y + w * z),
		2.0f * (x * z - w * y)
	};
}

MyMath::Matrix4x4 FlightModel::GetWorldMatrix() const
{
	// スケール、回転、平行移動からアフィン行列を合成
	MyMath::Matrix4x4 rotMat = MyMath::MakeRotateMatrix(orientation_);
	MyMath::Matrix4x4 transMat = MyMath::MakeTranslateMatrix(position_);
	return MyMath::Multiply(rotMat, transMat);
}
