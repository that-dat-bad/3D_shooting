#include "AirFrame.h"
#include <cstdint>
#include <algorithm>
#include <cmath>
using namespace dawnEngine;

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
	gearMaxTravel_ = data.gearMaxTravel;
	noseGearContactPos_ = data.noseGearContactPos;
	noseWheelRadius_ = data.noseWheelRadius;
	mainGearContactPos_ = data.mainGearContactPos;
	mainWheelRadius_ = data.mainWheelRadius;
	inertiaPitch_ = (std::max)(1000.0f, data.inertiaPitch);
	inertiaRoll_ = (std::max)(1000.0f, data.inertiaRoll);
	inertiaYaw_ = (std::max)(1000.0f, data.inertiaYaw);

	// --- ドラッグシュート ---
	hasDragChute_ = data.hasDragChute;
	dragChuteArea_ = data.dragChuteArea;
	dragChuteCd_ = data.dragChuteCd;
	dragChuteMaxSpeed_ = data.dragChuteMaxSpeed;
	dragChuteAutoCutSpeed_ = data.dragChuteAutoCutSpeed;

	// --- 状態の初期化 ---
	currentInternalFuel_ = maxInternalFuel_; // 初期状態では満タン
	currentHealth_ = maxHealth_;             // 初期状態ではフル耐久

	flapPosition_ = 0.0f;
	flapDesired_ = false;
	flapMode_ = FlapMode::Raised;
	flapOverspeedTimer_ = 0.0f;
	flapDamaged_ = false;
	flapPositionBeforeBreak_ = 0.0f;
	airBrakePosition_ = 0.0f;
	airBrakeDesired_ = false;
	gearPosition_ = 0.0f;
	gearDesired_ = false;
	gearOverspeedTimer_ = 0.0f;
	gearDamaged_ = false;
	gearPositionBeforeBreak_ = 0.0f;
	gearLegBroken_ = { false, false, false };
	dragChuteState_ = DragChuteState::Stowed;
	dragChuteDeployRatio_ = 0.0f;
	dragChuteLowSpeedTimer_ = 0.0f;

	for (int32_t i = 0; i < static_cast<int32_t>(DamageZone::Count); ++i) {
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
	const int32_t nextIdx = (static_cast<int32_t>(flapMode_) + 1) % 4;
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

void Airframe::BreakFlaps(float visualPosOverride) {
	if (flapDamaged_) {
		return;
	}
	flapPositionBeforeBreak_ = (visualPosOverride >= 0.0f)
		? std::clamp(visualPosOverride, 0.0f, 1.0f)
		: flapPosition_;
	flapDamaged_ = true;
	flapPosition_ = 0.0f;
	flapMode_ = FlapMode::Raised;
	flapDesired_ = false;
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
			BreakFlaps();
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
	if (AreAllGearBroken()) {
		gearDesired_ = false;
		return;
	}
	gearDesired_ = desired;
}

void Airframe::ToggleGear() {
	SetGearDesired(!gearDesired_);
}

bool Airframe::IsGearOverspeed(float speed) const {
	if (AreAllGearBroken()) {
		return false;
	}
	if (!gearDesired_ && gearPosition_ <= 0.05f) {
		return false;
	}
	return speed > gearMaxSpeed_;
}

void Airframe::BreakGearLeg(GearLeg leg, float visualPosOverride) {
	const size_t idx = static_cast<size_t>(leg);
	if (idx >= gearLegBroken_.size() || gearLegBroken_[idx]) {
		return;
	}
	if (!gearDamaged_) {
		gearPositionBeforeBreak_ = (visualPosOverride >= 0.0f)
			? std::clamp(visualPosOverride, 0.0f, 1.0f)
			: gearPosition_;
	}
	gearLegBroken_[idx] = true;
	gearDamaged_ = true;
	if (AreAllGearBroken()) {
		gearPosition_ = 0.0f;
		gearDesired_ = false;
	}
}

void Airframe::BreakGear(float visualPosOverride) {
	if (AreAllGearBroken()) {
		return;
	}
	gearPositionBeforeBreak_ = (visualPosOverride >= 0.0f)
		? std::clamp(visualPosOverride, 0.0f, 1.0f)
		: gearPosition_;
	gearLegBroken_ = { true, true, true };
	gearDamaged_ = true;
	gearPosition_ = 0.0f;
	gearDesired_ = false;
}

void Airframe::UpdateGear(float deltaTime, float speed) {
	if (AreAllGearBroken()) {
		gearPosition_ = 0.0f;
		gearDesired_ = false;
		return;
	}

	if (IsGearOverspeed(speed)) {
		gearOverspeedTimer_ += deltaTime;
		if (gearOverspeedTimer_ >= 2.5f) {
			BreakGear();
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

bool Airframe::CanDeployDragChute(float speed, bool nearOrOnGround) const {
	return hasDragChute_ &&
		dragChuteState_ == DragChuteState::Stowed &&
		nearOrOnGround &&
		speed > 18.0f &&
		speed <= dragChuteMaxSpeed_;
}

void Airframe::ToggleDragChute(float speed, bool nearOrOnGround) {
	if (!hasDragChute_) {
		return;
	}
	if (dragChuteState_ == DragChuteState::Stowed) {
		if (nearOrOnGround && speed > 18.0f) {
			dragChuteState_ = DragChuteState::Deploying;
			dragChuteDeployRatio_ = 0.05f;
			dragChuteLowSpeedTimer_ = 0.0f;
		}
	} else if (dragChuteState_ == DragChuteState::Deploying || dragChuteState_ == DragChuteState::Deployed) {
		JettisonDragChute();
	}
}

void Airframe::JettisonDragChute() {
	if (dragChuteState_ == DragChuteState::Deploying || dragChuteState_ == DragChuteState::Deployed) {
		dragChuteState_ = DragChuteState::Jettisoned;
		dragChuteDeployRatio_ = 0.0f;
		dragChuteLowSpeedTimer_ = 0.0f;
	}
}

void Airframe::UpdateDragChute(float deltaTime, float speed, bool onGroundOrBelly, float currentThrottle) {
	if (dragChuteState_ != DragChuteState::Deploying && dragChuteState_ != DragChuteState::Deployed) {
		dragChuteDeployRatio_ = 0.0f;
		return;
	}
	if (speed > dragChuteMaxSpeed_ || (onGroundOrBelly && currentThrottle > 0.75f)) {
		JettisonDragChute();
		return;
	}
	if (dragChuteState_ == DragChuteState::Deploying) {
		dragChuteDeployRatio_ = (std::min)(1.0f, dragChuteDeployRatio_ + 1.8f * deltaTime);
		if (dragChuteDeployRatio_ >= 1.0f) {
			dragChuteState_ = DragChuteState::Deployed;
		}
	}
	if (onGroundOrBelly && speed < dragChuteAutoCutSpeed_) {
		dragChuteLowSpeedTimer_ += deltaTime;
		if (dragChuteLowSpeedTimer_ >= 0.8f) {
			JettisonDragChute();
		}
	} else {
		dragChuteLowSpeedTimer_ = 0.0f;
	}
}


// ===========================================================
// 部位ダメージの適用
// ===========================================================
void Airframe::ApplyZoneDamage(DamageZone zone, float amount) {
	int32_t idx = static_cast<int32_t>(zone);
	if (idx < 0 || idx >= static_cast<int32_t>(DamageZone::Count)) { return; }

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
		return damageState_[static_cast<int32_t>(zone)];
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

