#include "FlightModel.h"
#include <cstdint>
#include <cmath>
#include <algorithm>
using namespace dawnEngine;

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

	float SmoothStep(float edge0, float edge1, float x) {
		const float denom = edge1 - edge0;
		if (std::fabs(denom) < 1e-5f) {
			return (x >= edge1) ? 1.0f : 0.0f;
		}
		const float t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	MyMath::Quaternion MakeAxisAngleQuat(const MyMath::Vector3& axis, float angle) {
		const float halfAngle = angle * 0.5f;
		const float s = std::sin(halfAngle);
		const float c = std::cos(halfAngle);
		return { axis.x * s, axis.y * s, axis.z * s, c };
	}

	MyMath::Quaternion QuatMultiply(const MyMath::Quaternion& a, const MyMath::Quaternion& b) {
		return {
			a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
			a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
			a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
			a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
		};
	}

	MyMath::Quaternion NormalizeQuat(const MyMath::Quaternion& q) {
		const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
		if (len > 0.0001f) {
			const float invLen = 1.0f / len;
			return { q.x * invLen, q.y * invLen, q.z * invLen, q.w * invLen };
		}
		return q;
	}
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
	isBellyOnGround_ = false;
	wheelBrakeInput_ = false;
	gearLegs_.fill(GearLegState{});
	weightOnWheelsRatio_ = 0.0f;
	currentGroundAgl_ = 0.0f;
	frameTouchdownImpulse_ = 0.0f;
	frameTouchdownLegMask_ = 0;
	frameBrakeSmokeIntensity_ = 0.0f;
	frameDirtDustIntensity_ = 0.0f;
	frameScrapeIntensity_ = 0.0f;
	frameScrapeWorldPos_ = { 0.0f, 0.0f, 0.0f };
	frameRollRoughness_ = 0.0f;
	frameRollSpeed_ = 0.0f;
	primaryGroundMaterial_ = SurfaceMaterial::DirtGrass;
	prevDragChuteState_ = DragChuteState::Stowed;
	justDeployedDragChute_ = false;

	// 入力状態をリセット
	targetThrottle_ = 0.0f;
	inputPitch_ = 0.0f;
	inputRoll_ = 0.0f;
	inputYaw_ = 0.0f;
}


