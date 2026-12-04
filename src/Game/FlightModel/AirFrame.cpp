#include "AirFrame.h"
#include <algorithm>
#include <cmath>

void Airframe::Initialize(const AirframeData& data) {
	// --- 既存パラメータ ---
	emptyFrameMass_ = data.emptyFrameMass;
	maxInternalFuel_ = data.maxInternalFuel;
	baseDrag_ = data.baseDrag;
	liftCoefficient_ = data.liftCoefficient;
	wingArea_ = data.wingArea;
	maxHealth_ = data.maxHealth;
	centerOfGravityZ_ = data.centerOfGravityZ;

	// --- 揚力・失速 ---
	criticalAoA_ = data.criticalAoA;
	maxLiftCoefficient_ = data.maxLiftCoefficient;
	stallLiftCoefficient_ = data.stallLiftCoefficient;

	// --- 誘導抵抗 ---
	aspectRatio_ = data.aspectRatio;
	oswaldEfficiency_ = data.oswaldEfficiency;

	// --- G制限 ---
	positiveGLimit_ = data.positiveGLimit;
	negativeGLimit_ = data.negativeGLimit;

	// --- フラップ ---
	flapLiftBonus_ = data.flapLiftBonus;
	flapDragBonus_ = data.flapDragBonus;
	flapMaxSpeed_ = data.flapMaxSpeed;
	flapDeploySpeed_ = data.flapDeploySpeed;

	// --- エアブレーキ ---
	airBrakeDragBonus_ = data.airBrakeDragBonus;
	airBrakeDeploySpeed_ = data.airBrakeDeploySpeed;

	// --- ランディングギア ---
	gearDragBonus_ = data.gearDragBonus;
	gearMaxSpeed_ = data.gearMaxSpeed;
	gearDeploySpeed_ = data.gearDeploySpeed;
	gearHeight_ = data.gearHeight;

	// --- 状態の初期化 ---
	currentInternalFuel_ = maxInternalFuel_; // 初期状態では満タン
	currentHealth_ = maxHealth_;             // 初期状態ではフル耐久

	flapPosition_ = 0.0f;
	flapDesired_ = false;
	flapMode_ = FlapMode::Raised;
	flapOverspeedTimer_ = 0.0f;
	flapDamaged_ = false;
	airBrakePosition_ = 0.0f;
	airBrakeDesired_ = false;
	gearPosition_ = 0.0f;
	gearDesired_ = false;
	gearOverspeedTimer_ = 0.0f;
	gearDamaged_ = false;

	for (int i = 0; i < static_cast<int>(DamageZone::Count); ++i) {
		damageState_[i] = 0.0f;
	}

	damageModel_.Initialize();
}

void Airframe::ConsumeInternalFuel(float amount) {
	currentInternalFuel_ -= amount;
	currentInternalFuel_ = (std::max)(currentInternalFuel_, 0.0f);
}

void Airframe::TakeDamage(float damage) {
	currentHealth_ -= damage;
	currentHealth_ = (std::max)(currentHealth_, 0.0f);
}

float Airframe::GetTotalMass() const {
	return emptyFrameMass_ + currentInternalFuel_;
}

bool Airframe::IsDestroyed() const {
	return damageModel_.IsCriticallyDamaged() || currentHealth_ <= 0.0f;
}


// ===========================================================
// フラップの更新
// ===========================================================
void Airframe::SetFlapMode(FlapMode mode) {
	if (flapDamaged_) {
		flapMode_ = FlapMode::Raised;
		flapDesired_ = false;
		return;
	}
	flapMode_ = mode;
	flapDesired_ = (mode != FlapMode::Raised);
}

void Airframe::CycleFlapMode() {
	if (flapDamaged_) {
		flapMode_ = FlapMode::Raised;
		flapDesired_ = false;
		return;
	}
	const int nextIdx = (static_cast<int>(flapMode_) + 1) % 4;
	SetFlapMode(static_cast<FlapMode>(nextIdx));
}

float Airframe::GetFlapTargetPosition() const {
	if (flapDamaged_) {
		return 0.0f;
	}
	switch (flapMode_) {
	case FlapMode::Combat:  return 0.35f;
	case FlapMode::Takeoff: return 0.65f;
	case FlapMode::Landing: return 1.00f;
	case FlapMode::Raised:
	default:                return 0.00f;
	}
}

float Airframe::GetFlapSpeedLimit() const {
	switch (flapMode_) {
	case FlapMode::Combat:  return flapMaxSpeed_ * 1.45f;
	case FlapMode::Takeoff: return flapMaxSpeed_ * 1.15f;
	case FlapMode::Landing:
	case FlapMode::Raised:
	default:                return flapMaxSpeed_;
	}
}

bool Airframe::IsFlapOverspeed(float speed) const {
	if (flapDamaged_) {
		return false;
	}
	if (flapMode_ == FlapMode::Raised && flapPosition_ <= 0.05f) {
		return false;
	}
	return speed > GetFlapSpeedLimit();
}

