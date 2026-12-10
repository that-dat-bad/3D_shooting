#include "MouseAimController.h"
#include <cstdint>
#include <cmath>
#include <algorithm>

namespace {
	constexpr float kPi = 3.14159265358979f;
	constexpr float kTwoPi = 6.283185307179586f;
	constexpr float kGravity = 9.81f;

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
	cascadeRollKp_ = 5.80f;
	cascadeRollKd_ = 0.28f;
	cascadePitchKp_ = 5.40f;
	cascadePitchKi_ = 2.80f;
	cascadePitchKd_ = 0.48f;
	cascadeYawKp_ = 5.40f;
	cascadeYawKi_ = 3.20f;
	cascadeYawKd_ = 0.48f;
	cascadePitchIntegral_ = 0.0f;
	cascadeYawIntegral_ = 0.0f;
	bankElevIntegral_ = 0.0f;
	inSplitS_ = false;
	splitSSign_ = 1.0f;
	hasPrevTargetDirection_ = false;
	prevTargetDirection_ = targetDirection_;
	filteredTargetAngVel_ = { 0.0f, 0.0f, 0.0f };
	predictionSteps_ = 6;
	predictionStepDt_ = 0.012f;
	lastAngleErrorDeg_ = 0.0f;
	errorHistory_.fill(0.0f);
	historyIndex_ = 0;
}


// ===========================================================
// マウス相対移動量でカメラ視点基準の目標方向を回転
// ===========================================================
void MouseAimController::UpdateTargetDirection(long deltaX, long deltaY, const MyMath::Vector3& camRight, const MyMath::Vector3& camUp, float fovScale)
{
	if (!enabled_) { return; }

	const float safeFovScale = std::clamp(fovScale, 0.20f, 2.0f);
	float rawYawDelta = static_cast<float>(deltaX) * sensitivity_ * kAngleScale * safeFovScale;
	float rawPitchDelta = static_cast<float>(deltaY) * sensitivity_ * kAngleScale * safeFovScale;

	// 1フレーム内の急激なマウスフリック・OSスパイク入力に対する角度上限ガード
	constexpr float kMaxStepAngle = 0.11f;
	float stepAngle = std::sqrt(rawYawDelta * rawYawDelta + rawPitchDelta * rawPitchDelta);
	if (stepAngle > kMaxStepAngle) {
		float scale = kMaxStepAngle / stepAngle;
		rawYawDelta *= scale;
		rawPitchDelta *= scale;
	}

	// 急激な「ぐわん」とした跳ねを抑える軽量ローパス補間
	constexpr float kInputSmooth = 0.55f;
	smoothedYawDelta_ += (rawYawDelta - smoothedYawDelta_) * kInputSmooth;
	smoothedPitchDelta_ += (rawPitchDelta - smoothedPitchDelta_) * kInputSmooth;
	if (std::fabs(smoothedYawDelta_) < 1e-6f && std::fabs(smoothedPitchDelta_) < 1e-6f) {
		smoothedYawDelta_ = 0.0f;
		smoothedPitchDelta_ = 0.0f;
		return;
	}

	// 1. ピッチ回転
	MyMath::Vector3 rAxis = SafeNormalize(camRight, { 1.0f, 0.0f, 0.0f });
	MyMath::Vector3 dirAfterPitch = RotateVectorAxisAngle(targetDirection_, rAxis, smoothedPitchDelta_);

	// 2. ヨー回転（カメラUp軸基準で高仰角・旋回中も入力方向を一致させる）
	MyMath::Vector3 uAxis = SafeNormalize(camUp, { 0.0f, 1.0f, 0.0f });
	MyMath::Vector3 dirAfterYaw = RotateVectorAxisAngle(dirAfterPitch, uAxis, smoothedYawDelta_);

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
	bankElevIntegral_ = 0.0f;
	inSplitS_ = false;
	splitSSign_ = 1.0f;
	hasPrevTargetDirection_ = true;
	prevTargetDirection_ = targetDirection_;
	filteredTargetAngVel_ = { 0.0f, 0.0f, 0.0f };
	smoothedYawDelta_ = 0.0f;
	smoothedPitchDelta_ = 0.0f;
}


