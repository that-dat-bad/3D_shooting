#include "MouseAimController.h"
#include <cmath>
#include <algorithm>

namespace {
	constexpr float kPi = 3.14159265358979f;
	constexpr float kTwoPi = 6.283185307179586f;
	constexpr float kGravity = 9.81f;

	// War Thunder準拠: 天頂・天底のジンバル反転を防止する最大仰角
	constexpr float kMaxSinElevation = 0.9996f;

	// デッドゾーン
	constexpr float kDeadZone = 0.003f;

	// マウス移動量から角度変換のスケール
	constexpr float kAngleScale = 0.02f;

	// FlightModel と一致する基本最大角速度
	constexpr float kModelPitchRate = 1.8f;
	constexpr float kModelRollRate = 4.2f;
	constexpr float kModelYawRate = 0.9f;

	inline float SmoothStep(float edge0, float edge1, float x) {
		const float denom = edge1 - edge0;
		if (std::fabs(denom) < 0.00001f) {
			return (x >= edge1) ? 1.0f : 0.0f;
		}
		const float t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	// 角度を -pi から pi に正規化
	inline float WrapAngle(float a) {
		while (a > kPi) a -= kTwoPi;
		while (a < -kPi) a += kTwoPi;
		return a;
	}

	// 軸・角度回転
	inline MyMath::Vector3 RotateVectorAxisAngle(const MyMath::Vector3& v, const MyMath::Vector3& axis, float angle) {
		float cosA = std::cos(angle);
		float sinA = std::sin(angle);
		float dot = v.x * axis.x + v.y * axis.y + v.z * axis.z;
		MyMath::Vector3 cross = {
			axis.y * v.z - axis.z * v.y,
			axis.z * v.x - axis.x * v.z,
			axis.x * v.y - axis.y * v.x
		};
		return {
			v.x * cosA + cross.x * sinA + axis.x * dot * (1.0f - cosA),
			v.y * cosA + cross.y * sinA + axis.y * dot * (1.0f - cosA),
			v.z * cosA + cross.z * sinA + axis.z * dot * (1.0f - cosA)
		};
	}

	inline MyMath::Vector3 SafeNormalize(const MyMath::Vector3& v, const MyMath::Vector3& fallback = { 0.0f, 0.0f, 1.0f }) {
		float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
		if (lenSq > 0.000001f) {
			float invLen = 1.0f / std::sqrt(lenSq);
			return { v.x * invLen, v.y * invLen, v.z * invLen };
		}
		return fallback;
	}
}


// ===========================================================
// 初期化
// ===========================================================
void MouseAimController::Initialize()
{
	targetYaw_ = 0.0f;
	targetPitch_ = 0.0f;
	targetDirection_ = { 0.0f, 0.0f, 1.0f };
	transportedHorizonUp_ = { 0.0f, 1.0f, 0.0f };

	// PIDゲインの設定
	pitchPID_.SetGains(4.0f, 0.2f, 1.2f, 0.5f);
	// ロール: Bank-and-Pull のための超高速ロール応答
	rollPID_.SetGains(3.5f, 0.1f, 0.8f, 0.3f);
	// ヨー: 微小ズレの精密補正
	yawPID_.SetGains(3.0f, 0.2f, 0.6f, 0.3f);
	// 水平復帰ロール
	bankPID_.SetGains(2.5f, 0.1f, 0.5f, 0.3f);

	algorithmMode_ = AlgorithmMode::CascadePD;
	cascadeRollKp_ = 4.50f;
	cascadeRollKd_ = 0.22f;
	cascadePitchKp_ = 2.40f;
	cascadePitchKi_ = 0.60f;
	cascadePitchKd_ = 0.35f;
	cascadeYawKp_ = 3.40f;
	cascadeYawKi_ = 0.00f;
	cascadeYawKd_ = 0.35f;
	cascadePitchIntegral_ = 0.0f;
	cascadeYawIntegral_ = 0.0f;
	inSplitS_ = false;
	predictionSteps_ = 6;
	predictionStepDt_ = 0.012f;
	lastAngleErrorDeg_ = 0.0f;
	errorHistory_.fill(0.0f);
	historyIndex_ = 0;
}


// ===========================================================
// マウス相対移動量でカメラ視点基準の目標方向を回転
// ===========================================================
void MouseAimController::UpdateTargetDirection(long deltaX, long deltaY, const MyMath::Vector3& camRight, const MyMath::Vector3& camUp)
{
	(void)camUp;
	if (!enabled_) { return; }
	if (deltaX == 0 && deltaY == 0) { return; }

	float yawDelta = static_cast<float>(deltaX) * sensitivity_ * kAngleScale;
	float pitchDelta = static_cast<float>(deltaY) * sensitivity_ * kAngleScale;

	// 1フレーム内の極端なOSスパイク入力に対する安全ガード
	constexpr float kMaxStepAngle = 0.85f;
	float stepAngle = std::sqrt(yawDelta * yawDelta + pitchDelta * pitchDelta);
	if (stepAngle > kMaxStepAngle) {
		float scale = kMaxStepAngle / stepAngle;
		yawDelta *= scale;
		pitchDelta *= scale;
	}

	// 1. ピッチ回転
	MyMath::Vector3 rAxis = SafeNormalize(camRight, { 1.0f, 0.0f, 0.0f });
	MyMath::Vector3 dirAfterPitch = RotateVectorAxisAngle(targetDirection_, rAxis, pitchDelta);

	// 2. ヨー回転
	const MyMath::Vector3 worldUp = { 0.0f, 1.0f, 0.0f };
	MyMath::Vector3 dirAfterYaw = RotateVectorAxisAngle(dirAfterPitch, worldUp, yawDelta);

	// 3. ジンバルロックガード
	if (dirAfterYaw.y > kMaxSinElevation) {
		dirAfterYaw.y = kMaxSinElevation;
	} else if (dirAfterYaw.y < -kMaxSinElevation) {
		dirAfterYaw.y = -kMaxSinElevation;
	}

	targetDirection_ = SafeNormalize(dirAfterYaw, targetDirection_);
}


// ===========================================================
// 目標方向を指定の前方ベクトルにリセット
// ===========================================================
void MouseAimController::ResetToDirection(const MyMath::Vector3& forward)
{
	targetDirection_ = SafeNormalize(forward, { 0.0f, 0.0f, 1.0f });

	const MyMath::Vector3 worldUp = { 0.0f, 1.0f, 0.0f };
	const float wDotF = MyMath::Dot(worldUp, targetDirection_);
	const MyMath::Vector3 projWorldUp = {
		worldUp.x - wDotF * targetDirection_.x,
		worldUp.y - wDotF * targetDirection_.y,
		worldUp.z - wDotF * targetDirection_.z
	};
	transportedHorizonUp_ = SafeNormalize(projWorldUp, transportedHorizonUp_);

	pitchPID_.Reset();
	rollPID_.Reset();
	yawPID_.Reset();
	bankPID_.Reset();
	cascadePitchIntegral_ = 0.0f;
	cascadeYawIntegral_ = 0.0f;
	inSplitS_ = false;
}


// ===========================================================
// PID状態を保持したまま目標方向のみを更新
// ===========================================================
void MouseAimController::SetTargetDirection(const MyMath::Vector3& dir)
{
	targetDirection_ = SafeNormalize(dir, targetDirection_);
}


// ===========================================================
// War Thunder準拠 Virtual Instructor 操舵入力生成
// ===========================================================
void MouseAimController::CalculateSteeringInput(
	const MyMath::Quaternion& orientation,
	float deltaTime,
	float& outPitch, float& outRoll, float& outYaw,
	const MyMath::Vector3& localAngularVelocity
)
{
	AircraftControlState state{};
	state.localAngularVelocity = localAngularVelocity;
	CalculateSteeringInput(orientation, deltaTime, outPitch, outRoll, outYaw, state);
}

void MouseAimController::CalculateSteeringInput(
	const MyMath::Quaternion& orientation,
	float deltaTime,
	float& outPitch, float& outRoll, float& outYaw,
	const AircraftControlState& state
)
{
	if (!enabled_ || deltaTime < 0.0001f) {
		outPitch = 0.0f;
		outRoll = 0.0f;
		outYaw = 0.0f;
		return;
	}

	const MyMath::Vector3& localAngularVelocity = state.localAngularVelocity;

	// 機体の現在方向ベクトルを取得
	const MyMath::Vector3 forward = GetForwardFromOrientation(orientation);
	const MyMath::Vector3 up = GetUpFromOrientation(orientation);
	const MyMath::Vector3 right = GetRightFromOrientation(orientation);

	// 目標方向との総角度誤差をテレメトリに記録
	const float localYaw = MyMath::Dot(targetDirection_, right);
	const float localPitch = MyMath::Dot(targetDirection_, up);
	const float forwardDot = MyMath::Dot(targetDirection_, forward);
	const float transverseDist = std::sqrt(localYaw * localYaw + localPitch * localPitch);
	const float angleError = std::atan2(transverseDist, forwardDot);
	RecordErrorTelemetry(angleError);

	// 従来 PID モードは比較用に維持
	if (algorithmMode_ == AlgorithmMode::LegacyPID) {
		if (angleError < kDeadZone) {
			outPitch = 0.0f;
			outRoll = 0.0f;
			outYaw = 0.0f;
			pitchPID_.integral *= 0.95f;
			yawPID_.integral *= 0.95f;
			rollPID_.integral *= 0.95f;
			bankPID_.integral *= 0.95f;
			return;
		}

		const float phiTurn = std::atan2(localYaw, localPitch);
		const MyMath::Vector3 worldUp = { 0.0f, 1.0f, 0.0f };
		const float fDotUp = MyMath::Dot(worldUp, forward);
		const MyMath::Vector3 projUp = {
			worldUp.x - fDotUp * forward.x,
			worldUp.y - fDotUp * forward.y,
			worldUp.z - fDotUp * forward.z
		};
		const MyMath::Vector3 horizonUp = SafeNormalize(projUp, up);
		const MyMath::Vector3 upCross = {
			up.y * horizonUp.z - up.z * horizonUp.y,
			up.z * horizonUp.x - up.x * horizonUp.z,
			up.x * horizonUp.y - up.y * horizonUp.x
		};
		const float phiLevel = std::atan2(MyMath::Dot(upCross, forward), MyMath::Dot(up, horizonUp));
		const float wTurn = SmoothStep(0.040f, 0.200f, angleError);
		const float deltaPhi = WrapAngle((-phiTurn) - phiLevel);
		const float phiDesired = WrapAngle(phiLevel + wTurn * deltaPhi);

		const float rollOut = rollPID_.Update(phiDesired, deltaTime);
		const float rollMultiplier = 1.0f + wTurn * 1.5f;
		outRoll = std::clamp(rollOut * rollMultiplier, -1.0f, 1.0f);

		const float rollAlignment = std::clamp(std::cos(phiTurn), 0.0f, 1.0f);
		const float turnPitchDemand = -std::clamp(angleError * 3.5f, 0.0f, 1.0f) * rollAlignment;
		const float finePitchDemand = -pitchPID_.Update(localPitch, deltaTime);
		const float combinedPitch = (1.0f - wTurn) * finePitchDemand + wTurn * turnPitchDemand;
		outPitch = std::clamp(combinedPitch, -1.0f, 1.0f);

		const float fineYaw = yawPID_.Update(localYaw, deltaTime);
		const float turnYaw = std::clamp(localYaw * 0.15f, -0.15f, 0.15f);
		const float combinedYaw = (1.0f - wTurn) * fineYaw + wTurn * turnYaw;
		outYaw = std::clamp(combinedYaw, -1.0f, 1.0f);
		return;
	}

	// 短ホライズン予測モード時は先読み姿勢上で制御則を評価
	MyMath::Quaternion evalOrient = orientation;
	if (algorithmMode_ == AlgorithmMode::AnalyticalPredictor) {
		MyMath::Vector3 predOmega = localAngularVelocity;
		const int steps = (std::max)(1, predictionSteps_);
		const float stepDt = std::clamp(predictionStepDt_, 0.002f, 0.040f);
		const float decay = std::exp(-5.0f * stepDt);
		for (int i = 0; i < steps; ++i) {
			evalOrient = IntegrateOrientationStep(evalOrient, predOmega, stepDt);
			predOmega.x *= decay;
			predOmega.y *= decay;
			predOmega.z *= decay;
		}
	}

	const MyMath::Vector3 evalForward = GetForwardFromOrientation(evalOrient);
	const MyMath::Vector3 evalUp = GetUpFromOrientation(evalOrient);
	const MyMath::Vector3 evalRight = GetRightFromOrientation(evalOrient);

	// =========================================================================
	// 1. 並行輸送水平基準ベクトルの更新と現在右バンク角 beta の算出
	// =========================================================================
	const MyMath::Vector3 worldUp = { 0.0f, 1.0f, 0.0f };
	const float tDotF = MyMath::Dot(transportedHorizonUp_, evalForward);
	const MyMath::Vector3 transportedProj = {
		transportedHorizonUp_.x - tDotF * evalForward.x,
		transportedHorizonUp_.y - tDotF * evalForward.y,
		transportedHorizonUp_.z - tDotF * evalForward.z
	};
	MyMath::Vector3 horizonUp = SafeNormalize(transportedProj, evalUp);

	const float horizonWeight = 1.0f - SmoothStep(0.78f, 0.96f, std::fabs(evalForward.y));
	if (horizonWeight > 0.0001f) {
		const float wDotF = MyMath::Dot(worldUp, evalForward);
		const MyMath::Vector3 worldProj = {
			worldUp.x - wDotF * evalForward.x,
			worldUp.y - wDotF * evalForward.y,
			worldUp.z - wDotF * evalForward.z
		};
		const MyMath::Vector3 worldHorizonUp = SafeNormalize(worldProj, horizonUp);
		const float alignDot = MyMath::Dot(horizonUp, worldHorizonUp);
		const float bias = (alignDot < -0.95f) ? (0.05f * horizonWeight) : 0.0f;
		horizonUp = SafeNormalize({
			horizonUp.x * (1.0f - horizonWeight) + worldHorizonUp.x * horizonWeight + evalRight.x * bias,
			horizonUp.y * (1.0f - horizonWeight) + worldHorizonUp.y * horizonWeight + evalRight.y * bias,
			horizonUp.z * (1.0f - horizonWeight) + worldHorizonUp.z * horizonWeight + evalRight.z * bias
		}, worldHorizonUp);
		const float hDotF = MyMath::Dot(horizonUp, evalForward);
		horizonUp = SafeNormalize({
			horizonUp.x - hDotF * evalForward.x,
			horizonUp.y - hDotF * evalForward.y,
			horizonUp.z - hDotF * evalForward.z
		}, worldHorizonUp);
	}
	transportedHorizonUp_ = horizonUp;

	const MyMath::Vector3 horizonRight = SafeNormalize({
		horizonUp.y * evalForward.z - horizonUp.z * evalForward.y,
		horizonUp.z * evalForward.x - horizonUp.x * evalForward.z,
		horizonUp.x * evalForward.y - horizonUp.y * evalForward.x
	}, evalRight);

	// 右バンク角 beta: 右翼下げで正、outRoll 負が右ロール
	const MyMath::Vector3 upCross = {
		evalUp.y * horizonUp.z - evalUp.z * horizonUp.y,
		evalUp.z * horizonUp.x - evalUp.x * horizonUp.z,
		evalUp.x * horizonUp.y - evalUp.y * horizonUp.x
	};
	const float sinBeta = MyMath::Dot(upCross, evalForward);
	const float cosBeta = MyMath::Dot(evalUp, horizonUp);
	const float beta = std::atan2(sinBeta, cosBeta);

	// =========================================================================
	// 2. 全天球方位角誤差・ワールド仰角差と天頂接平面誤差の連続ブレンド
	// =========================================================================
	const float tRight = MyMath::Dot(targetDirection_, horizonRight);
	const float tUp = MyMath::Dot(targetDirection_, horizonUp);
	const float tFwd = MyMath::Dot(targetDirection_, evalForward);
	const float tangentYaw = std::atan2(tRight, (std::max)(0.1f, tFwd));
	const float tangentPitch = std::atan2(tUp, (std::max)(0.1f, tFwd));

	const float thetaAc = std::asin(std::clamp(evalForward.y, -1.0f, 1.0f));
	const float thetaTarget = std::asin(std::clamp(targetDirection_.y, -1.0f, 1.0f));
	const float spherePitch = thetaTarget - thetaAc;

	const float fHorizSq = evalForward.x * evalForward.x + evalForward.z * evalForward.z;
	const float tHorizSq = targetDirection_.x * targetDirection_.x + targetDirection_.z * targetDirection_.z;
	float sphereYaw = tangentYaw;
	if (fHorizSq > 0.0001f && tHorizSq > 0.0001f) {
		const float crossY = evalForward.z * targetDirection_.x - evalForward.x * targetDirection_.z;
		const float dotXZ = evalForward.x * targetDirection_.x + evalForward.z * targetDirection_.z;
		sphereYaw = std::atan2(crossY, dotXZ);
	}

	const float targetHorizonWeight = 1.0f - SmoothStep(0.78f, 0.96f, std::fabs(targetDirection_.y));
	const float sphereWeight = horizonWeight * targetHorizonWeight;
	const float deltaPsi = tangentYaw * (1.0f - sphereWeight) + sphereYaw * sphereWeight;
	const float deltaTheta = tangentPitch * (1.0f - sphereWeight) + spherePitch * sphereWeight;

	// =========================================================================
	// 3. 現在角速度の符号統一と目標世界角速度の算出
	// =========================================================================
	// 機首上げ角速度 omegaUp は -omega.x、右振り角速度 omegaRight は +omega.y
	const float omegaUp = -localAngularVelocity.x;
	const float omegaRight = localAngularVelocity.y;
	const float omegaRollRight = -localAngularVelocity.z;
	const float curYawRate = omegaUp * sinBeta + omegaRight * cosBeta;

	const float eff = std::clamp(state.controlEfficiency, 0.15f, 1.5f);
	const float maxPitchRate = kModelPitchRate * eff;
	const float maxRollRate = kModelRollRate * eff;
	const float maxYawRate = kModelYawRate * eff;
	const float vSafe = (std::max)(40.0f, state.speed);
	const float vEff = std::clamp(state.speed, 45.0f, 260.0f);

	// ワールド仰角の微小リーキー積分器: 符号反転時は高速減衰
	const float thetaIntInput = std::clamp(deltaTheta, -0.30f, 0.30f);
	const bool signFlipped = (cascadePitchIntegral_ * thetaIntInput) < 0.0f;
	const float leakRate = signFlipped ? 8.0f : 1.2f;
	cascadePitchIntegral_ *= std::exp(-leakRate * deltaTime);
	if (std::fabs(deltaTheta) < 0.40f && horizonWeight > 0.3f && cosBeta > 0.85f && std::fabs(deltaPsi) < 0.12f) {
		cascadePitchIntegral_ = std::clamp(
			cascadePitchIntegral_ + thetaIntInput * deltaTime,
			-0.25f, 0.25f
		);
	}
	cascadeYawIntegral_ = 0.0f;

	// 正負G制限を考慮した目標世界ピッチ角速度
	const float posGLim = (std::max)(2.0f, state.positiveGLimit);
	const float negGLim = (std::max)(1.0f, std::fabs(state.negativeGLimit));
	const float rawMaxPosTheta = (posGLim * 0.90f * kGravity) / vSafe + 0.45f;
	const float maxPosThetaRate = (std::min)(maxPitchRate, (std::max)(0.55f, rawMaxPosTheta));
	const float maxNegLimit = maxPitchRate * 0.75f;
	const float rawMaxNegTheta = (negGLim * 0.85f * kGravity) / vSafe + 0.35f;
	float maxNegThetaRate = (std::min)(maxNegLimit, (std::max)(0.45f, rawMaxNegTheta));
	const float absDeltaPsi = std::fabs(deltaPsi);
	const float downDominance = (!inSplitS_)
		? SmoothStep(0.01f, 0.08f, -deltaTheta - absDeltaPsi * 0.45f)
		: 0.0f;
	const float inTurnZone = SmoothStep(0.06f, 0.16f, absDeltaPsi) * (1.0f - downDominance);
	if (inSplitS_ && cosBeta < -0.3f) {
		maxNegThetaRate = maxPosThetaRate;
	}
	float thetaRateDes = deltaTheta * cascadePitchKp_ + cascadePitchIntegral_ * cascadePitchKi_;
	thetaRateDes = std::clamp(thetaRateDes, -maxNegThetaRate, maxPosThetaRate);

	// 目標水平旋回角速度
	const float maxTurnLimit = maxPitchRate * 0.90f;
	const float rawMaxTurn = ((std::max)(1.5f, state.availablePositiveG) * kGravity) / vSafe + 0.45f;
	const float maxTurnRate = (std::min)(maxTurnLimit, (std::max)(0.55f, rawMaxTurn));
	const float uprightPushFactor = (!inSplitS_)
		? SmoothStep(0.04f, 0.18f, -deltaTheta) * (1.0f - inTurnZone)
		: 0.0f;
	const float pushTurnScale = 1.0f - 0.85f * uprightPushFactor;
	const float psiRateDes = std::clamp(deltaPsi * cascadeYawKp_, -maxTurnRate, maxTurnRate) * pushTurnScale;

	// =========================================================================
	// 4. 2領域協調バンク目標とロールアウト予見
	// =========================================================================
	const float maxLevelBank = std::acos(
		std::clamp(0.95f / (std::max)(1.10f, state.availablePositiveG), 0.11f, 0.82f)
	);
	const float deltaPsiLead = deltaPsi - curYawRate * 0.14f;
	const float turnBlend = SmoothStep(0.030f, 0.095f, std::fabs(deltaPsiLead));

	const float fineBank = std::clamp(deltaPsiLead * 2.4f, -0.24f, 0.24f);
	const float psiRateForBank = std::clamp(deltaPsiLead * 3.8f, -maxTurnRate, maxTurnRate);
	const float levelUpAccel = (std::max)(
		0.50f * kGravity,
		kGravity * std::cos(thetaAc) + vEff * (std::max)(0.0f, thetaRateDes)
	);
	const float latAccel = vEff * psiRateForBank;
	const float turnUpAccel = kGravity * std::cos(thetaAc) + vEff * thetaRateDes;
	const float minTurnUpAccel = -0.25f * std::fabs(latAccel);
	const float clampedTurnUpAccel = (std::max)(minTurnUpAccel, turnUpAccel);
	const float turnSliceWeight = (!inSplitS_ && state.speed > 95.0f) ? inTurnZone : 0.0f;
	const float desiredUpAccel = levelUpAccel * (1.0f - turnSliceWeight) + clampedTurnUpAccel * turnSliceWeight;
	const float turnBank = std::atan2(latAccel, desiredUpAccel);

	float betaDes = (fineBank * (1.0f - turnBlend) + turnBank * turnBlend) * pushTurnScale;
	const float downBankExtra = turnSliceWeight * SmoothStep(0.01f, 0.25f, -deltaTheta);
	const float baseMaxBank = maxLevelBank + (1.82f - maxLevelBank) * downBankExtra;
	const float effectiveMaxBank = baseMaxBank * (1.0f - 0.85f * uprightPushFactor);
	betaDes = std::clamp(betaDes, -effectiveMaxBank, effectiveMaxBank);

	// Split-S ヒステリシス管理: 急降下開始で背面ロールに入り、目標へ十分近づくまで背面を維持
	if (deltaTheta < -1.35f && horizonWeight > 0.2f) {
		inSplitS_ = true;
	} else if (deltaTheta > -0.45f || horizonWeight <= 0.1f) {
		inSplitS_ = false;
	}
	if (inSplitS_) {
		float invTarget = (beta >= 0.0f) ? kPi : -kPi;
		if (std::fabs(deltaPsi) > 0.12f) {
			invTarget = (deltaPsi >= 0.0f) ? kPi : -kPi;
		}
		betaDes = invTarget;
		if (cosBeta > -0.4f) {
			thetaRateDes *= std::clamp(-cosBeta * 1.5f, 0.10f, 1.0f);
		}
	}

	// =========================================================================
	// 5. バンクアンドプル主体の機体軸投影と協調専用ラダー指令
	// =========================================================================
	const float bankError = WrapAngle(betaDes - beta);
	const float desiredYawSign = (deltaPsi >= 0.0f) ? 1.0f : -1.0f;
	const float bankDirAlign = sinBeta * desiredYawSign;
	const float rollAlignGate = SmoothStep(0.45f, 0.88f, std::cos(bankError));
	const float yawBankSignGate = SmoothStep(0.0f, 0.22f, bankDirAlign);
	const float turnPitchGate = rollAlignGate * yawBankSignGate;
	float omegaUpCmd = thetaRateDes * cosBeta + psiRateDes * sinBeta * turnPitchGate;

	// AoA リミッター接近時・G上限接近時の達成可能ピッチ角速度を算出
	float allowedPosPitchRate = maxPitchRate;
	float allowedNegPitchRate = maxPitchRate;
	if (state.aoaLimiterEnabled && state.speed > 25.0f) {
		const float maxAoA = (std::max)(0.12f, state.maxAllowedAoA);
		const float softAoA = maxAoA * 0.82f;
		const float span = (std::max)(0.02f, maxAoA - softAoA);
		if (state.aoa > softAoA) {
			const float t = std::clamp((state.aoa - softAoA) / span, 0.0f, 1.0f);
			allowedPosPitchRate *= (1.0f - 0.65f * t);
		} else if (state.aoa < -softAoA) {
			const float t = std::clamp((-state.aoa - softAoA) / span, 0.0f, 1.0f);
			allowedNegPitchRate *= (1.0f - 0.65f * t);
		}
	}

	const float posGSoft = posGLim * 0.78f;
	const float posGHard = posGLim * 0.96f;
	if (state.currentG > posGSoft) {
		const float t = std::clamp((state.currentG - posGSoft) / (std::max)(0.2f, posGHard - posGSoft), 0.0f, 1.0f);
		allowedPosPitchRate *= (1.0f - t);
	}
	const float negGSoft = -negGLim * 0.75f;
	const float negGHard = -negGLim * 0.95f;
	if (state.currentG < negGSoft) {
		const float t = std::clamp((negGSoft - state.currentG) / (std::max)(0.2f, negGSoft - negGHard), 0.0f, 1.0f);
		allowedNegPitchRate *= (1.0f - t);
	}

	omegaUpCmd = std::clamp(omegaUpCmd, -allowedNegPitchRate, allowedPosPitchRate);

	// 旋回自体はロールとピッチで実行し、ラダーは協調旋回と微小角精密照準のみ担当
	const float gravityCoordYawRate = (kGravity * std::cos(thetaAc) * sinBeta) / vSafe;
	const float rollCoordYawRate = std::clamp(
		omegaRollRight * std::sin(std::clamp(state.aoa, -0.45f, 0.45f)),
		-0.65f,
		0.65f
	);
	const float fineAimYawGate =
		(1.0f - SmoothStep(0.070f, 0.130f, absDeltaPsi)) *
		(1.0f - SmoothStep(0.35f, 0.65f, std::fabs(beta))) *
		(1.0f - SmoothStep(0.035f, 0.075f, std::fabs(state.sideslip)));
	const float fineTrimYawRate = std::clamp(deltaPsi * 3.2f, -0.18f, 0.18f) * fineAimYawGate;
	const float omegaRightCmd = std::clamp(
		gravityCoordYawRate + rollCoordYawRate + fineTrimYawRate,
		-maxYawRate * 0.78f,
		maxYawRate * 0.78f
	);

	// =========================================================================
	// 6. 逆モデルフィードフォワード + 角速度ダンピング + 横滑りダンパ
	// =========================================================================
	const float omegaRollRightCmd = std::clamp(bankError * cascadeRollKp_, -maxRollRate, maxRollRate);
	const float rollFF = -omegaRollRightCmd / (kModelRollRate * eff);
	const float rollRateTrack = -(omegaRollRightCmd - omegaRollRight) * cascadeRollKd_;
	outRoll = std::clamp(rollFF + rollRateTrack, -1.0f, 1.0f);

	const float pitchFF = -omegaUpCmd / (kModelPitchRate * eff);
	const float pitchRateTrack = -(omegaUpCmd - omegaUp) * cascadePitchKd_;
	outPitch = std::clamp(pitchFF + pitchRateTrack, -1.0f, 1.0f);

	const float yawFF = omegaRightCmd / (kModelYawRate * eff);
	const float yawRateTrack = (omegaRightCmd - omegaRight) * cascadeYawKd_;
	const float slipDeadband = 0.030f * fineAimYawGate;
	float effectiveSlip = 0.0f;
	if (state.sideslip > slipDeadband) {
		effectiveSlip = state.sideslip - slipDeadband;
	} else if (state.sideslip < -slipDeadband) {
		effectiveSlip = state.sideslip + slipDeadband;
	}
	const float sideslipDamper = std::clamp(effectiveSlip * 2.8f, -0.55f, 0.55f);
	outYaw = std::clamp(yawFF + yawRateTrack + sideslipDamper, -1.0f, 1.0f);
}

void MouseAimController::RecordErrorTelemetry(float angleErrorRad)
{
	const float deg = angleErrorRad * (180.0f / kPi);
	lastAngleErrorDeg_ = deg;
	errorHistory_[historyIndex_] = deg;
	historyIndex_ = (historyIndex_ + 1) % static_cast<int>(errorHistory_.size());
}

MyMath::Quaternion MouseAimController::IntegrateOrientationStep(
	const MyMath::Quaternion& orientation,
	const MyMath::Vector3& localAngularVelocity,
	float dtStep
) const
{
	const MyMath::Vector3 right = GetRightFromOrientation(orientation);
	const MyMath::Vector3 up = GetUpFromOrientation(orientation);
	const MyMath::Vector3 forward = GetForwardFromOrientation(orientation);

	auto makeRotation = [](const MyMath::Vector3& axis, float angle) -> MyMath::Quaternion {
		const float halfAngle = angle * 0.5f;
		const float s = std::sin(halfAngle);
		const float c = std::cos(halfAngle);
		return { axis.x * s, axis.y * s, axis.z * s, c };
	};
	auto qMul = [](const MyMath::Quaternion& a, const MyMath::Quaternion& b) -> MyMath::Quaternion {
		return {
			a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
			a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
			a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
			a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
		};
	};

	const MyMath::Quaternion qPitch = makeRotation(right, localAngularVelocity.x * dtStep);
	const MyMath::Quaternion qYaw = makeRotation(up, localAngularVelocity.y * dtStep);
	const MyMath::Quaternion qRoll = makeRotation(forward, localAngularVelocity.z * dtStep);
	MyMath::Quaternion q = qMul(qRoll, qMul(qYaw, qPitch));
	q = qMul(q, orientation);

	const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
	if (len > 0.0001f) {
		const float inv = 1.0f / len;
		q.x *= inv;
		q.y *= inv;
		q.z *= inv;
		q.w *= inv;
	}
	return q;
}


// ===========================================================
// ヘルパー: クォータニオンから方向ベクトルを取得
// ===========================================================
MyMath::Vector3 MouseAimController::GetForwardFromOrientation(const MyMath::Quaternion& q) const
{
	float x = q.x, y = q.y, z = q.z, w = q.w;
	return {
		2.0f * (x * z + w * y),
		2.0f * (y * z - w * x),
		1.0f - 2.0f * (x * x + y * y)
	};
}

MyMath::Vector3 MouseAimController::GetUpFromOrientation(const MyMath::Quaternion& q) const
{
	float x = q.x, y = q.y, z = q.z, w = q.w;
	return {
		2.0f * (x * y - w * z),
		1.0f - 2.0f * (x * x + z * z),
		2.0f * (y * z + w * x)
	};
}

MyMath::Vector3 MouseAimController::GetRightFromOrientation(const MyMath::Quaternion& q) const
{
	float x = q.x, y = q.y, z = q.z, w = q.w;
	return {
		1.0f - 2.0f * (y * y + z * z),
		2.0f * (x * y + w * z),
		2.0f * (x * z - w * y)
	};
}