// ===========================================================
// 毎フレームの更新処理（適応物理サブステップ + 3点オレオ + 多点胴体接触）
// ===========================================================
void FlightModel::Update(float deltaTime)
{
	const float safeDt = std::clamp(deltaTime, 0.0f, 0.05f);

	// 0. ダメージモデルの火災・漏れなどの毎フレーム経過更新
	airframe_.GetDamageModel().UpdateEffects(safeDt);

	// 1. エンジンの更新
	engine_.Update(safeDt, targetThrottle_);

	// 2. 燃料消費 + 燃料漏れ
	float fuelConsumption = engine_.GetFuelConsumptionRate() * safeDt;
	float fuelLeak = airframe_.GetFuelLeakRate() * safeDt;
	airframe_.ConsumeInternalFuel(fuelConsumption + fuelLeak);

	// 3. フラップ・エアブレーキ・ギア・ドラッグシュートの更新
	float speed = MyMath::Length(velocity_);
	airframe_.UpdateFlap(safeDt, speed);
	airframe_.UpdateAirBrake(safeDt);
	airframe_.UpdateGear(safeDt, speed);
	airframe_.UpdateDragChute(safeDt, speed, isOnGround_ || isBellyOnGround_, engine_.GetCurrentThrottle());
	const DragChuteState curChuteState = airframe_.GetDragChuteState();
	justDeployedDragChute_ = (prevDragChuteState_ == DragChuteState::Stowed &&
		(curChuteState == DragChuteState::Deploying || curChuteState == DragChuteState::Deployed));
	prevDragChuteState_ = curChuteState;

	// 4. ペイロードの更新
	for (auto& payload : payloads_) {
		payload->Update(safeDt);
	}

	// フレームイベント用テレメトリをリセット
	frameTouchdownImpulse_ = 0.0f;
	frameTouchdownLegMask_ = 0;
	frameBrakeSmokeIntensity_ = 0.0f;
	frameDirtDustIntensity_ = 0.0f;
	frameScrapeIntensity_ = 0.0f;
	frameScrapeWorldPos_ = position_;
	frameRollRoughness_ = 0.0f;
	frameRollSpeed_ = 0.0f;

	const GroundSurfaceSample cgSurf = QueryGroundAt(position_.x, position_.z);
	currentGroundAgl_ = (std::max)(0.0f, position_.y - cgSurf.heightY);
	primaryGroundMaterial_ = cgSurf.material;

	// 4.5. オートパイロットモード時のバイパス
	if (isAutopilot_) {
		position_ = MyMath::Add(position_, MyMath::Multiply(safeDt, velocity_));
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

	// 適応サブステップ分割（低空・接地時のみ高周波物理を安定積分、高空の敵AIは1ステップ）
	const bool nearGround = (currentGroundAgl_ < 15.0f) || isOnGround_ || isBellyOnGround_ || inWaterContact_;
	constexpr float kMaxSubDt = 1.0f / 240.0f;
	const int32_t subSteps = (nearGround && safeDt > 0.0f)
		? std::clamp(static_cast<int32_t>(std::ceil(safeDt / kMaxSubDt)), 1, 16)
		: 1;
	const float subDt = (subSteps > 0) ? (safeDt / static_cast<float>(subSteps)) : safeDt;

	const float totalMass = (std::max)(100.0f, GetTotalMass());
	const MyMath::Vector3 inertia = GetEffectiveInertia(totalMass);
	const MyMath::Vector3 prevVelocity = velocity_;

	bool anyGearOnGroundFrame = false;
	bool anyBellyOnGroundFrame = false;
	float maxGearNormalLoadFrame = 0.0f;
	MyMath::Vector3 scrapePosAccum = { 0.0f, 0.0f, 0.0f };
	float scrapeWeightAccum = 0.0f;

	auto groundQueryFn = [this](float x, float z) {
		return QueryGroundAt(x, z);
	};

	for (int32_t step = 0; step < subSteps; ++step) {
		const float curSpeed = MyMath::Length(velocity_);
		const GroundSurfaceSample stepSurf = QueryGroundAt(position_.x, position_.z);
		const float stepAgl = (std::max)(0.0f, position_.y - stepSurf.heightY);

		// 5. AoAと横滑り角の計算
		currentAoA_ = CalculateAoA();
		currentSideslip_ = CalculateSideslip();
		isStalling_ = !isOnGround_ && !isBellyOnGround_ && (curSpeed > 15.0f) && (std::fabs(currentAoA_) > airframe_.GetCriticalAoA());

		// 6. 空力合力・ドラッグシュートトルクの計算
		MyMath::Vector3 aeroLocalTorque = { 0.0f, 0.0f, 0.0f };
		MyMath::Vector3 totalForce = CalculateTotalForce(subDt, stepAgl, &aeroLocalTorque);

		// 7. 水面接触判定（深水域）
		inWaterContact_ = false;
		if (stepSurf.hasWater && stepSurf.waterDepth >= 1.2f) {
			inWaterContact_ = airframe_.GetDamageModel().ProcessWaterCollision(
				position_, orientation_, velocity_, angularVelocity_, subDt, stepSurf.waterY, stepSurf.waterDepth, false);
		} else if (hasWaterSurface_ && waterDepth_ >= 1.2f) {
			inWaterContact_ = airframe_.GetDamageModel().ProcessWaterCollision(
				position_, orientation_, velocity_, angularVelocity_, subDt, waterElevation_, waterDepth_, false);
		}

		// 8. 3点独立オレオ降着装置ソルバ
		MyMath::Vector3 totalLocalTorque = aeroLocalTorque;
		bool stepGearOnGround = false;
		float stepGearNormalLoad = 0.0f;
		if (!inWaterContact_) {
			StepLandingGear(subDt, totalMass, totalForce, totalLocalTorque, stepGearOnGround, stepGearNormalLoad);
		} else {
			for (auto& leg : gearLegs_) {
				leg.onGround = false;
				leg.compression = 0.0f;
				leg.normalLoadN = 0.0f;
			}
		}

		// 9. 常時併用・多点剛体メッシュ接触ソルバ（テールストライク・翼端擦過・胴体着陸を統一処理）
		MyMath::Vector3 hullWorldForce{};
		MyMath::Vector3 hullLocalTorque{};
		DamageModel::GroundContactTelemetry hullTelemetry{};
		bool stepBellyOnGround = false;
		if (!inWaterContact_) {
			stepBellyOnGround = airframe_.GetDamageModel().ProcessGroundCollisionStep(
				position_, orientation_, velocity_, angularVelocity_, subDt, totalMass,
				groundQueryFn, hullWorldForce, hullLocalTorque, hullTelemetry);
			if (stepBellyOnGround) {
				totalForce = MyMath::Add(totalForce, hullWorldForce);
				totalLocalTorque = MyMath::Add(totalLocalTorque, hullLocalTorque);
				if (hullTelemetry.shouldBreakFlaps && airframe_.GetFlapPosition() > 0.1f && !airframe_.IsFlapDamaged()) {
					airframe_.BreakFlaps();
				}
				if (hullTelemetry.maxScrapeSpeed > 1.5f) {
					const float scrapeInt = std::clamp(hullTelemetry.maxScrapeSpeed / 45.0f, 0.0f, 1.0f);
					frameScrapeIntensity_ = (std::max)(frameScrapeIntensity_, scrapeInt);
					scrapePosAccum = MyMath::Add(scrapePosAccum, MyMath::Multiply(scrapeInt, hullTelemetry.scrapeWorldPos));
					scrapeWeightAccum += scrapeInt;
				}
			}
		}

		isOnGround_ = stepGearOnGround;
		isBellyOnGround_ = stepBellyOnGround;
		anyGearOnGroundFrame |= stepGearOnGround;
		anyBellyOnGroundFrame |= stepBellyOnGround;
		maxGearNormalLoadFrame = (std::max)(maxGearNormalLoadFrame, stepGearNormalLoad);

		const float stepWoW = std::clamp(stepGearNormalLoad / (totalMass * kGravity), 0.0f, 1.5f);
		const float groundBlend = stepBellyOnGround ? 1.0f : SmoothStep(0.05f, 0.35f, stepWoW);

		// 10. 姿勢・操縦・外部トルク統合更新
		UpdateOrientation(subDt, groundBlend, totalLocalTorque, inertia);

		// 11. 並進速度・位置積分
		const float invMass = 1.0f / totalMass;
		acceleration_ = MyMath::Multiply(invMass, totalForce);
		velocity_ = MyMath::Add(velocity_, MyMath::Multiply(subDt, acceleration_));
		position_ = MyMath::Add(position_, MyMath::Multiply(subDt, velocity_));
	}

	isOnGround_ = anyGearOnGroundFrame;
	isBellyOnGround_ = anyBellyOnGroundFrame;
	weightOnWheelsRatio_ = std::clamp(maxGearNormalLoadFrame / (totalMass * kGravity), 0.0f, 1.5f);
	if (scrapeWeightAccum > 1e-6f) {
		frameScrapeWorldPos_ = MyMath::Multiply(1.0f / scrapeWeightAccum, scrapePosAccum);
	}

	// 12. G計算（接地スパイク偽Over-G防止のため50ms LPF適用）
	if (safeDt > 0.0001f) {
		MyMath::Vector3 deltaV = MyMath::Subtract(velocity_, prevVelocity);
		MyMath::Vector3 accelNoGravity = MyMath::Multiply(1.0f / safeDt, deltaV);
		accelNoGravity = MyMath::Add(accelNoGravity, { 0.0f, kGravity, 0.0f });

		MyMath::Vector3 up = GetUpDirection();
		const float rawG = MyMath::Dot(accelNoGravity, up) / kGravity;
		const float gAlpha = 1.0f - std::exp(-safeDt / 0.05f);
		currentG_ += (rawG - currentG_) * gAlpha;
	}

	// 13. G効果の更新
	UpdateGEffects(safeDt);
}

GroundSurfaceSample FlightModel::QueryGroundAt(float worldX, float worldZ) const {
	if (groundQueryCallback_) {
		return groundQueryCallback_(worldX, worldZ);
	}
	GroundSurfaceSample fallback{};
	fallback.heightY = groundElevation_;
	fallback.normal = { 0.0f, 1.0f, 0.0f };
	fallback.material = SurfaceMaterial::DirtGrass;
	fallback.roughness = 0.30f;
	fallback.hasWater = hasWaterSurface_;
	fallback.waterY = waterElevation_;
	fallback.waterDepth = waterDepth_;
	return fallback;
}

MyMath::Vector3 FlightModel::GetEffectiveInertia(float totalMass) const {
	constexpr float kRefMass = 7650.0f;
	const float massScale = std::clamp(totalMass / kRefMass, 0.5f, 2.0f);
	return {
		airframe_.GetInertiaPitch() * massScale,
		airframe_.GetInertiaYaw() * massScale,
		airframe_.GetInertiaRoll() * massScale
	};
}

void FlightModel::StepLandingGear(
	float subDt,
	float totalMass,
	MyMath::Vector3& ioWorldForce,
	MyMath::Vector3& ioLocalTorque,
	bool& outAnyGearOnGround,
	float& outTotalNormalLoad)
{
	outAnyGearOnGround = false;
	outTotalNormalLoad = 0.0f;

	const float gearPos = airframe_.GetGearPosition();
	const float safeDt = (std::max)(subDt, 1e-4f);
	const float horizSpeed = std::hypot(velocity_.x, velocity_.z);

	const MyMath::Vector3 right = GetRightDirection();
	const MyMath::Vector3 up = GetUpDirection();
	const MyMath::Vector3 forward = GetForwardDirection();

	auto toWorldDir = [&](const MyMath::Vector3& v) -> MyMath::Vector3 {
		return {
			right.x * v.x + up.x * v.y + forward.x * v.z,
			right.y * v.x + up.y * v.y + forward.y * v.z,
			right.z * v.x + up.z * v.y + forward.z * v.z
		};
	};
	auto toLocalDir = [&](const MyMath::Vector3& v) -> MyMath::Vector3 {
		return {
			MyMath::Dot(v, right),
			MyMath::Dot(v, up),
			MyMath::Dot(v, forward)
		};
	};

	const float ext = SmoothStep(0.20f, 1.0f, gearPos);
	const float maxTravel = (std::max)(0.10f, airframe_.GetGearMaxTravel());

	for (int32_t i = 0; i < 3; ++i) {
		const GearLeg legEnum = static_cast<GearLeg>(i);
		auto& leg = gearLegs_[static_cast<size_t>(i)];
		leg.broken = airframe_.IsGearLegBroken(legEnum);
		leg.touchdownImpulse = 0.0f;
		leg.steerAngleRad = 0.0f;

		if (leg.broken || gearPos <= 0.25f) {
			leg.onGround = false;
			leg.compression = 0.0f;
			leg.normalLoadN = 0.0f;
			leg.slipRatio = 0.0f;
			leg.sideSlipSpeed = 0.0f;
			leg.wheelAngVel *= std::exp(-0.8f * subDt);
			leg.wheelSpinRad = std::fmod(leg.wheelSpinRad + leg.wheelAngVel * subDt, 6.2831853f);
			continue;
		}

		MyMath::Vector3 basePos = (legEnum == GearLeg::Nose)
			? airframe_.GetNoseGearContactPos()
			: airframe_.GetMainGearContactPos();
		if (legEnum == GearLeg::MainL) {
			basePos.x = -std::fabs(basePos.x);
		} else if (legEnum == GearLeg::MainR) {
			basePos.x = std::fabs(basePos.x);
		}
		const float wheelRadius = (legEnum == GearLeg::Nose)
			? airframe_.GetNoseWheelRadius()
			: airframe_.GetMainWheelRadius();

		const MyMath::Vector3 unloadedLocal = { basePos.x, basePos.y * ext, basePos.z };
		const MyMath::Vector3 unloadedWorld = MyMath::Add(position_, toWorldDir(unloadedLocal));
		const GroundSurfaceSample surf = QueryGroundAt(unloadedWorld.x, unloadedWorld.z);
		leg.surfaceMaterial = surf.material;

		const float rawPen = (surf.heightY - unloadedWorld.y) * surf.normal.y;
		if (rawPen <= 0.0f) {
			leg.onGround = false;
			leg.compression = 0.0f;
			leg.normalLoadN = 0.0f;
			leg.slipRatio = 0.0f;
			leg.sideSlipSpeed = 0.0f;
			leg.wheelAngVel *= std::exp(-0.8f * subDt);
			leg.wheelSpinRad = std::fmod(leg.wheelSpinRad + leg.wheelAngVel * subDt, 6.2831853f);
			continue;
		}

		// 半展開中の地面接触は脚を破損させる
		if (gearPos < 0.95f) {
			if (rawPen > 0.05f && !isInvulnerable_) {
				airframe_.BreakGearLeg(legEnum);
				leg.broken = true;
			}
			leg.onGround = false;
			leg.compression = 0.0f;
			leg.normalLoadN = 0.0f;
			continue;
		}

		const float clampedComp = std::clamp(rawPen, 0.0f, maxTravel);
		const MyMath::Vector3 contactLocal = { unloadedLocal.x, unloadedLocal.y + clampedComp, unloadedLocal.z };
		const MyMath::Vector3 vPtWorld = MyMath::Add(velocity_, toWorldDir(MyMath::Cross(angularVelocity_, contactLocal)));
		const float vDotN = MyMath::Dot(vPtWorld, surf.normal);
		const float vN = -vDotN; // 正: 圧縮方向

		// タイヤ接地面の向き（前輪ステアリング含む）
		MyMath::Vector3 surfFwd = MyMath::Subtract(forward, MyMath::Multiply(MyMath::Dot(forward, surf.normal), surf.normal));
		const float sfLen = MyMath::Length(surfFwd);
		surfFwd = (sfLen > 1e-4f) ? MyMath::Multiply(1.0f / sfLen, surfFwd) : MyMath::Vector3{ 0.0f, 0.0f, 1.0f };
		MyMath::Vector3 surfRight = MyMath::Normalize(MyMath::Cross(surf.normal, surfFwd));

		if (legEnum == GearLeg::Nose) {
			const float maxSteer = 0.48f * (1.0f - 0.70f * SmoothStep(15.0f, 65.0f, horizSpeed));
			leg.steerAngleRad = std::clamp(inputYaw_, -1.0f, 1.0f) * maxSteer;
			const float cS = std::cos(leg.steerAngleRad);
			const float sS = std::sin(leg.steerAngleRad);
			const MyMath::Vector3 newFwd = MyMath::Add(MyMath::Multiply(cS, surfFwd), MyMath::Multiply(sS, surfRight));
			const MyMath::Vector3 newRight = MyMath::Add(MyMath::Multiply(-sS, surfFwd), MyMath::Multiply(cS, surfRight));
			surfFwd = newFwd;
			surfRight = newRight;
		}

		const float vLong = MyMath::Dot(vPtWorld, surfFwd);
		const float vLat = MyMath::Dot(vPtWorld, surfRight);
		leg.sideSlipSpeed = vLat;

		// 脚別の過負荷折損チェック（ハードランディング・横滑り激突）
		const float maxImpactVn = (legEnum == GearLeg::Nose) ? 6.8f : 9.8f;
		if (!isInvulnerable_ &&
			(vN > maxImpactVn || rawPen > maxTravel * 1.48f || (std::fabs(vLat) > 24.0f && vN > 3.5f))) {
			airframe_.BreakGearLeg(legEnum);
			leg.broken = true;
			leg.onGround = false;
			leg.compression = 0.0f;
			leg.normalLoadN = 0.0f;
			continue;
		}

		// 非対称オレオばね＋ダンパ＋プログレッシブバンプストップ
		const float kSpring = (legEnum == GearLeg::Nose) ? 145000.0f : 410000.0f;
		const float cComp = (legEnum == GearLeg::Nose) ? 19500.0f : 55000.0f;
		const float cReb = (legEnum == GearLeg::Nose) ? 27000.0f : 74000.0f;
		const float cDamper = (vN >= 0.0f) ? cComp : cReb;
		float fn = kSpring * rawPen + cDamper * vN;
		if (rawPen > 0.85f * maxTravel) {
			fn += kSpring * 3.2f * (rawPen - 0.85f * maxTravel);
		}
		if (surf.roughness > 0.05f && std::fabs(vLong) > 3.0f) {
			const float bumpWave = std::sin(unloadedWorld.x * 1.7f + unloadedWorld.z * 2.3f + static_cast<float>(i) * 1.9f);
			fn += bumpWave * surf.roughness * std::clamp(std::fabs(vLong) / 40.0f, 0.0f, 1.0f) * 3500.0f;
		}
		fn = (std::max)(0.0f, fn);

		// 速度反転を防ぐ安全クランプ
		const float legMassShare = (legEnum == GearLeg::Nose) ? (totalMass * 0.22f) : (totalMass * 0.45f);
		const float maxSafeFn = legMassShare * ((rawPen / safeDt) * 0.5f + (std::max)(0.0f, vN) / safeDt + 28.0f);
		fn = (std::min)(fn, maxSafeFn);

		// 接地瞬間ショック判定
		if (!leg.onGround && vN > 0.6f) {
			leg.touchdownImpulse = vN;
			frameTouchdownLegMask_ |= (1u << static_cast<uint32_t>(i));
			frameTouchdownImpulse_ = (std::max)(frameTouchdownImpulse_, vN);
		}

		leg.onGround = true;
		leg.compression = clampedComp;
		leg.normalLoadN = fn;
		leg.contactWorldPos = { unloadedWorld.x, surf.heightY, unloadedWorld.z };

		outAnyGearOnGround = true;
		outTotalNormalLoad += fn;

		// 荷重比例の前後タイヤ摩擦＋差動ブレーキ（主輪のみブレーキ、高推力ではクリープ滑走）
		const bool paved = (surf.material == SurfaceMaterial::PavedRunway || surf.material == SurfaceMaterial::Apron);
		const float muRoll = paved ? 0.020f : 0.11f;
		const float muBrakeMax = paved ? 0.70f : 0.45f;
		float brakeFactor = (legEnum != GearLeg::Nose && wheelBrakeInput_) ? 1.0f : 0.0f;
		if (brakeFactor > 0.0f) {
			if (legEnum == GearLeg::MainL && inputYaw_ > 0.1f) {
				brakeFactor *= (1.0f - 0.45f * std::clamp(inputYaw_, 0.0f, 1.0f));
			} else if (legEnum == GearLeg::MainR && inputYaw_ < -0.1f) {
				brakeFactor *= (1.0f - 0.45f * std::clamp(-inputYaw_, 0.0f, 1.0f));
			}
		}
		const float muLong = muRoll + (muBrakeMax - muRoll) * brakeFactor;
		const float fLong = -muLong * fn * std::tanh(vLong / 0.35f);

		// 横方向コーナリングフォース
		const float muLat = paved ? 0.85f : 0.55f;
		const float kCorner = paved ? 18000.0f : 11000.0f;
		const float fLat = -std::clamp(kCorner * vLat, -muLat * fn, muLat * fn);

		const MyMath::Vector3 fLegWorld = MyMath::Add(
			MyMath::Multiply(fn, surf.normal),
			MyMath::Add(MyMath::Multiply(fLong, surfFwd), MyMath::Multiply(fLat, surfRight)));
		ioWorldForce = MyMath::Add(ioWorldForce, fLegWorld);
		ioLocalTorque = MyMath::Add(ioLocalTorque, MyMath::Cross(contactLocal, toLocalDir(fLegWorld)));

		// 車輪角速度・ブレーキ白煙・未舗装ダスト更新
		if (brakeFactor > 0.5f) {
			leg.wheelAngVel *= std::exp(-18.0f * subDt);
			leg.slipRatio = (std::fabs(vLong) > 0.5f) ? 1.0f : 0.0f;
			if (std::fabs(vLong) > 1.2f) {
				frameBrakeSmokeIntensity_ = (std::max)(frameBrakeSmokeIntensity_,
					std::clamp(std::fabs(vLong) / 25.0f, 0.25f, 1.0f) * brakeFactor);
			}
		} else {
			leg.wheelAngVel = vLong / (std::max)(0.1f, wheelRadius);
			leg.slipRatio = 0.0f;
		}
		leg.wheelSpinRad = std::fmod(leg.wheelSpinRad + leg.wheelAngVel * subDt, 6.2831853f);

		if (!paved && std::fabs(vLong) > 3.0f) {
			frameDirtDustIntensity_ = (std::max)(frameDirtDustIntensity_, std::clamp(std::fabs(vLong) / 35.0f, 0.1f, 1.0f));
		}
		frameRollRoughness_ = (std::max)(frameRollRoughness_, surf.roughness);
		frameRollSpeed_ = (std::max)(frameRollSpeed_, std::fabs(vLong));
	}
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
// 合力の計算（地面効果・速度垂直揚力・ドラッグシュート含む）
// ===========================================================
MyMath::Vector3 FlightModel::CalculateTotalForce(float deltaTime, float groundAgl, MyMath::Vector3* outExtraLocalTorque)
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

	// --- 1. 推力（エンジン破壊・燃料切れ時は推力0） ---
	float thrustMag = 0.0f;
	if (airframe_.GetCurrentInternalFuel() > 0.0f &&
		!airframe_.GetDamageModel().IsPartDestroyed(DamagePart::Engine1)) {
		float engineDamage = airframe_.GetDamageState(DamageZone::Engine);
		thrustMag = engine_.GetThrustAtAltitude(altitude, engineDamage);
	}
	MyMath::Vector3 forward = GetForwardDirection();
	MyMath::Vector3 thrust = MyMath::Multiply(thrustMag, forward);
	totalForce = MyMath::Add(totalForce, thrust);

	// --- 2. 重力 ---
	float totalMass = GetTotalMass();
	MyMath::Vector3 gravity = { 0.0f, -kGravity * totalMass, 0.0f };
	totalForce = MyMath::Add(totalForce, gravity);

	// 地面効果係数 (翼幅 ~7.5m 基準)
	constexpr float kWingspan = 7.5f;
	const float hRatio = std::clamp((groundAgl - 0.8f) / kWingspan, 0.02f, 1.0f);
	float groundEffectLiftBoost = 1.0f;
	float groundEffectInducedFactor = 1.0f;
	if (hRatio < 1.0f) {
		const float invOneMinus = 1.0f - hRatio;
		groundEffectLiftBoost = 1.0f + 0.12f * invOneMinus * invOneMinus;
		const float s16 = 16.0f * hRatio;
		groundEffectInducedFactor = (s16 * s16) / (1.0f + s16 * s16);
	}

	// --- 3. 揚力（速度ベクトル垂直方向） ---
	if (speed > 1.0f) {
		float cl = CalculateLiftCoefficient(currentAoA_);

		// フラップによるCL増加
		cl += airframe_.GetFlapPosition() * airframe_.GetFlapLiftBonus();
		cl *= groundEffectLiftBoost;

		// 翼ダメージ補正
		float wingDmgL = airframe_.GetDamageState(DamageZone::LeftWing);
		float wingDmgR = airframe_.GetDamageState(DamageZone::RightWing);
		float wingDamageFactor = 1.0f - (wingDmgL + wingDmgR) * 0.5f * 0.8f;
		cl *= wingDamageFactor;

		float liftMag = dynamicPressure * cl * wingArea;
		MyMath::Vector3 velDir = MyMath::Normalize(velocity_);
		MyMath::Vector3 up = GetUpDirection();
		MyMath::Vector3 liftAxis = MyMath::Cross(MyMath::Cross(velDir, up), velDir);
		const float liftLen = MyMath::Length(liftAxis);
		liftAxis = (liftLen > 1e-4f) ? MyMath::Multiply(1.0f / liftLen, liftAxis) : up;
		MyMath::Vector3 lift = MyMath::Multiply(liftMag, liftAxis);
		totalForce = MyMath::Add(totalForce, lift);

		// --- 4. 誘導抵抗（地面効果で低減） ---
		float ar = airframe_.GetAspectRatio();
		float e = airframe_.GetOswaldEfficiency();
		if (ar > 0.0f && e > 0.0f) {
			float inducedCd = ((cl * cl) / (kPi * ar * e)) * groundEffectInducedFactor;
			float inducedDragMag = dynamicPressure * inducedCd * wingArea;
			MyMath::Vector3 inducedDrag = MyMath::Multiply(-inducedDragMag, velDir);
			totalForce = MyMath::Add(totalForce, inducedDrag);
		}
	}

	// --- 5. 寄生抵抗 & ドラッグシュート ---
	if (speed > 0.001f) {
		float totalCd = airframe_.GetEffectiveBaseDrag();
		totalCd += airframe_.GetFlapPosition() * airframe_.GetFlapDragBonus();
		totalCd += airframe_.GetAirBrakePosition() * airframe_.GetAirBrakeDragBonus();
		totalCd += airframe_.GetGearPosition() * airframe_.GetGearDragBonus();
		for (const auto& payload : payloads_) {
			totalCd += payload->GetDragCoeff();
		}

		float parasiteDragMag = dynamicPressure * totalCd * wingArea;
		const float chuteRatio = airframe_.GetDragChuteDeployRatio();
		if (chuteRatio > 0.01f) {
			const float chuteDragMag = dynamicPressure * airframe_.GetDragChuteArea() * airframe_.GetDragChuteCd() * chuteRatio;
			parasiteDragMag += chuteDragMag;
			if (outExtraLocalTorque) {
				// 尾部上部マウント (y=+0.35, z=-7.8) の減速傘による僅かな機首安定ピッチトルク
				outExtraLocalTorque->x += chuteDragMag * 0.25f;
			}
		}

		MyMath::Vector3 velDir = MyMath::Normalize(velocity_);
		MyMath::Vector3 parasiteDrag = MyMath::Multiply(-parasiteDragMag, velDir);
		totalForce = MyMath::Add(totalForce, parasiteDrag);

		// --- 6. 横滑り抵抗 ---
		MyMath::Vector3 right = GetRightDirection();
		float sideVel = MyMath::Dot(velocity_, right);
		float sideDragMag = dynamicPressure * wingArea * 0.5f * (sideVel / speed) * 5.0f;
		MyMath::Vector3 sideForce = MyMath::Multiply(-sideDragMag, right);
		totalForce = MyMath::Add(totalForce, sideForce);
	}

	return totalForce;
}


// ===========================================================
// 姿勢の更新（外部剛体トルク＋速度比例空力ダンピング＋連続地上ブレンド）
// ===========================================================
void FlightModel::UpdateOrientation(
	float deltaTime,
	float groundBlend,
	const MyMath::Vector3& externalTorqueLocal,
	const MyMath::Vector3& inertia)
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

	if (isStalling_ && deltaTime > 0.0001f) {
		float maxMoment = (stallDepth * 0.5f) / deltaTime;
		if (aerodynamicPitchMoment > maxMoment) {
			aerodynamicPitchMoment = maxMoment;
		}
	}
	if (currentAoA_ < 0.0f) {
		aerodynamicPitchMoment = -aerodynamicPitchMoment;
	}

	// AoAリミッターによるピッチ入力制限
	float effectivePitchInput = inputPitch_;
	aoaLimiterActive_ = false;
	if (aoaLimiterEnabled_ && speed > 25.0f && groundBlend < 0.5f) {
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

	// 1. 空中レート追従制御（groundBlend=0で100%, 接地時は動圧モーメントへ滑らかに移行）
	const float airWeight = 1.0f - std::clamp(groundBlend, 0.0f, 1.0f);
	float targetPitchRate = effectivePitchInput * kPitchRate * controlEff;
	float targetRollRate  = inputRoll_  * kRollRate  * controlEff;
	float targetYawRate   = inputYaw_   * kYawRate   * controlEff;

	// 速度比例の空力ダンピング（0m/s時の逆転重ダンピングを廃止し、オレオ/胴体着座を妨げない）
	const float aeroDampScale = std::clamp(speed / 120.0f, 0.0f, 2.0f);
	const float damping = 0.25f + 7.25f * aeroDampScale;
	const float smoothT = (1.0f - std::exp(-damping * deltaTime)) * airWeight;

	angularVelocity_.x += (targetPitchRate - angularVelocity_.x) * smoothT;
	angularVelocity_.z += (targetRollRate  - angularVelocity_.z) * smoothT;
	angularVelocity_.y += (targetYawRate   - angularVelocity_.y) * smoothT;

	// 接地時の空力ダンピング＆水平尾翼・ラダー実モーメント（離陸ローテーション・エアロブレーキが物理から創発）
	if (groundBlend > 0.01f) {
		const float wingArea = (std::max)(1.0f, airframe_.GetWingArea());
		const float pitchCtrlDmg = airframe_.GetDamageModel().GetPitchControlFactor();
		const float yawCtrlDmg = airframe_.GetDamageModel().GetYawControlFactor();
		// ジェット排気・動圧による水平尾翼モーメント（~32m/s以上で主輪支点の重力を上回り機首上げ可）
		const float elevTorqueX = effectivePitchInput * dynamicPressure * wingArea * 4.6f * pitchCtrlDmg * groundBlend;
		const float rudderTorqueY = inputYaw_ * dynamicPressure * wingArea * 1.6f * yawCtrlDmg * groundBlend;

		angularVelocity_.x += (elevTorqueX / (std::max)(1000.0f, inertia.x)) * deltaTime;
		angularVelocity_.y += (rudderTorqueY / (std::max)(1000.0f, inertia.y)) * deltaTime;

		// 地上動圧ピッチ・ロール・ヨー空力ダンピング
		const float groundAeroDamp = 0.25f + 3.2f * std::clamp(speed / 90.0f, 0.0f, 1.5f);
		const float gDampFactor = std::exp(-groundAeroDamp * groundBlend * deltaTime);
		angularVelocity_.x *= gDampFactor;
		angularVelocity_.y *= gDampFactor;
		angularVelocity_.z *= gDampFactor;
	}

	// 2. 剛体外部トルク（オレオ降着装置 + 多点胴体接触の r × F モーメント）
	angularVelocity_.x += (externalTorqueLocal.x / (std::max)(1000.0f, inertia.x)) * deltaTime;
	angularVelocity_.y += (externalTorqueLocal.y / (std::max)(1000.0f, inertia.y)) * deltaTime;
	angularVelocity_.z += (externalTorqueLocal.z / (std::max)(1000.0f, inertia.z)) * deltaTime;

	// 空力静安定: 空中かつ20m/s以上のみ（地上・胴体接地中は無効）
	if (groundBlend < 0.1f && speed > 20.0f) {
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
		angularVelocity_.x += aoaExcess * pitchStability * aeroSpeedScale * (1.0f - groundBlend * 10.0f) * deltaTime;

		const float yawWeathervane = 2.0f;
		angularVelocity_.y += currentSideslip_ * yawWeathervane * aeroSpeedScale * (1.0f - groundBlend * 10.0f) * deltaTime;
	}

	// 空力ピッチモーメントは角加速度として直接加算
	angularVelocity_.x += aerodynamicPitchMoment * deltaTime;

	// 左右翼の揚力差による空気力学的ロールモーメント計算
	float asymRoll = airframe_.GetDamageModel().GetAsymmetricRollMoment();
	if (std::fabs(asymRoll) > 0.001f && speed > 5.0f) {
		float dynamicPress = 0.5f * CalculateAirDensity(position_.y) * speed * speed;
		float totalWingLift = dynamicPress * airframe_.GetWingArea() * std::fabs(CalculateLiftCoefficient(currentAoA_));
		float wingArm = 2.5f;
		float rollTorque = asymRoll * (totalWingLift * 0.5f) * wingArm;
		const float rollAlpha = rollTorque / (std::max)(1000.0f, inertia.z);
		angularVelocity_.z += rollAlpha * deltaTime;
	}

	// 極端な角速度スパイクに対する安全クランプ
	angularVelocity_.x = std::clamp(angularVelocity_.x, -8.0f, 8.0f);
	angularVelocity_.y = std::clamp(angularVelocity_.y, -6.0f, 6.0f);
	angularVelocity_.z = std::clamp(angularVelocity_.z, -10.0f, 10.0f);

	// =====================================================
	// 角速度から姿勢を更新
	// =====================================================
	float pitchAngle = angularVelocity_.x * deltaTime;
	float rollAngle  = angularVelocity_.z * deltaTime;
	float yawAngle   = angularVelocity_.y * deltaTime;

	MyMath::Vector3 right = GetRightDirection();
	MyMath::Vector3 up = GetUpDirection();
	MyMath::Vector3 forward = GetForwardDirection();

	MyMath::Quaternion qPitch = MakeAxisAngleQuat(right, pitchAngle);
	MyMath::Quaternion qYaw = MakeAxisAngleQuat(up, yawAngle);
	MyMath::Quaternion qRoll = MakeAxisAngleQuat(forward, rollAngle);

	MyMath::Quaternion combined = QuatMultiply(qRoll, QuatMultiply(qYaw, qPitch));
	orientation_ = NormalizeQuat(QuatMultiply(combined, orientation_));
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