// ===========================================================
// 目標方向を保ったまま制御内部状態のみリセット
// ===========================================================
void MouseAimController::ResetControlState()
{
	cascadePitchIntegral_ = 0.0f;
	cascadeYawIntegral_ = 0.0f;
	bankElevIntegral_ = 0.0f;
	inSplitS_ = false;
	splitSSign_ = 1.0f;
	hasPrevTargetDirection_ = false;
	filteredTargetAngVel_ = { 0.0f, 0.0f, 0.0f };
	smoothedYawDelta_ = 0.0f;
	smoothedPitchDelta_ = 0.0f;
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
		const int32_t steps = (std::max)(1, predictionSteps_);
		const float stepDt = std::clamp(predictionStepDt_, 0.002f, 0.040f);
		const float decay = std::exp(-5.0f * stepDt);
		for (int32_t i = 0; i < steps; ++i) {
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
	// 0. 目標角速度推定（動目標トラッキングFF）
	// =========================================================================
	if (hasPrevTargetDirection_) {
		const MyMath::Vector3 c = MyMath::Cross(prevTargetDirection_, targetDirection_);
		const float s = std::sqrt(c.x * c.x + c.y * c.y + c.z * c.z);
		const float d = std::clamp(MyMath::Dot(prevTargetDirection_, targetDirection_), -1.0f, 1.0f);
		const float ang = std::atan2(s, d);
		MyMath::Vector3 rawW = { 0.0f, 0.0f, 0.0f };
		if (s > 1e-6f && ang < 0.25f) {
			const float rate = (std::min)(ang / deltaTime, 0.85f);
			const float invS = 1.0f / s;
			rawW = { c.x * invS * rate, c.y * invS * rate, c.z * invS * rate };
		}
		const float alpha = 1.0f - std::exp(-12.0f * deltaTime);
		filteredTargetAngVel_.x += (rawW.x - filteredTargetAngVel_.x) * alpha;
		filteredTargetAngVel_.y += (rawW.y - filteredTargetAngVel_.y) * alpha;
		filteredTargetAngVel_.z += (rawW.z - filteredTargetAngVel_.z) * alpha;
	}
	prevTargetDirection_ = targetDirection_;
	hasPrevTargetDirection_ = true;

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

	const float horizonWeight = 1.0f - SmoothStep(0.82f, 0.97f, std::fabs(evalForward.y));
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

	const MyMath::Vector3 horizonRight = SafeNormalize(MyMath::Cross(horizonUp, evalForward), evalRight);

	// 右バンク角 beta: 右翼下げで正、outRoll 負が右ロール
	const float sinBeta = MyMath::Dot(MyMath::Cross(evalUp, horizonUp), evalForward);
	const float cosBeta = MyMath::Dot(evalUp, horizonUp);
	const float beta = std::atan2(sinBeta, cosBeta);

	// =========================================================================
	// 2. 機体ローカル & 水平接平面の厳密な3D角度誤差
	// =========================================================================
	const float lRight = MyMath::Dot(targetDirection_, evalRight);
	const float lUp = MyMath::Dot(targetDirection_, evalUp);
	const float lFwd = MyMath::Dot(targetDirection_, evalForward);
	const float lTrans = std::hypot(lRight, lUp);
	const float totalAngle = std::atan2(lTrans, lFwd);

	const float pitchErr = (lTrans > 1e-6f) ? (totalAngle * (lUp / lTrans)) : 0.0f;
	const float yawErr = (lTrans > 1e-6f) ? (totalAngle * (lRight / lTrans)) : 0.0f;

	const float hRight = MyMath::Dot(targetDirection_, horizonRight);
	const float hUp = MyMath::Dot(targetDirection_, horizonUp);
	const float hTrans = std::hypot(hRight, hUp);
	const float hYawErr = (hTrans > 1e-6f) ? (totalAngle * (hRight / hTrans)) : 0.0f;
	const float hPitchErr = (hTrans > 1e-6f) ? (totalAngle * (hUp / hTrans)) : 0.0f;

	const float thetaAc = std::asin(std::clamp(evalForward.y, -1.0f, 1.0f));
	const float thetaTarget = std::asin(std::clamp(targetDirection_.y, -1.0f, 1.0f));
	const float targetHorizonW = 1.0f - SmoothStep(0.82f, 0.97f, std::fabs(targetDirection_.y));
	const float elevW = horizonWeight * targetHorizonW;
	const float worldPitchErr = (thetaTarget - thetaAc) * elevW + hPitchErr * (1.0f - elevW);

	// =========================================================================
	// 3. 現在角速度・空力パラメータ・動目標トラッキングFF
	// =========================================================================
	// 機首上げ角速度 omegaUp は -omega.x、右振り角速度 omegaRight は +omega.y、右ロール角速度 omegaRollRight は -omega.z
	const float omegaUp = -localAngularVelocity.x;
	const float omegaRight = localAngularVelocity.y;
	const float omegaRollRight = -localAngularVelocity.z;

	const bool onGroundContact = state.isOnGround || state.isBellyOnGround;
	const float wowBlend = onGroundContact
		? std::clamp((std::max)(state.weightOnWheelsRatio, 0.35f), 0.35f, 1.0f)
		: std::clamp(state.weightOnWheelsRatio, 0.0f, 1.0f);

	float groundPitch = 0.0f;
	float groundYaw = 0.0f;
	if (wowBlend > 0.01f) {
		inSplitS_ = false;
		const float decay = std::exp(-10.0f * deltaTime);
		bankElevIntegral_ *= decay;
		cascadePitchIntegral_ *= decay;
		cascadeYawIntegral_ *= decay;

		groundYaw = std::clamp(hYawErr * 2.5f - omegaRight * 0.35f, -1.0f, 1.0f);

		if (state.isBellyOnGround) {
			groundPitch = 0.0f;
		} else {
			// テールストライク安全上限 (~9.2°) 以内で低速〜高速まで目標ピッチへエレベーター入力を許可
			const float rotateBlend = SmoothStep(12.0f, 32.0f, state.speed);
			const float safeTargetPitch = std::clamp(thetaTarget, -0.035f, 0.16f) * rotateBlend;
			const float groundPitchErr = safeTargetPitch - thetaAc;
			if (std::fabs(safeTargetPitch) > 0.004f || thetaAc < -0.01f) {
				groundPitch = std::clamp(-groundPitchErr * 4.5f + omegaUp * 0.45f, -1.0f, 0.40f);
			}
		}

		if (wowBlend >= 0.99f) {
			outRoll = 0.0f;
			outYaw = groundYaw;
			outPitch = groundPitch;
			return;
		}
	}

	const float eff = std::clamp(state.controlEfficiency, 0.15f, 1.5f);
	const float maxPitchRate = kModelPitchRate * eff;
	const float maxRollRate = kModelRollRate * eff;
	const float maxYawRate = kModelYawRate * eff;

	const float fmDamp = 0.25f + 7.25f * std::clamp(state.speed / 120.0f, 0.0f, 2.0f);
	const float aeroScale = (state.speed > 20.0f) ? std::clamp(state.speed / 120.0f, 0.25f, 1.8f) : 0.0f;

	const float ffWeight = 0.78f * (1.0f - SmoothStep(0.30f, 0.70f, totalAngle));
	// LH座標系: +evalRight 回りで機首下げのため機首上げ角速度は -Dot(w, evalRight)、+evalUp 回りで機首右振りのため +Dot(w, evalUp)
	const float targetOmegaUpFF = std::clamp(-MyMath::Dot(filteredTargetAngVel_, evalRight), -1.1f, 1.1f) * ffWeight;
	const float targetOmegaRightFF = std::clamp(MyMath::Dot(filteredTargetAngVel_, evalUp), -0.65f, 0.65f) * ffWeight;
	const float targetHorizYawRate = std::clamp(MyMath::Dot(filteredTargetAngVel_, horizonUp), -1.0f, 1.0f) * ffWeight;
	const float targetHorizPitchRate = std::clamp(-MyMath::Dot(filteredTargetAngVel_, horizonRight), -1.0f, 1.0f) * ffWeight;

	// =========================================================================
	// 4. 縦・背面機動判定（インメルマン／ループ／Split-S）＋ 目標ロール誤差算出
	// =========================================================================
	const bool isSidewaysHorizTurn = (std::fabs(targetDirection_.y) < 0.32f && std::fabs(evalForward.y) < 0.42f && std::fabs(hRight) > 0.55f);
	const bool wantLoopPull = (!isSidewaysHorizTurn) && (
		(evalForward.y > 0.48f && lUp > 0.12f && totalAngle > 0.22f) ||
		(cosBeta < -0.55f && lUp > 0.18f && totalAngle > 0.25f && std::fabs(hRight) < 0.55f) ||
		(std::fabs(evalForward.y) > 0.74f && totalAngle > 0.18f)
	);
	const float diveSplitThreshold = (state.speed > 180.0f) ? -0.52f : -0.62f;
	const bool wantSplitS = (hPitchErr < diveSplitThreshold && std::fabs(hYawErr) < 0.60f && totalAngle > 0.50f && std::fabs(hRight) < 0.55f);
	const bool wantOverTop = (totalAngle > 1.35f && lUp > 0.30f && std::fabs(lRight) < 0.45f && evalForward.y > 0.22f);

	if (wantLoopPull || wantSplitS || wantOverTop) {
		if (!inSplitS_) {
			inSplitS_ = true;
			if (std::fabs(hRight) > 0.04f) {
				splitSSign_ = (hRight >= 0.0f) ? 1.0f : -1.0f;
			} else if (std::fabs(beta) > 0.10f) {
				splitSSign_ = (beta >= 0.0f) ? 1.0f : -1.0f;
			} else {
				splitSSign_ = 1.0f;
			}
		}
	} else {
		const bool reachedTarget = (totalAngle < 0.24f && std::fabs(evalForward.y) < 0.72f);
		const bool switchedToHoriz = (isSidewaysHorizTurn && cosBeta > -0.15f);
		if (reachedTarget || switchedToHoriz) {
			inSplitS_ = false;
		}
	}

	const float curHY = omegaUp * sinBeta + omegaRight * cosBeta;
	const float curHP = omegaUp * cosBeta - omegaRight * sinBeta;
	const float leadW = 1.0f - SmoothStep(1.1f, 1.8f, totalAngle);
	const float hYawLead = hYawErr - curHY * 0.07f * leadW;
	const float hPitchLead = hPitchErr - curHP * 0.07f * leadW;
	const float worldPitchLead = worldPitchErr - curHP * 0.07f * leadW;

	const float availG = (std::max)(1.08f, state.availablePositiveG);
	const float reqVertG = (std::max)(0.30f, 0.96f * std::cos(thetaAc));
	const float maxLevelBank = std::acos(std::clamp(reqVertG / availG, 0.13f, 0.88f));

	float betaDes = 0.0f;
	float bankError = 0.0f;
	if (inSplitS_) {
		bankElevIntegral_ *= std::exp(-6.0f * deltaTime);
		if (lTrans > 0.06f) {
			if (lUp < -0.5f * lTrans && std::fabs(lRight) < 0.12f * lTrans) {
				bankError = splitSSign_ * kPi;
			} else {
				bankError = std::atan2(lRight, lUp);
			}
		} else {
			bankError = 0.0f;
		}
		betaDes = WrapAngle(beta + bankError);
	} else {
		const float sustainedBankW = SmoothStep(0.45f, 0.90f, totalAngle) * elevW;
		const float bIntIn = std::clamp(worldPitchErr, -0.15f, 0.15f);
		const float bLeak = ((bankElevIntegral_ * bIntIn) < 0.0f) ? 6.0f : 0.8f;
		bankElevIntegral_ *= std::exp(-bLeak * deltaTime);
		if (sustainedBankW > 0.2f) {
			bankElevIntegral_ = std::clamp(bankElevIntegral_ + bIntIn * sustainedBankW * deltaTime, -0.35f, 0.35f);
		}

		if (totalAngle > 1.35f) {
			const float turnSign = (std::fabs(hRight) > 0.04f)
				? ((hRight >= 0.0f) ? 1.0f : -1.0f)
				: ((beta >= 0.0f) ? 1.0f : -1.0f);
			const float downSlice = SmoothStep(0.05f, 0.35f, -worldPitchErr);
			const float elevBias = std::clamp(worldPitchLead * 2.5f + bankElevIntegral_ * 2.2f, -0.55f, 0.65f);
			const float desiredLiftUp = std::clamp(std::cos(maxLevelBank) + elevBias - downSlice * 0.45f, -0.35f, 0.94f);
			const float rawBank = std::atan2(turnSign * std::sin(maxLevelBank), desiredLiftUp);
			const float overClimbExtra = SmoothStep(0.015f, 0.14f, -worldPitchErr) * 0.40f;
			const float maxAllowedBank = (std::min)(2.15f, maxLevelBank + overClimbExtra + (2.15f - maxLevelBank) * downSlice);
			betaDes = std::clamp(rawBank, -maxAllowedBank, maxAllowedBank);
		} else {
			const float vEff = std::clamp(state.speed, 50.0f, 240.0f);
			const float sustainedW = SmoothStep(0.55f, 1.05f, totalAngle) * elevW;
			const float slipBankAssist = std::clamp(-state.sideslip * cosBeta * 0.55f, -0.18f, 0.18f) * (1.0f - sustainedW);
			const float psiDemand = std::clamp(hYawLead * 2.4f + targetHorizYawRate * 0.45f + slipBankAssist * 2.0f, -1.5f, 1.5f);
			const float latAccel = vEff * psiDemand;

			const float usedPitchLead = hPitchLead * (1.0f - sustainedW) + (worldPitchLead + bankElevIntegral_ * 1.4f) * sustainedW;
			const float usedPitchErr = hPitchErr * (1.0f - sustainedW) + worldPitchErr * sustainedW;
			const float thetaDemand = std::clamp(usedPitchLead * 3.0f + targetHorizPitchRate * 0.65f, -1.3f, 1.3f);

			const float horizMag = std::fabs(hYawLead) + std::fabs(targetHorizYawRate) * 0.25f;
			const float sliceAllow = SmoothStep(0.05f, 0.16f, horizMag);
			const float vertAccel = (thetaDemand < 0.0f)
				? (kGravity * std::cos(thetaAc) * (1.0f - 0.90f * sliceAllow * SmoothStep(0.03f, 0.18f, -usedPitchErr)) + vEff * thetaDemand * sliceAllow)
				: (kGravity * std::cos(thetaAc) + vEff * thetaDemand);

			const float bankEngage = SmoothStep(0.025f, 0.220f, std::hypot(hYawLead + targetHorizYawRate * 0.15f, (std::max)(0.0f, -hPitchLead - 0.20f)) + std::fabs(state.sideslip) * 0.35f);
			const float desiredBankRaw = std::atan2(latAccel, vertAccel) * bankEngage;
			const float downSlice = SmoothStep(0.03f, 0.18f, -usedPitchErr) * SmoothStep(0.05f, 0.16f, horizMag);
			const float overClimbExtra = SmoothStep(0.015f, 0.14f, -usedPitchErr) * 0.35f * sustainedW;
			const float baseCap = 1.45f * (1.0f - sustainedW) + (maxLevelBank + overClimbExtra) * sustainedW;
			const float maxAllowedBankRaw = (std::min)(2.40f, baseCap + (2.40f - baseCap) * downSlice);
			const float maxAllowedBank = (state.isGearExtended && state.agl < 25.0f && !onGroundContact)
				? (std::min)(maxAllowedBankRaw, 0.38f)
				: maxAllowedBankRaw;
			betaDes = std::clamp(desiredBankRaw, -maxAllowedBank, maxAllowedBank);
		}
		bankError = WrapAngle(betaDes - beta) * horizonWeight;
	}

	float rollLimit = maxRollRate;
	const bool isRollingOut = (!inSplitS_) && (beta * bankError < 0.0f) && (std::fabs(betaDes) < std::fabs(beta));
	if (isRollingOut && std::fabs(state.aoa) > 0.12f) {
		const float aoaFactor = SmoothStep(0.12f, 0.35f, std::fabs(state.aoa));
		rollLimit = maxRollRate * (1.0f - 0.60f * aoaFactor);
	}
	if ((!inSplitS_) && std::fabs(bankError) > 1.8f && totalAngle < 0.24f) {
		rollLimit = (std::min)(rollLimit, maxRollRate * 0.65f);
	}

	// =========================================================================
	// 5. 機体ローカル直接ピッチ制御（臨界減衰PD + 狭帯域I + G/AoAリミット）
	// =========================================================================
	float pitchScale = 1.0f;
	if (pitchErr < -0.08f && std::fabs(bankError) > 1.05f) {
		pitchScale = 1.0f - 0.95f * SmoothStep(1.05f, 1.75f, std::fabs(bankError));
	}

	const float pIntIn = std::clamp(pitchErr, -0.06f, 0.06f);
	const float pLeak = ((cascadePitchIntegral_ * pIntIn) < 0.0f) ? 10.0f : 1.5f;
	cascadePitchIntegral_ *= std::exp(-pLeak * deltaTime);
	if (std::fabs(pitchErr) < 0.10f) {
		cascadePitchIntegral_ = std::clamp(cascadePitchIntegral_ + pIntIn * deltaTime, -0.15f, 0.15f);
	}

	constexpr float kPitchBrakeTau = 0.052f;
	float omegaUpCmd = (cascadePitchKp_ * (pitchErr - (omegaUp - targetOmegaUpFF) * kPitchBrakeTau) +
		cascadePitchKi_ * cascadePitchIntegral_ +
		targetOmegaUpFF) * pitchScale;

	const float posGLim = (std::max)(2.0f, state.positiveGLimit);
	const float negGLim = (std::max)(1.0f, std::fabs(state.negativeGLimit));
	const float vSafe = (std::max)(45.0f, state.speed);
	const float speedSafeNegRate = (negGLim * 0.78f * kGravity) / vSafe + 0.30f;

	float allowedPos = maxPitchRate;
	float allowedNeg = (std::min)(maxPitchRate * 0.80f, (std::max)(0.30f, speedSafeNegRate));
	if (state.aoaLimiterEnabled && state.speed > 25.0f) {
		const float maxAoA = (std::max)(0.12f, state.maxAllowedAoA);
		const float softAoA = maxAoA * 0.84f;
		const float span = (std::max)(0.02f, maxAoA - softAoA);
		if (state.aoa > softAoA) {
			const float t = std::clamp((state.aoa - softAoA) / span, 0.0f, 1.0f);
			allowedPos *= (1.0f - 0.65f * t);
		} else if (state.aoa < -softAoA) {
			const float t = std::clamp((-state.aoa - softAoA) / span, 0.0f, 1.0f);
			allowedNeg *= (1.0f - 0.65f * t);
		}
	}

	const float posGSoft = posGLim * 0.82f;
	const float posGHard = posGLim * 0.97f;
	if (state.currentG > posGSoft) {
		const float t = std::clamp((state.currentG - posGSoft) / (std::max)(0.2f, posGHard - posGSoft), 0.0f, 1.0f);
		allowedPos *= (1.0f - t);
	}
	const float negGSoft = -negGLim * 0.58f;
	const float negGHard = -negGLim * 0.88f;
	if (state.currentG < negGSoft) {
		const float t = std::clamp((negGSoft - state.currentG) / (std::max)(0.2f, negGSoft - negGHard), 0.0f, 1.0f);
		allowedNeg *= (1.0f - t);
	}

	omegaUpCmd = std::clamp(omegaUpCmd, -allowedNeg, allowedPos);

	// =========================================================================
	// 6. 機体ローカル協調・低横滑りラダー制御（小角精密照準 + 大旋回・縦機動協調）
	// =========================================================================
	const float yIntIn = std::clamp(yawErr, -0.04f, 0.04f);
	const float yLeak = ((cascadeYawIntegral_ * yIntIn) < 0.0f) ? 10.0f : 1.5f;
	cascadeYawIntegral_ *= std::exp(-yLeak * deltaTime);
	if (std::fabs(yawErr) < 0.09f && std::fabs(beta) < 0.65f && totalAngle < 0.25f && std::fabs(state.sideslip) < 0.075f) {
		cascadeYawIntegral_ = std::clamp(cascadeYawIntegral_ + yIntIn * deltaTime, -0.18f, 0.18f);
	}

	constexpr float kYawBrakeTau = 0.055f;
	const float rollCoord = std::clamp(
		omegaRollRight * std::sin(std::clamp(state.aoa, -0.45f, 0.45f)),
		-0.80f,
		0.80f
	);
	const float coordWeight = SmoothStep(0.03f, 0.14f, std::fabs(state.aoa)) * SmoothStep(0.04f, 0.14f, totalAngle);

	const float fineAimW = (1.0f - SmoothStep(0.16f, 0.38f, totalAngle)) * (inSplitS_ ? 0.0f : 1.0f);
	float rawAimYaw = cascadeYawKp_ * (yawErr - (omegaRight - targetOmegaRightFF) * kYawBrakeTau) +
		cascadeYawKi_ * cascadeYawIntegral_ +
		targetOmegaRightFF;
	if (rawAimYaw > 0.0f && state.sideslip < -0.070f) {
		rawAimYaw *= (1.0f - 0.78f * SmoothStep(0.070f, 0.135f, -state.sideslip));
	} else if (rawAimYaw < 0.0f && state.sideslip > 0.070f) {
		rawAimYaw *= (1.0f - 0.78f * SmoothStep(0.070f, 0.135f, state.sideslip));
	}
	const float aimYawCmd = std::clamp(rawAimYaw, -maxYawRate * 0.75f, maxYawRate * 0.75f);

	const float slipCenterYaw = std::clamp(state.sideslip * 3.0f, -maxYawRate * 0.75f, maxYawRate * 0.75f);
	float topRudderAssist = 0.0f;
	if ((!inSplitS_) && horizonWeight > 0.3f && std::fabs(sinBeta) > 0.25f && worldPitchErr > 0.025f) {
		const float assistMag = (std::min)(0.25f, worldPitchErr * 1.8f) * std::fabs(sinBeta);
		topRudderAssist = (sinBeta >= 0.0f) ? -assistMag : assistMag;
	}
	const float coordTurnYaw = slipCenterYaw + topRudderAssist;
	const float omegaRightCmd = std::clamp(aimYawCmd * fineAimW + coordTurnYaw * (1.0f - fineAimW) + rollCoord * coordWeight, -maxYawRate, maxYawRate);

	const float weathervaneCancel = -(state.sideslip * 2.0f * aeroScale) / (std::max)(1.0f, fmDamp);
	const float cancelWeight = fineAimW *
		(1.0f - SmoothStep(0.060f, 0.115f, std::fabs(state.sideslip))) *
		SmoothStep(0.001f, 0.012f, std::fabs(yawErr) + std::fabs(cascadeYawIntegral_));

	// =========================================================================
	// 7. 逆モデルフィードフォワード + 角速度追従ダンピング
	// =========================================================================
	constexpr float kRollBrakeTau = 0.045f;
	const float omegaRollRightCmd = std::clamp((bankError - omegaRollRight * kRollBrakeTau) * cascadeRollKp_, -rollLimit, rollLimit);
	const float airRoll = std::clamp(-omegaRollRightCmd / (kModelRollRate * eff) - (omegaRollRightCmd - omegaRollRight) * cascadeRollKd_, -1.0f, 1.0f);
	const float airPitch = std::clamp(-omegaUpCmd / (kModelPitchRate * eff) - (omegaUpCmd - omegaUp) * cascadePitchKd_, -1.0f, 1.0f);
	const float airYaw = std::clamp((omegaRightCmd + weathervaneCancel * cancelWeight) / (kModelYawRate * eff) + (omegaRightCmd - omegaRight) * cascadeYawKd_, -1.0f, 1.0f);

	outRoll = airRoll * (1.0f - wowBlend);
	outPitch = airPitch * (1.0f - wowBlend) + groundPitch * wowBlend;
	outYaw = airYaw * (1.0f - wowBlend) + groundYaw * wowBlend;
}

void MouseAimController::RecordErrorTelemetry(float angleErrorRad)
{
	const float deg = angleErrorRad * (180.0f / kPi);
	lastAngleErrorDeg_ = deg;
	errorHistory_[historyIndex_] = deg;
	historyIndex_ = (historyIndex_ + 1) % static_cast<int32_t>(errorHistory_.size());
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