void Airframe::UpdateFlap(float deltaTime, float speed) {
	if (flapDamaged_) {
		flapPosition_ = 0.0f;
		flapMode_ = FlapMode::Raised;
		flapDesired_ = false;
		return;
	}

	if (IsFlapOverspeed(speed)) {
		flapOverspeedTimer_ += deltaTime;
		if (flapOverspeedTimer_ >= 2.5f) {
			flapDamaged_ = true;
			flapPosition_ = 0.0f;
			flapMode_ = FlapMode::Raised;
			flapDesired_ = false;
			return;
		}
	} else {
		flapOverspeedTimer_ = (std::max)(0.0f, flapOverspeedTimer_ - deltaTime * 2.0f);
	}

	const float target = GetFlapTargetPosition();
	const float step = flapDeploySpeed_ * deltaTime;
	if (flapPosition_ < target) {
		flapPosition_ = (std::min)(flapPosition_ + step, target);
	} else if (flapPosition_ > target) {
		flapPosition_ = (std::max)(flapPosition_ - step, target);
	}
}


// ===========================================================
// エアブレーキの更新
// ===========================================================
void Airframe::UpdateAirBrake(float deltaTime) {
	if (airBrakeDesired_) {
		airBrakePosition_ += airBrakeDeploySpeed_ * deltaTime;
		if (airBrakePosition_ > 1.0f) { airBrakePosition_ = 1.0f; }
	} else {
		airBrakePosition_ -= airBrakeDeploySpeed_ * deltaTime;
		if (airBrakePosition_ < 0.0f) { airBrakePosition_ = 0.0f; }
	}
}


// ===========================================================
// ランディングギアの更新
// ===========================================================
void Airframe::SetGearDesired(bool desired) {
	if (gearDamaged_) {
		gearDesired_ = false;
		return;
	}
	gearDesired_ = desired;
}

void Airframe::ToggleGear() {
	SetGearDesired(!gearDesired_);
}

bool Airframe::IsGearOverspeed(float speed) const {
	if (gearDamaged_) {
		return false;
	}
	if (!gearDesired_ && gearPosition_ <= 0.05f) {
		return false;
	}
	return speed > gearMaxSpeed_;
}

void Airframe::UpdateGear(float deltaTime, float speed) {
	if (gearDamaged_) {
		gearPosition_ = 0.0f;
		gearDesired_ = false;
		return;
	}

	if (IsGearOverspeed(speed)) {
		gearOverspeedTimer_ += deltaTime;
		if (gearOverspeedTimer_ >= 2.5f) {
			gearDamaged_ = true;
			gearPosition_ = 0.0f;
			gearDesired_ = false;
			return;
		}
	} else {
		gearOverspeedTimer_ = (std::max)(0.0f, gearOverspeedTimer_ - deltaTime * 2.0f);
	}

	const float step = gearDeploySpeed_ * deltaTime;
	if (gearDesired_) {
		gearPosition_ = (std::min)(gearPosition_ + step, 1.0f);
	} else {
		gearPosition_ = (std::max)(gearPosition_ - step, 0.0f);
	}
}


// ===========================================================
// 部位ダメージの適用
// ===========================================================
void Airframe::ApplyZoneDamage(DamageZone zone, float amount) {
	int idx = static_cast<int>(zone);
	if (idx < 0 || idx >= static_cast<int>(DamageZone::Count)) { return; }

	damageState_[idx] += amount;
	if (damageState_[idx] > 1.0f) { damageState_[idx] = 1.0f; }

	// DamageModel にもブリッジ適用
	switch (zone) {
	case DamageZone::Engine:
		damageModel_.ProcessHit(DamagePart::Engine1, amount * 20.0f);
		break;
	case DamageZone::LeftWing:
		damageModel_.ProcessHit(DamagePart::Wing1_L, amount * 15.0f);
		break;
	case DamageZone::RightWing:
		damageModel_.ProcessHit(DamagePart::Wing1_R, amount * 15.0f);
		break;
	case DamageZone::Tail:
		damageModel_.ProcessHit(DamagePart::Tail, amount * 20.0f);
		break;
	case DamageZone::FuelTank:
		damageModel_.ProcessHit(DamagePart::Tank1, amount * 15.0f);
		break;
	default:
		break;
	}
}

float Airframe::GetDamageState(DamageZone zone) const {
	switch (zone) {
	case DamageZone::Engine:
		return 1.0f - damageModel_.GetEnginePowerFactor();
	case DamageZone::LeftWing:
		return 1.0f - damageModel_.GetLeftWingLiftFactor();
	case DamageZone::RightWing:
		return 1.0f - damageModel_.GetRightWingLiftFactor();
	case DamageZone::Tail:
		return 1.0f - damageModel_.GetPitchControlFactor();
	case DamageZone::FuelTank:
		return damageModel_.IsPartLeaking(DamagePart::Tank1) || damageModel_.IsPartLeaking(DamagePart::Tank2) ? 1.0f : 0.0f;
	default:
		return damageState_[static_cast<int>(zone)];
	}
}


// ===========================================================
// ダメージ補正値
// ===========================================================
float Airframe::GetEffectiveLiftCoefficient() const {
	float avgWingLift = (damageModel_.GetLeftWingLiftFactor() + damageModel_.GetRightWingLiftFactor()) * 0.5f;
	return liftCoefficient_ * avgWingLift;
}

float Airframe::GetEffectiveBaseDrag() const {
	return baseDrag_ * (1.0f + damageModel_.GetDragIncreaseFactor());
}

float Airframe::GetControlDamageFactor() const {
	return damageModel_.GetPitchControlFactor() * damageModel_.GetRollControlFactor();
}

float Airframe::GetFuelLeakRate() const {
	return damageModel_.GetTotalFuelLeakRate();
}

