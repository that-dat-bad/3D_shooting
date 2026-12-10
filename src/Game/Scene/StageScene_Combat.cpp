#include "StageSceneInternal.h"
#include <cmath>

using namespace MyMath;
using namespace dawnEngine;

namespace {
	// 直交正規基底からクォータニオンを計算
	MyMath::Quaternion BasisToQuaternion(const MyMath::Vector3& r, const MyMath::Vector3& u, const MyMath::Vector3& f) {
		float tr = r.x + u.y + f.z;
		MyMath::Quaternion q{};
		if (tr > 0.0f) {
			float s = std::sqrt(tr + 1.0f) * 2.0f;
			q.w = 0.25f * s;
			q.x = (u.z - f.y) / s;
			q.y = (f.x - r.z) / s;
			q.z = (r.y - u.x) / s;
		} else if ((r.x > u.y) && (r.x > f.z)) {
			float s = std::sqrt(1.0f + r.x - u.y - f.z) * 2.0f;
			q.w = (u.z - f.y) / s;
			q.x = 0.25f * s;
			q.y = (r.y + u.x) / s;
			q.z = (f.x + r.z) / s;
		} else if (u.y > f.z) {
			float s = std::sqrt(1.0f + u.y - r.x - f.z) * 2.0f;
			q.w = (f.x - r.z) / s;
			q.x = (r.y + u.x) / s;
			q.y = 0.25f * s;
			q.z = (u.z + f.y) / s;
		} else {
			float s = std::sqrt(1.0f + f.z - r.x - u.y) * 2.0f;
			q.w = (r.y - u.x) / s;
			q.x = (f.x + r.z) / s;
			q.y = (u.z + f.y) / s;
			q.z = 0.25f * s;
		}
		float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
		if (len > 0.0001f) {
			float inv = 1.0f / len;
			q.x *= inv; q.y *= inv; q.z *= inv; q.w *= inv;
		}
		return q;
	}

	// 目標の前方ベクトルと基準上方向からクォータニオンを生成
	MyMath::Quaternion LookRotation(const MyMath::Vector3& forward, const MyMath::Vector3& desiredUp = { 0.0f, 1.0f, 0.0f }) {
		MyMath::Vector3 f = MyMath::Normalize(forward);
		MyMath::Vector3 upRef = desiredUp;
		if (std::fabs(MyMath::Dot(f, upRef)) > 0.99f) {
			upRef = { 0.0f, 0.0f, 1.0f };
		}
		// Right = desiredUp × forward
		MyMath::Vector3 r = MyMath::Normalize(MyMath::Cross(upRef, f));
		// Up = forward × Right
		MyMath::Vector3 u = MyMath::Cross(f, r);
		return BasisToQuaternion(r, u, f);
	}
}

void StageScene::TriggerGameOver() {
	if (isGameOver_ || isMissionCleared_) { return; }
	GameSound::GetInstance()->StopStageLoops();
	GameSound::GetInstance()->StopCombatBgm();
	isGameOver_ = true;
	isMissionFailed_ = true;
	gameOverTimer_ = 0.0f;
	playerHP_ = 0.0f;
	timeScale_ = 1.0f; // Ace Combat演出中は完全停止させず、燃え落ちる機体をフルスピードで追う
	ChangeEndSequenceState(std::make_unique<StageGameOverCriticalState>());
	endSeqTimer_ = 0.0f;
	gameOverBurnTimer_ = 0.0f;

	// 被弾・墜落ゲームオーバーを設定
	auto& res = GameResult::GetInstance();
	res.gameOverReason = GameOverReason::Destroyed;

	AsyncPreloadManager::GetInstance()->StartStagePreloadAsync();

	// テーマカラー赤反転
	hud_.SetWarningColorMode(true);

	// 初撃爆破エフェクト
	EffectManager::GetInstance()->EmitDestroyEffect(flightModel_.GetPosition());

	// ベイルアウト時：キャノピー吹き飛ばし＆射出座席の火花演出 (GPUパーティクル)
	if (isBailout_) {
		if (GPUParticleManager* gpu = GPUParticleManager::GetInstance(); gpu && gpu->IsInitialized()) {
			const Vector3 upDir = flightModel_.GetUpDirection();
			const Vector3 baseVel = flightModel_.GetVelocity();
			GpuParticleEmitDesc ejectDesc{};
			ejectDesc.origin = Add(flightModel_.GetPosition(), Multiply(1.5f, upDir));
			ejectDesc.randomPositionRange = 0.6f;
			ejectDesc.minVelocity = Add(Add(baseVel, Multiply(15.0f, upDir)), { -3.5f, -2.0f, -3.5f });
			ejectDesc.maxVelocity = Add(Add(baseVel, Multiply(25.0f, upDir)), {  3.5f,  4.0f,  3.5f });
			ejectDesc.acceleration = { 0.0f, -14.0f, 0.0f };
			ejectDesc.minColor = { 1.0f, 0.85f, 0.40f, 1.0f };
			ejectDesc.maxColor = { 1.0f, 0.95f, 0.70f, 1.0f };
			ejectDesc.minLifeTime = 0.7f;
			ejectDesc.maxLifeTime = 1.3f;
			ejectDesc.minScale = 0.20f;
			ejectDesc.maxScale = 0.45f;
			ejectDesc.endScale = 0.04f;
			ejectDesc.scaleEasing = 0.75f;
			ejectDesc.count = 28u;
			ejectDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kAdditive |
			                  GPUParticleFlags::kBlackbody | GPUParticleFlags::kStretched |
			                  GPUParticleFlags::kWorldUnitsPerSec;
			ejectDesc.shape = GPUParticleShape::SparkStreak;
			ejectDesc.drag = 0.6f;
			ejectDesc.stretchFactor = 0.07f;
			ejectDesc.minTemperature = 0.85f;
			ejectDesc.maxTemperature = 1.15f;
			ejectDesc.coolingRate = 0.55f;
			ejectDesc.emissiveIntensity = 2.0f;
			gpu->EnqueueRichEmit(ejectDesc);
		}
	}

	// カメラシェイクによる被弾・撃墜の強烈な物理的衝撃
	if (CameraManager::GetInstance()->GetActiveCamera()) {
		CameraManager::GetInstance()->GetActiveCamera()->Shake(1.2f, 4.0f);
	}

	// 機体を制御不能・オートパイロットバイパス状態へ
	player_.EnterAutopilot(true, true);

	// 墜落弾道速度の初期化
	Vector3 curVel = flightModel_.GetVelocity();
	float curSpeed = Length(curVel);
	Vector3 forward = flightModel_.GetForwardDirection();
	const bool onSurface = flightModel_.IsOnGround() || flightModel_.IsBellyOnGround() || flightModel_.GetCurrentGroundAgl() < 3.0f;
	if (onSurface) {
		gameOverVelocity_ = curVel;
		gameOverTumbleRate_ = { 0.0f, ((rand() % 2) == 0 ? 0.25f : -0.25f), 0.0f };
	} else {
		if (curSpeed < 40.0f) {
			gameOverVelocity_ = Add(Multiply(70.0f, forward), { 0.0f, -10.0f, 0.0f });
		} else {
			gameOverVelocity_ = curVel;
		}

		// エースコンバット風の制御不能きりもみ回転
		float rollDir = ((rand() % 2) == 0) ? 1.0f : -1.0f;
		float yawDir = ((rand() % 2) == 0) ? 1.0f : -1.0f;
		gameOverTumbleRate_.x = -1.1f - (rand() % 60) * 0.01f; // 機首下げピッチ
		gameOverTumbleRate_.y = yawDir * (0.8f + (rand() % 50) * 0.01f); // ヨー旋回
		gameOverTumbleRate_.z = rollDir * (4.2f + (rand() % 120) * 0.01f); // 激しい高速ロール
	}
}

void StageScene::TriggerTimeOver() {
	if (isGameOver_ || isMissionCleared_) { return; }
	GameSound::GetInstance()->StopStageLoops();
	GameSound::GetInstance()->StopCombatBgm();
	isGameOver_ = true;
	isMissionFailed_ = true;
	gameOverTimer_ = 0.0f;
	timeScale_ = 1.0f;
	ChangeEndSequenceState(std::make_unique<StageTimeOverAbortState>());
	endSeqTimer_ = 0.0f;

	// ゲームオーバーリザルトに時間切れ離脱要因を記録
	auto& res = GameResult::GetInstance();
	res.gameOverReason = GameOverReason::TimeOver;

	// 非同期プリロード開始
	AsyncPreloadManager::GetInstance()->StartStagePreloadAsync();

	// 爆発・破壊はさせず、無敵化＆G効果無効化＆オートパイロット離脱に移行
	player_.EnterAutopilot(true, true);

	// 離脱初期ベクトルを保持
	clearStartOrientation_ = flightModel_.GetOrientation();
	clearStartForward_ = flightModel_.GetForwardDirection();
	clearStartSpeed_ = (std::max)(flightModel_.GetSpeed(), 120.0f);

	Vector3 horiz = { clearStartForward_.x, 0.0f, clearStartForward_.z };
	if (Length(horiz) > 0.001f) {
		clearHorizontalDir_ = Normalize(horiz);
	} else {
		clearHorizontalDir_ = { 0.0f, 0.0f, 1.0f };
	}

	// HUDを警告色モードにしつつオフラインシャットダウン開始
	hud_.SetWarningColorMode(true);
	hud_.StartShutdown();
}

void StageScene::TriggerGameClear() {
	if (isMissionCleared_ || isGameOver_) { return; }
	GameSound::GetInstance()->StopStageLoops();
	GameSound::GetInstance()->StopCombatBgm();
	GameSound::GetInstance()->PlayMissionClear();
	isMissionCleared_ = true;
	ChangeEndSequenceState(std::make_unique<StageClearHudShutdownState>());
	endSeqTimer_ = 0.0f;

	// 無敵化・G効果無効化・オートパイロット移行
	player_.EnterAutopilot(true, true);

	// 離脱機動の初期状態を保持
	clearStartOrientation_ = flightModel_.GetOrientation();
	clearStartForward_ = flightModel_.GetForwardDirection();
	clearStartSpeed_ = (std::max)(flightModel_.GetSpeed(), 120.0f);

	Vector3 horiz = { clearStartForward_.x, 0.0f, clearStartForward_.z };
	if (Length(horiz) > 0.001f) {
		clearHorizontalDir_ = Normalize(horiz);
	} else {
		clearHorizontalDir_ = { 0.0f, 0.0f, 1.0f };
	}

	// HUDの順次シャットダウン開始
	hud_.StartShutdown();
}

// ============================================================
// PlayerCollisionBody のコールバック実装
// ============================================================
bool StageScene::PlayerCollisionBody::RefineCollision(const ICollisionBody3D* other) const {
	if (!scene_ || !other) {
		return false;
	}
	if (other->GetCollisionAttribute() & CollisionAttribute::kEnemyBullet) {
		const auto* bullet = dynamic_cast<const Bullet*>(other);
		if (!bullet) {
			return false;
		}
		return scene_->flightModel_.TestBulletSegmentHit(bullet->GetPrevPosition(), bullet->GetPosition());
	}
	return true;
}

void StageScene::PlayerCollisionBody::OnCollision(ICollisionBody3D* other) {
	if (!scene_ || scene_->isMissionFailed_ || scene_->isMissionCleared_) { return; }

	// EnemyBullet との衝突 → メッシュ部位＆内部貫通被弾処理
	if (other->GetCollisionAttribute() & CollisionAttribute::kEnemyBullet) {
		auto* bullet = dynamic_cast<Bullet*>(other);
		Vector3 hitPos = bullet ? bullet->GetPosition() : scene_->flightModel_.GetPosition();
		float damage = bullet ? bullet->GetDamage() : 10.0f;

		HitResult res = bullet
			? scene_->flightModel_.ProcessBulletSegmentHit(bullet->GetPrevPosition(), bullet->GetPosition(), damage, &hitPos)
			: scene_->flightModel_.ProcessBulletHit(hitPos, damage);
		if (!res.isValid()) {
			return;
		}

		EffectManager::GetInstance()->EmitHitEffect(hitPos);
		scene_->TriggerImpactFeedback(0.14f, 0.55f);

		// カメラシェイク
		if (CameraManager::GetInstance()->GetActiveCamera()) {
			CameraManager::GetInstance()->GetActiveCamera()->Shake(0.5f, 2.0f);
		}

		if (res.fireStarted) {
			EffectManager::GetInstance()->EmitDestroyEffect(hitPos);
		}

		// 致命的ダメージでゲームオーバー
		if (scene_->flightModel_.GetAirframe().IsDestroyed()) {
			scene_->TriggerGameOver();
		}
	}
	// Enemy との衝突 → 胴体に大ダメージ
	else if (other->GetCollisionAttribute() & CollisionAttribute::kEnemy) {
		scene_->flightModel_.GetDamageModel().ProcessHit(DamagePart::Fuse, 50.0f);
		EffectManager::GetInstance()->EmitHitEffect(scene_->flightModel_.GetPosition());

		// カメラシェイク
		if (CameraManager::GetInstance()->GetActiveCamera()) {
			CameraManager::GetInstance()->GetActiveCamera()->Shake(0.8f, 5.0f);
		}

		if (scene_->flightModel_.GetAirframe().IsDestroyed()) {
			scene_->TriggerGameOver();
		}
	}
}

void StageScene::TriggerImpactFeedback(float duration, float strength) {
	if (damageFlashTimer_ <= 0.0f) {
		damageFlashDuration_ = duration;
		damageFlashStrength_ = strength;
	} else {
		damageFlashDuration_ = (std::max)(damageFlashDuration_, duration);
		damageFlashStrength_ = (std::max)(damageFlashStrength_, strength);
	}
	damageFlashTimer_ = (std::max)(damageFlashTimer_, duration);
}

void StageScene::UpdateBreakSiteTrails(float deltaTime) {
	if (breakSiteTrails_.empty()) {
		return;
	}
	if (isGameOver_) {
		breakSiteTrails_.clear();
		return;
	}

	GPUParticleManager* gpu = GPUParticleManager::GetInstance();
	const bool gpuReady = (gpu && gpu->IsInitialized());
	const Vector3 acPos = flightModel_.GetPosition();
	const Vector3 acRight = flightModel_.GetRightDirection();
	const Vector3 acUp = flightModel_.GetUpDirection();
	const Vector3 acForward = flightModel_.GetForwardDirection();
	const Vector3 acVel = flightModel_.GetVelocity();

	for (auto it = breakSiteTrails_.begin(); it != breakSiteTrails_.end();) {
		it->remainingTime -= deltaTime;
		if (it->remainingTime <= 0.0f) {
			it = breakSiteTrails_.erase(it);
			continue;
		}

		it->emitAccum += deltaTime;
		if (it->emitAccum >= 0.035f && gpuReady) {
			it->emitAccum = 0.0f;
			const Vector3 worldOrigin = Add(
				acPos,
				Add(
					Add(Multiply(it->localOffset.x, acRight), Multiply(it->localOffset.y, acUp)),
					Multiply(it->localOffset.z, acForward)));

			const float ageSec = it->maxDuration - it->remainingTime;
			const float lifeRatio = std::clamp(it->remainingTime / (std::max)(0.01f, it->maxDuration), 0.0f, 1.0f);
			const Vector3 trailBaseVel = Add(Multiply(0.55f, acVel), Multiply(-8.0f, acForward));

			GpuParticleEmitDesc mist{};
			mist.origin = worldOrigin;
			mist.randomPositionRange = 0.16f;
			mist.minVelocity = Add(trailBaseVel, { -1.6f, -1.2f, -1.6f });
			mist.maxVelocity = Add(trailBaseVel, {  1.6f,  1.4f,  1.6f });
			if (it->isFuelMist) {
				mist.minColor = { 0.78f, 0.86f, 0.94f, 0.22f * lifeRatio };
				mist.maxColor = { 0.94f, 0.98f, 1.00f, 0.38f * lifeRatio };
				mist.minScale = 0.35f;
				mist.maxScale = 0.65f;
				mist.endScale = 2.40f;
				mist.count = 2u;
			} else {
				mist.minColor = { 0.74f, 0.78f, 0.84f, 0.16f * lifeRatio };
				mist.maxColor = { 0.88f, 0.92f, 0.96f, 0.28f * lifeRatio };
				mist.minScale = 0.24f;
				mist.maxScale = 0.45f;
				mist.endScale = 1.65f;
				mist.count = 1u;
			}
			mist.minLifeTime = 0.35f;
			mist.maxLifeTime = 0.75f;
			mist.scaleEasing = 0.55f;
			mist.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kCurlNoise |
			             GPUParticleFlags::kWakeInteract | GPUParticleFlags::kSoftParticle |
			             GPUParticleFlags::kWorldUnitsPerSec;
			mist.shape = GPUParticleShape::VaporMist;
			mist.drag = 2.2f;
			mist.curlStrength = 4.2f;
			mist.curlFrequency = 0.16f;
			mist.wakeSensitivity = 1.15f;
			mist.softDistance = 2.0f;
			gpu->EnqueueRichEmit(mist);

			if (ageSec < 0.85f) {
				GpuParticleEmitDesc stubSparks{};
				stubSparks.origin = worldOrigin;
				stubSparks.randomPositionRange = 0.14f;
				stubSparks.minVelocity = Add(Multiply(0.45f, acVel), Multiply(-10.0f, acForward));
				stubSparks.maxVelocity = Add(Multiply(0.55f, acVel), Multiply(-5.0f, acForward));
				stubSparks.acceleration = { 0.0f, -12.0f, 0.0f };
				stubSparks.minColor = { 1.0f, 0.72f, 0.28f, 0.95f };
				stubSparks.maxColor = { 1.0f, 0.95f, 0.65f, 1.00f };
				stubSparks.minLifeTime = 0.12f;
				stubSparks.maxLifeTime = 0.26f;
				stubSparks.minScale = 0.08f;
				stubSparks.maxScale = 0.16f;
				stubSparks.endScale = 0.02f;
				stubSparks.scaleEasing = 0.7f;
				stubSparks.count = 2u;
				stubSparks.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kAdditive |
				                   GPUParticleFlags::kBlackbody | GPUParticleFlags::kStretched |
				                   GPUParticleFlags::kWorldUnitsPerSec;
				stubSparks.shape = GPUParticleShape::SparkStreak;
				stubSparks.drag = 0.8f;
				stubSparks.stretchFactor = 0.05f;
				stubSparks.minTemperature = 0.85f;
				stubSparks.maxTemperature = 1.10f;
				stubSparks.coolingRate = 0.9f;
				stubSparks.emissiveIntensity = 1.85f;
				gpu->EnqueueRichEmit(stubSparks);
			}
		}

		++it;
	}
}

void StageScene::CheckPartDestructionEvents() {
	const auto& dm = flightModel_.GetDamageModel();
	constexpr int kMaxDebrisPerFrame = 10;
	int spawnedDebrisThisFrame = 0;
	bool emittedDestroyEffectThisFrame = false;
	const bool isFatalDestruction = isGameOver_ || flightModel_.GetAirframe().IsDestroyed();
	GPUParticleManager* gpu = GPUParticleManager::GetInstance();
	const bool gpuReady = (gpu && gpu->IsInitialized());
	DebrisManager* debrisMgr = DebrisManager::GetInstance();

	const Vector3 acPos = flightModel_.GetPosition();
	const Vector3 acRight = flightModel_.GetRightDirection();
	const Vector3 acUp = flightModel_.GetUpDirection();
	const Vector3 acForward = flightModel_.GetForwardDirection();
	const Vector3 baseVelocity = flightModel_.GetVelocity();

	auto registerBreakStubTrail = [&](const Vector3& worldPivot, float duration, bool isFuelMist) {
		const Vector3 rel = Subtract(worldPivot, acPos);
		BreakSiteTrail trail{};
		trail.localOffset = { Dot(rel, acRight), Dot(rel, acUp), Dot(rel, acForward) };
		trail.remainingTime = duration;
		trail.maxDuration = duration;
		trail.emitAccum = 0.035f;
		trail.isFuelMist = isFuelMist;
		if (breakSiteTrails_.size() >= 12) {
			breakSiteTrails_.erase(breakSiteTrails_.begin());
		}
		breakSiteTrails_.push_back(trail);
	};

	auto emitPartShearBurst = [&](const Vector3& origin, const Vector3& shearDir, bool isWingOrHeavy) {
		if (gpuReady) {
			// 1. 金属破断の瞬間フラッシュ
			GpuParticleEmitDesc flash{};
			flash.origin = origin;
			flash.randomPositionRange = 0.12f;
			flash.minVelocity = Multiply(0.5f, baseVelocity);
			flash.maxVelocity = Multiply(0.5f, baseVelocity);
			flash.minLifeTime = 0.045f;
			flash.maxLifeTime = 0.085f;
			flash.minScale = isWingOrHeavy ? 1.1f : 0.85f;
			flash.maxScale = isWingOrHeavy ? 1.65f : 1.25f;
			flash.endScale = 0.20f;
			flash.scaleEasing = 0.55f;
			flash.minColor = { 1.00f, 0.72f, 0.30f, 0.90f };
			flash.maxColor = { 1.00f, 0.95f, 0.70f, 1.00f };
			flash.count = 2u;
			flash.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kAdditive |
			              GPUParticleFlags::kSoftParticle | GPUParticleFlags::kWorldUnitsPerSec;
			flash.shape = GPUParticleShape::FlareCore;
			flash.drag = 2.0f;
			flash.softDistance = 1.5f;
			flash.emissiveIntensity = 2.6f;
			gpu->EnqueueRichEmit(flash);

			// 2. 黒体放射ストレッチ火花（地面バウンド付き）
			const Vector3 sparkBaseVel = Add(Multiply(0.45f, baseVelocity), Multiply(0.75f, shearDir));
			GpuParticleEmitDesc breakSparks{};
			breakSparks.origin = origin;
			breakSparks.randomPositionRange = 0.40f;
			breakSparks.minVelocity = Subtract(sparkBaseVel, { 3.5f, 3.5f, 3.5f });
			breakSparks.maxVelocity = Add(sparkBaseVel, { 3.5f, 3.5f, 3.5f });
			breakSparks.minLifeTime = 0.25f;
			breakSparks.maxLifeTime = 0.65f;
			breakSparks.minScale = 0.12f;
			breakSparks.maxScale = 0.28f;
			breakSparks.endScale = 0.03f;
			breakSparks.scaleEasing = 0.7f;
			breakSparks.minColor = { 1.0f, 0.72f, 0.25f, 0.95f };
			breakSparks.maxColor = { 1.0f, 0.95f, 0.55f, 1.00f };
			breakSparks.acceleration = { 0.0f, -16.0f, 0.0f };
			breakSparks.count = isWingOrHeavy ? 28u : 18u;
			breakSparks.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kAdditive |
			                    GPUParticleFlags::kBlackbody | GPUParticleFlags::kStretched |
			                    GPUParticleFlags::kFloorBounce | GPUParticleFlags::kSphereEmit |
			                    GPUParticleFlags::kWorldUnitsPerSec;
			breakSparks.shape = GPUParticleShape::SparkStreak;
			breakSparks.radialSpeedMin = 8.0f;
			breakSparks.radialSpeedMax = 26.0f;
			breakSparks.drag = 0.75f;
			breakSparks.stretchFactor = 0.06f;
			breakSparks.minTemperature = 0.85f;
			breakSparks.maxTemperature = 1.15f;
			breakSparks.coolingRate = 0.6f;
			breakSparks.floorY = flightModel_.GetGroundElevation();
			breakSparks.restitution = 0.45f;
			breakSparks.emissiveIntensity = 2.0f;
			gpu->EnqueueRichEmit(breakSparks);

			// 3. 太陽光を反射して舞うアルミ・外板リベット片
			const Vector3 scrapBaseVel = Add(Multiply(0.50f, baseVelocity), shearDir);
			GpuParticleEmitDesc scraps{};
			scraps.origin = origin;
			scraps.randomPositionRange = 0.45f;
			scraps.minVelocity = Subtract(scrapBaseVel, { 6.0f, 5.0f, 6.0f });
			scraps.maxVelocity = Add(scrapBaseVel, { 6.0f, 5.0f, 6.0f });
			scraps.acceleration = { 0.0f, -8.5f, 0.0f };
			scraps.minColor = { 0.72f, 0.78f, 0.86f, 0.90f };
			scraps.maxColor = { 0.96f, 0.98f, 1.00f, 1.00f };
			scraps.minLifeTime = 1.2f;
			scraps.maxLifeTime = 2.6f;
			scraps.minScale = 0.14f;
			scraps.maxScale = 0.34f;
			scraps.endScale = 0.10f;
			scraps.scaleEasing = 0.9f;
			scraps.minRotationSpeed = -16.0f;
			scraps.maxRotationSpeed = 16.0f;
			scraps.count = isWingOrHeavy ? 32u : 18u;
			scraps.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kCurlNoise |
			               GPUParticleFlags::kWakeInteract | GPUParticleFlags::kSphereEmit |
			               GPUParticleFlags::kWorldUnitsPerSec;
			scraps.shape = GPUParticleShape::ChaffFoil;
			scraps.radialSpeedMin = 4.0f;
			scraps.radialSpeedMax = 15.0f;
			scraps.drag = 2.2f;
			scraps.curlStrength = 6.0f;
			scraps.curlFrequency = 0.18f;
			scraps.emissiveIntensity = 1.35f;
			scraps.wakeSensitivity = 1.2f;
			gpu->EnqueueRichEmit(scraps);

			// 4. 油圧・翼面ベイパーパフ
			GpuParticleEmitDesc vapor{};
			vapor.origin = origin;
			vapor.randomPositionRange = 0.35f;
			vapor.minVelocity = Add(Multiply(0.55f, baseVelocity), { -3.0f, -2.0f, -3.0f });
			vapor.maxVelocity = Add(Multiply(0.55f, baseVelocity), {  3.0f,  2.5f,  3.0f });
			vapor.minColor = { 0.78f, 0.84f, 0.92f, 0.28f };
			vapor.maxColor = { 0.94f, 0.97f, 1.00f, 0.44f };
			vapor.minLifeTime = 0.45f;
			vapor.maxLifeTime = 0.95f;
			vapor.minScale = 0.55f;
			vapor.maxScale = 1.10f;
			vapor.endScale = 2.80f;
			vapor.scaleEasing = 0.55f;
			vapor.count = 10u;
			vapor.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kCurlNoise |
			              GPUParticleFlags::kWakeInteract | GPUParticleFlags::kSoftParticle |
			              GPUParticleFlags::kWorldUnitsPerSec;
			vapor.shape = GPUParticleShape::VaporMist;
			vapor.drag = 2.6f;
			vapor.curlStrength = 4.5f;
			vapor.curlFrequency = 0.15f;
			vapor.wakeSensitivity = 1.1f;
			vapor.softDistance = 2.2f;
			gpu->EnqueueRichEmit(vapor);

			// 5. 高エネルギー破断時の薄い圧力ショックリング
			if (isWingOrHeavy) {
				const float dirLen = Length(shearDir);
				const Vector3 ringAxis = (dirLen > 1e-4f) ? Multiply(1.0f / dirLen, shearDir) : acRight;
				GpuParticleEmitDesc ring{};
				ring.origin = origin;
				ring.minVelocity = Multiply(0.5f, baseVelocity);
				ring.maxVelocity = Multiply(0.5f, baseVelocity);
				ring.minColor = { 0.85f, 0.92f, 1.00f, 0.42f };
				ring.maxColor = { 1.00f, 0.96f, 0.88f, 0.58f };
				ring.minLifeTime = 0.16f;
				ring.maxLifeTime = 0.24f;
				ring.minScale = 0.40f;
				ring.maxScale = 0.55f;
				ring.endScale = 3.60f;
				ring.scaleEasing = 0.45f;
				ring.count = 2u;
				ring.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kAdditive |
				             GPUParticleFlags::kSoftParticle | GPUParticleFlags::kWorldUnitsPerSec;
				ring.shape = GPUParticleShape::ShockRing;
				ring.emitAxis = ringAxis;
				ring.softDistance = 2.0f;
				ring.emissiveIntensity = 1.45f;
				gpu->EnqueueRichEmit(ring);
			}
		}

		if (PointLight* pLight = Object3dCommon::GetInstance()->GetPointLightData()) {
			pLight->position = origin;
			pLight->color = { 1.0f, 0.65f, 0.22f, 1.0f };
			pLight->intensity = isWingOrHeavy ? 8.5f : 5.5f;
			pLight->radius = 18.0f;
			pLight->decay = 2.0f;
		}
	};

	Model* primaryModel = aircraftVisualModel_.GetPrimaryModel();

	// 1. ランディングギアの速度超過・過荷重着陸による各脚ごとの個別脱落
	const auto& airframe = flightModel_.GetAirframe();
	const bool noseJustBroken = airframe.IsGearLegBroken(GearLeg::Nose) && !aircraftVisualModel_.IsGearLegDetached(0);
	const bool mainLJustBroken = airframe.IsGearLegBroken(GearLeg::MainL) && !aircraftVisualModel_.IsGearLegDetached(1);
	const bool mainRJustBroken = airframe.IsGearLegBroken(GearLeg::MainR) && !aircraftVisualModel_.IsGearLegDetached(2);
	if (noseJustBroken || mainLJustBroken || mainRJustBroken) {
		bool anyGearSpawned = false;
		const bool nearGround = flightModel_.IsOnGround() || flightModel_.IsBellyOnGround() || (flightModel_.GetCurrentGroundAgl() < 4.0f);
		const float upVel = nearGround ? 1.5f : -4.5f;
		if (primaryModel && debrisMgr && spawnedDebrisThisFrame < kMaxDebrisPerFrame) {
			auto preBreakState = aircraftVisualModel_.GetControlSurfaceState();
			preBreakState.gear = airframe.GetGearPositionBeforeBreak();
			aircraftVisualModel_.ApplyBoneOverrides(primaryModel, preBreakState, false);

			DebrisSpawnOptions gearOpt{};
			gearOpt.lifetime = 8.0f;
			gearOpt.drag = 1.0f;
			gearOpt.spinMin = -9.0f;
			gearOpt.spinMax = 9.0f;
			gearOpt.randomVelocitySpread = 2.0f;
			gearOpt.emitSmoke = true;
			gearOpt.smokeDuration = 0.7f;
			gearOpt.lightSmoke = true;

			if (noseJustBroken && aircraftVisualModel_.IsPartVisible(DamagePart::Fuse) && spawnedDebrisThisFrame < kMaxDebrisPerFrame) {
				Vector3 worldPivot{};
				const Vector3 eject = Add(Multiply(-10.0f, acForward), Multiply(upVel, acUp));
				if (debrisMgr->SpawnDetachedPart(
						primaryModel,
						aircraftVisualModel_.GetPartWorldMatrix(DamagePart::Fuse),
						{ "Fuse" },
						{ "Bone_NoseGear_Strut", "Bone_NoseGear_Oleo", "Bone_NoseGear_Wheel" },
						{},
						baseVelocity,
						eject,
						gearOpt,
						&worldPivot)) {
					emitPartShearBurst(worldPivot, eject, false);
					registerBreakStubTrail(worldPivot, 1.8f, false);
					++spawnedDebrisThisFrame;
					anyGearSpawned = true;
				}
			}
			if (mainLJustBroken && aircraftVisualModel_.IsPartVisible(DamagePart::Wing_L) && spawnedDebrisThisFrame < kMaxDebrisPerFrame) {
				Vector3 worldPivot{};
				const Vector3 eject = Add(Add(Multiply(-10.0f, acForward), Multiply(upVel, acUp)), Multiply(-4.5f, acRight));
				if (debrisMgr->SpawnDetachedPart(
						primaryModel,
						aircraftVisualModel_.GetPartWorldMatrix(DamagePart::Wing_L),
						{ "Wing_L" },
						{ "Bone_MainGear_L_Strut", "Bone_MainGear_L_Oleo", "Bone_MainGear_L_WheelFork", "Bone_MainGear_L_Wheel", "Bone_MainGear_L_Door_Outer" },
						{},
						baseVelocity,
						eject,
						gearOpt,
						&worldPivot)) {
					emitPartShearBurst(worldPivot, eject, false);
					registerBreakStubTrail(worldPivot, 1.8f, false);
					++spawnedDebrisThisFrame;
					anyGearSpawned = true;
				}
			}
			if (mainRJustBroken && aircraftVisualModel_.IsPartVisible(DamagePart::Wing_R) && spawnedDebrisThisFrame < kMaxDebrisPerFrame) {
				Vector3 worldPivot{};
				const Vector3 eject = Add(Add(Multiply(-10.0f, acForward), Multiply(upVel, acUp)), Multiply(4.5f, acRight));
				if (debrisMgr->SpawnDetachedPart(
						primaryModel,
						aircraftVisualModel_.GetPartWorldMatrix(DamagePart::Wing_R),
						{ "Wing_R" },
						{ "Bone_MainGear_R_Strut", "Bone_MainGear_R_Oleo", "Bone_MainGear_R_WheelFork", "Bone_MainGear_R_Wheel", "Bone_MainGear_R_Door_Outer" },
						{},
						baseVelocity,
						eject,
						gearOpt,
						&worldPivot)) {
					emitPartShearBurst(worldPivot, eject, false);
					registerBreakStubTrail(worldPivot, 1.8f, false);
					++spawnedDebrisThisFrame;
					anyGearSpawned = true;
				}
			}
		}
		if (noseJustBroken)  { aircraftVisualModel_.SetGearLegDetached(0, true); }
		if (mainLJustBroken) { aircraftVisualModel_.SetGearLegDetached(1, true); }
		if (mainRJustBroken) { aircraftVisualModel_.SetGearLegDetached(2, true); }
		if (anyGearSpawned) {
			if (!nearGround) {
				flightModel_.AddAngularVelocityImpulse({ 0.14f, 0.0f, 0.06f });
			}
			GameSound::GetInstance()->PlayPartBreak(false);
			if (CameraManager::GetInstance()->GetActiveCamera()) {
				CameraManager::GetInstance()->GetActiveCamera()->Shake(0.28f, 0.65f);
			}
			TriggerImpactFeedback(0.24f, 0.90f);
			MissionManager::GetInstance().PushSystemLog("WRN", "LANDING GEAR SHEARED OFF", false);
		}
	}

	// 2. フラップの速度超過による脱落
	if (flightModel_.IsFlapDamaged() && !aircraftVisualModel_.AreFlapsDetached()) {
		bool anyFlapSpawned = false;
		if (primaryModel && debrisMgr && spawnedDebrisThisFrame < kMaxDebrisPerFrame) {
			auto preBreakState = aircraftVisualModel_.GetControlSurfaceState();
			preBreakState.flap = flightModel_.GetAirframe().GetFlapPositionBeforeBreak();
			aircraftVisualModel_.ApplyBoneOverrides(primaryModel, preBreakState, false);

			DebrisSpawnOptions flapOpt{};
			flapOpt.lifetime = 7.0f;
			flapOpt.drag = 1.45f;
			flapOpt.spinMin = -12.0f;
			flapOpt.spinMax = 12.0f;
			flapOpt.randomVelocitySpread = 2.0f;
			flapOpt.emitSmoke = true;
			flapOpt.smokeDuration = 0.55f;
			flapOpt.lightSmoke = true;

			if (aircraftVisualModel_.IsPartVisible(DamagePart::Wing_L) && spawnedDebrisThisFrame < kMaxDebrisPerFrame) {
				Vector3 worldPivot{};
				const Vector3 eject = Add(Add(Multiply(-14.0f, acForward), Multiply(-3.0f, acUp)), Multiply(-4.5f, acRight));
				if (debrisMgr->SpawnDetachedPart(
						primaryModel,
						aircraftVisualModel_.GetPartWorldMatrix(DamagePart::Wing_L),
						{ "Wing_L" },
						{ "Bone_Flap_L" },
						{},
						baseVelocity,
						eject,
						flapOpt,
						&worldPivot)) {
					emitPartShearBurst(worldPivot, eject, false);
					registerBreakStubTrail(worldPivot, 1.5f, false);
					++spawnedDebrisThisFrame;
					anyFlapSpawned = true;
				}
			}
			if (aircraftVisualModel_.IsPartVisible(DamagePart::Wing_R) && spawnedDebrisThisFrame < kMaxDebrisPerFrame) {
				Vector3 worldPivot{};
				const Vector3 eject = Add(Add(Multiply(-14.0f, acForward), Multiply(-3.0f, acUp)), Multiply(4.5f, acRight));
				if (debrisMgr->SpawnDetachedPart(
						primaryModel,
						aircraftVisualModel_.GetPartWorldMatrix(DamagePart::Wing_R),
						{ "Wing_R" },
						{ "Bone_Flap_R" },
						{},
						baseVelocity,
						eject,
						flapOpt,
						&worldPivot)) {
					emitPartShearBurst(worldPivot, eject, false);
					registerBreakStubTrail(worldPivot, 1.5f, false);
					++spawnedDebrisThisFrame;
					anyFlapSpawned = true;
				}
			}
		}
		if (anyFlapSpawned) {
			flightModel_.AddAngularVelocityImpulse({ 0.22f, 0.0f, 0.0f });
			GameSound::GetInstance()->PlayPartBreak(false);
			if (CameraManager::GetInstance()->GetActiveCamera()) {
				CameraManager::GetInstance()->GetActiveCamera()->Shake(0.22f, 0.45f);
			}
			TriggerImpactFeedback(0.20f, 0.75f);
			MissionManager::GetInstance().PushSystemLog("WRN", "FLAPS TORN OFF [OVERSPEED]", false);
		}
		aircraftVisualModel_.SetFlapsDetached(true);
	}

	// 3. 左右エルロン単独破壊時の脱落
	for (bool isLeft : { true, false }) {
		const DamagePart aileronPart = isLeft ? DamagePart::Aileron_L : DamagePart::Aileron_R;
		const DamagePart parentWingPart = isLeft ? DamagePart::Wing1_L : DamagePart::Wing1_R;
		if (dm.IsPartDestroyed(aileronPart) && !aircraftVisualModel_.IsAileronDetached(isLeft)) {
			if (aircraftVisualModel_.IsPartVisible(parentWingPart) && primaryModel && debrisMgr && spawnedDebrisThisFrame < kMaxDebrisPerFrame) {
				aircraftVisualModel_.ApplyBoneOverrides(primaryModel, aircraftVisualModel_.GetControlSurfaceState(), false);
				DebrisSpawnOptions aileronOpt{};
				aileronOpt.lifetime = 7.0f;
				aileronOpt.drag = 1.45f;
				aileronOpt.spinMin = -12.0f;
				aileronOpt.spinMax = 12.0f;
				aileronOpt.randomVelocitySpread = 2.0f;
				aileronOpt.emitSmoke = true;
				aileronOpt.smokeDuration = 0.55f;
				aileronOpt.lightSmoke = true;

				Vector3 worldPivot{};
				const float sideSign = isLeft ? -1.0f : 1.0f;
				const Vector3 eject = Add(Add(Multiply(-12.0f, acForward), Multiply(2.0f, acUp)), Multiply(6.5f * sideSign, acRight));
				if (debrisMgr->SpawnDetachedPart(
						primaryModel,
						aircraftVisualModel_.GetPartWorldMatrix(parentWingPart),
						{ isLeft ? "Wing1_L" : "Wing1_R" },
						{ isLeft ? "Bone_Aileron_L" : "Bone_Aileron_R" },
						{},
						baseVelocity,
						eject,
						aileronOpt,
						&worldPivot)) {
					emitPartShearBurst(worldPivot, eject, false);
					registerBreakStubTrail(worldPivot, 1.4f, false);
					flightModel_.AddAngularVelocityImpulse({ 0.0f, 0.0f, isLeft ? 0.25f : -0.25f });
					GameSound::GetInstance()->PlayPartBreak(false);
					if (CameraManager::GetInstance()->GetActiveCamera()) {
						CameraManager::GetInstance()->GetActiveCamera()->Shake(0.18f, 0.35f);
					}
					TriggerImpactFeedback(0.16f, 0.65f);
					MissionManager::GetInstance().PushSystemLog("WRN", isLeft ? "PORT AILERON LOST" : "STBD AILERON LOST", false);
					++spawnedDebrisThisFrame;
				}
			}
			aircraftVisualModel_.SetAileronDetached(isLeft, true);
		}
	}

	// 4. 翼端・主翼・尾翼・動翼などの部位破壊イベント
	const auto detachedBones = aircraftVisualModel_.GetDetachedBoneNames();
	for (int i = 0; i < DamageModel::kPartCount; ++i) {
		DamagePart part = static_cast<DamagePart>(i);

		if (dm.IsPartDestroyed(part) && aircraftVisualModel_.IsPartVisible(part)) {
			// ビジュアル側を非表示化
			aircraftVisualModel_.SetPartVisible(part, false);

			const Matrix4x4 partWorldMatrix = aircraftVisualModel_.GetPartWorldMatrix(part);
			Vector3 fxPos = aircraftVisualModel_.GetPartWorldPosition(part);

			const bool isWingTip = (part == DamagePart::Wing2_L || part == DamagePart::Wing2_R);
			const bool isControlSurface = (part == DamagePart::Rudder || part == DamagePart::Elevator0 || part == DamagePart::Elevator1);
			const bool isLeftSide = (part == DamagePart::Wing_L || part == DamagePart::Wing1_L || part == DamagePart::Wing2_L || part == DamagePart::Elevator0);
			const bool isRightSide = (part == DamagePart::Wing_R || part == DamagePart::Wing1_R || part == DamagePart::Wing2_R || part == DamagePart::Elevator1);

			Vector3 ejectForce = Multiply(-8.0f, acForward);
			if (isLeftSide) {
				ejectForce = Add(ejectForce, Multiply(-8.5f, acRight));
			} else if (isRightSide) {
				ejectForce = Add(ejectForce, Multiply(8.5f, acRight));
			}
			if (isWingTip || isControlSurface) {
				ejectForce = Add(ejectForce, Multiply(3.5f, acUp));
				if (isControlSurface) {
					ejectForce = Add(ejectForce, Multiply(-3.0f, acForward));
				}
			} else {
				ejectForce = Add(ejectForce, Multiply(2.0f, acUp));
			}

			DebrisSpawnOptions partOpt{};
			if (isWingTip) {
				partOpt.lifetime = 8.0f;
				partOpt.drag = 1.0f;
				partOpt.spinMin = -10.0f;
				partOpt.spinMax = 10.0f;
				partOpt.randomVelocitySpread = 2.5f;
				partOpt.emitSmoke = true;
				partOpt.smokeDuration = 1.5f;
				partOpt.lightSmoke = true;
			} else if (isControlSurface) {
				partOpt.lifetime = 7.5f;
				partOpt.drag = 1.1f;
				partOpt.spinMin = -10.0f;
				partOpt.spinMax = 10.0f;
				partOpt.randomVelocitySpread = 2.5f;
				partOpt.emitSmoke = true;
				partOpt.smokeDuration = 1.5f;
				partOpt.lightSmoke = true;
			} else {
				partOpt.lifetime = 6.5f;
				partOpt.drag = 0.65f;
				partOpt.spinMin = -6.0f;
				partOpt.spinMax = 6.0f;
				partOpt.randomVelocitySpread = 3.0f;
				partOpt.emitSmoke = true;
				partOpt.smokeDuration = 6.0f;
				partOpt.lightSmoke = false;
			}

			// 切断破片を生成しワールドへ放出（CPUベイク＋重心中心化）
			if (spawnedDebrisThisFrame < kMaxDebrisPerFrame && debrisMgr) {
				Model* partModel = aircraftVisualModel_.GetPartModel(part);
				std::vector<std::string> nodeNames = aircraftVisualModel_.GetPartNodeNames(part);
				if (partModel && !nodeNames.empty()) {
					aircraftVisualModel_.ApplyBoneOverrides(partModel, aircraftVisualModel_.GetControlSurfaceState(), false);
					Vector3 worldPivot{};
					if (debrisMgr->SpawnDetachedPart(
							partModel,
							partWorldMatrix,
							nodeNames,
							{},
							detachedBones,
							baseVelocity,
							ejectForce,
							partOpt,
							&worldPivot)) {
						fxPos = worldPivot;
						++spawnedDebrisThisFrame;
					}
				}
			}

			// 切断面からの破片発煙・火花・金属片・衝撃・オーディオ演出
			if (isWingTip) {
				const bool isLeftTip = (part == DamagePart::Wing2_L);
				emitPartShearBurst(fxPos, ejectForce, true);
				registerBreakStubTrail(fxPos, 4.5f, true);
				flightModel_.AddAngularVelocityImpulse({ 0.08f, isLeftTip ? -0.12f : 0.12f, isLeftTip ? 0.55f : -0.55f });
				GameSound::GetInstance()->PlayPartBreak(true);
				if (CameraManager::GetInstance()->GetActiveCamera()) {
					CameraManager::GetInstance()->GetActiveCamera()->Shake(0.30f, 0.70f);
				}
				TriggerImpactFeedback(0.28f, 1.00f);
				MissionManager::GetInstance().PushSystemLog("ALR", isLeftTip ? "PORT WINGTIP SHEARED OFF" : "STBD WINGTIP SHEARED OFF", false);
			} else if (isControlSurface) {
				emitPartShearBurst(fxPos, ejectForce, false);
				registerBreakStubTrail(fxPos, 1.6f, false);
				GameSound::GetInstance()->PlayPartBreak(false);
				if (CameraManager::GetInstance()->GetActiveCamera()) {
					CameraManager::GetInstance()->GetActiveCamera()->Shake(0.22f, 0.45f);
				}
				TriggerImpactFeedback(0.20f, 0.75f);
				const char* msg = (part == DamagePart::Rudder) ? "RUDDER SHEARED OFF"
					: ((part == DamagePart::Elevator0) ? "PORT ELEVATOR LOST" : "STBD ELEVATOR LOST");
				MissionManager::GetInstance().PushSystemLog("ALR", msg, false);
			} else {
				const bool isMajorPart = (part == DamagePart::Wing_L || part == DamagePart::Wing1_L ||
					part == DamagePart::Wing_R || part == DamagePart::Wing1_R || part == DamagePart::Tail);
				emitPartShearBurst(fxPos, ejectForce, true);
				if (isMajorPart) {
					registerBreakStubTrail(fxPos, 5.0f, true);
					if (isLeftSide || isRightSide) {
						flightModel_.AddAngularVelocityImpulse({ 0.14f, isLeftSide ? -0.22f : 0.22f, isLeftSide ? 0.85f : -0.85f });
					} else if (part == DamagePart::Tail) {
						flightModel_.AddAngularVelocityImpulse({ 0.70f, 0.20f, 0.0f });
					}
					GameSound::GetInstance()->PlayPartBreak(true);
					if (CameraManager::GetInstance()->GetActiveCamera()) {
						CameraManager::GetInstance()->GetActiveCamera()->Shake(0.45f, 1.15f);
					}
					TriggerImpactFeedback(0.36f, 1.25f);
					const char* msg = isLeftSide ? "PORT WING STRUCTURAL FAILURE"
						: (isRightSide ? "STBD WING STRUCTURAL FAILURE" : "EMPENNAGE STRUCTURAL FAILURE");
					MissionManager::GetInstance().PushSystemLog("ALR", msg, false);
				}
				if (!isFatalDestruction && !emittedDestroyEffectThisFrame) {
					if (EffectManager::GetInstance()) {
						EffectManager::GetInstance()->EmitDestroyEffect(fxPos);
					}
					emittedDestroyEffectThisFrame = true;
				}
			}
		}
	}

	// エンジン損傷時のプロペラ回転制御
	if (dm.IsPartDestroyed(DamagePart::Engine1) || dm.GetPartState(DamagePart::Engine1).HasFlag(PartStatus::Damaged)) {
		float powerFactor = dm.GetEnginePowerFactor();
		aircraftVisualModel_.SetPropellerRpm(2000.0f * powerFactor);
	}
}

void StageScene::ChangeEndSequenceState(std::unique_ptr<IStageEndSequenceState> nextState) {
	if (!nextState) {
		return;
	}
	if (isUpdatingEndSequence_) {
		pendingEndSequenceState_ = std::move(nextState);
		return;
	}
	ApplyEndSequenceStateChange(std::move(nextState));
}

void StageScene::ApplyEndSequenceStateChange(std::unique_ptr<IStageEndSequenceState> nextState) {
	if (endSequenceState_) {
		endSequenceState_->OnExit(*this);
	}
	endSequenceState_ = std::move(nextState);
	if (endSequenceState_) {
		endSequenceState_->OnEnter(*this);
	}
}

void StageScene::DrawEndSeqSolidRect(const Vector2& pos, const Vector2& size, const Vector4& color, BlendMode blend) {
	if (!seqOverlaySprite_) return;
	seqOverlaySprite_->SetBlendMode(blend);
	seqOverlaySprite_->SetPosition(pos);
	seqOverlaySprite_->SetAnchorPoint({ 0.0f, 0.0f });
	seqOverlaySprite_->SetSize(size);
	seqOverlaySprite_->SetRotation(0.0f);
	seqOverlaySprite_->SetColor(color);
	seqOverlaySprite_->Update();
	seqOverlaySprite_->Draw();
}

void StageScene::DrawEndSeqHollowBorder(const Vector2& pos, const Vector2& size, const Vector4& color, float thickness) {
	DrawEndSeqSolidRect(pos, { size.x, thickness }, color);
	DrawEndSeqSolidRect({ pos.x, pos.y + size.y - thickness }, { size.x, thickness }, color);
	DrawEndSeqSolidRect(pos, { thickness, size.y }, color);
	DrawEndSeqSolidRect({ pos.x + size.x - thickness, pos.y }, { thickness, size.y }, color);
}

// ============================================================
// StageEndNoneState
// ============================================================
void StageEndNoneState::Update(StageScene& scene, float dt) {
	(void)dt;
	scene.timeScale_ = 1.0f;
}

void StageEndNoneState::DrawUI(StageScene& scene) {
	(void)scene;
}

// ============================================================
// StageGameOverBaseState (墜落物理・炎上トレイル・途絶UI共有)
// ============================================================
void StageGameOverBaseState::UpdateCrashPhysicsAndEffects(StageScene& scene, float dt) {
	scene.endSeqTimer_ += dt;
	scene.timeScale_ = 1.0f; // 物理更新と炎・煙の動きを止めずに実時間でシミュレーション

	// 1. 落下重力と空気抵抗による弾道計算
	scene.gameOverVelocity_.y -= 9.81f * 1.5f * dt;
	scene.gameOverVelocity_.x *= (1.0f - 0.15f * dt);
	scene.gameOverVelocity_.z *= (1.0f - 0.15f * dt);

	Vector3 curPos = scene.flightModel_.GetPosition();
	Vector3 newPos = Add(curPos, Multiply(dt, scene.gameOverVelocity_));
	const GroundSurfaceSample crashSurface = scene.flightModel_.QueryGroundAt(newPos.x, newPos.z);
	const float crashFloorY = crashSurface.heightY + 0.95f;
	const bool hitCrashGround = (newPos.y <= crashFloorY);
	if (hitCrashGround) {
		newPos.y = crashFloorY;
		if (scene.gameOverVelocity_.y < 0.0f) {
			scene.gameOverVelocity_.y = 0.0f;
		}
		const float slideDecay = std::exp(-2.2f * dt);
		scene.gameOverVelocity_.x *= slideDecay;
		scene.gameOverVelocity_.z *= slideDecay;
		const float tumbleDecay = std::exp(-3.5f * dt);
		scene.gameOverTumbleRate_.x *= tumbleDecay;
		scene.gameOverTumbleRate_.y *= tumbleDecay;
		scene.gameOverTumbleRate_.z *= tumbleDecay;
	}
	scene.flightModel_.SetPosition(newPos);
	scene.flightModel_.SetVelocity(scene.gameOverVelocity_);

	// 2. きりもみ回転クォータニオン更新
	Vector3 right = scene.flightModel_.GetRightDirection();
	Vector3 up = scene.flightModel_.GetUpDirection();
	Vector3 forward = scene.flightModel_.GetForwardDirection();

	float pitchAngle = scene.gameOverTumbleRate_.x * dt;
	float yawAngle   = scene.gameOverTumbleRate_.y * dt;
	float rollAngle  = scene.gameOverTumbleRate_.z * dt;

	auto makeRot = [](const Vector3& axis, float angle) -> Quaternion {
		float half = angle * 0.5f;
		float s = std::sin(half);
		float c = std::cos(half);
		return { axis.x * s, axis.y * s, axis.z * s, c };
	};
	auto qMul = [](const Quaternion& a, const Quaternion& b) -> Quaternion {
		return {
			a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
			a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
			a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
			a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
		};
	};

	Quaternion qP = makeRot(right, pitchAngle);
	Quaternion qY = makeRot(up, yawAngle);
	Quaternion qR = makeRot(forward, rollAngle);
	Quaternion comb = qMul(qR, qMul(qY, qP));
	scene.flightModel_.SetOrientation(qMul(comb, scene.flightModel_.GetOrientation()));

	// 3. 機体からの激しい火炎・濃密黒煙・火花トレイルの連続放出 (GPUパーティクル)
	scene.gameOverBurnTimer_ += dt;
	if (scene.gameOverBurnTimer_ >= 0.033f) {
		scene.gameOverBurnTimer_ = 0.0f;
		Vector3 planePos = scene.flightModel_.GetPosition();
		Vector3 planeFwd = scene.flightModel_.GetForwardDirection();
		Vector3 planeRight = scene.flightModel_.GetRightDirection();

		// 炎の発生点: エンジン排気部および被弾した主翼付け根
		Vector3 firePos1 = Add(planePos, Multiply(-3.5f, planeFwd));
		Vector3 firePos2 = Add(Add(planePos, Multiply(-1.2f, planeFwd)), Multiply(1.8f, planeRight));

		if (GPUParticleManager* gpu = GPUParticleManager::GetInstance(); gpu && gpu->IsInitialized()) {
			const Vector3 trailBaseVel = Add(Multiply(0.15f, scene.gameOverVelocity_), Multiply(-6.0f, planeFwd));

			// A. 黒体放射火炎コア
			GpuParticleEmitDesc fireDesc{};
			fireDesc.randomPositionRange = 0.9f;
			fireDesc.minVelocity = Add(trailBaseVel, { -2.5f, 0.5f, -2.5f });
			fireDesc.maxVelocity = Add(trailBaseVel, {  2.5f, 4.0f,  2.5f });
			fireDesc.acceleration = { 0.0f, 3.5f, 0.0f };
			fireDesc.minLifeTime = 0.28f;
			fireDesc.maxLifeTime = 0.52f;
			fireDesc.minScale = 2.6f;
			fireDesc.maxScale = 4.6f;
			fireDesc.endScale = 8.5f;
			fireDesc.scaleEasing = 0.45f;
			fireDesc.minRotation = 0.0f;
			fireDesc.maxRotation = 6.283185f;
			fireDesc.minRotationSpeed = -2.0f;
			fireDesc.maxRotationSpeed = 2.0f;
			fireDesc.minColor = { 1.0f, 0.45f, 0.08f, 0.72f };
			fireDesc.maxColor = { 1.0f, 0.92f, 0.35f, 0.92f };
			fireDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kAdditive |
			                 GPUParticleFlags::kBlackbody | GPUParticleFlags::kCurlNoise |
			                 GPUParticleFlags::kSoftParticle | GPUParticleFlags::kWorldUnitsPerSec;
			fireDesc.shape = GPUParticleShape::SmokeCloud;
			fireDesc.drag = 2.2f;
			fireDesc.curlStrength = 6.0f;
			fireDesc.curlFrequency = 0.11f;
			fireDesc.minTemperature = 0.85f;
			fireDesc.maxTemperature = 1.15f;
			fireDesc.coolingRate = 1.4f;
			fireDesc.emissiveIntensity = 1.75f;
			fireDesc.softDistance = 3.5f;

			fireDesc.origin = firePos1;
			fireDesc.count = 4u;
			gpu->EnqueueRichEmit(fireDesc);

			fireDesc.origin = firePos2;
			fireDesc.count = 3u;
			gpu->EnqueueRichEmit(fireDesc);

			// B. カールノイズ濃密黒煙トレイル
			GpuParticleEmitDesc smokeDesc{};
			smokeDesc.randomPositionRange = 1.2f;
			smokeDesc.minVelocity = Add(trailBaseVel, { -2.2f, 1.0f, -2.2f });
			smokeDesc.maxVelocity = Add(trailBaseVel, {  2.2f, 3.8f,  2.2f });
			smokeDesc.acceleration = { 0.0f, 2.2f, 0.0f };
			smokeDesc.minLifeTime = 1.35f;
			smokeDesc.maxLifeTime = 2.25f;
			smokeDesc.minScale = 3.2f;
			smokeDesc.maxScale = 5.6f;
			smokeDesc.endScale = 13.5f;
			smokeDesc.scaleEasing = 0.45f;
			smokeDesc.minRotation = 0.0f;
			smokeDesc.maxRotation = 6.283185f;
			smokeDesc.minRotationSpeed = -0.8f;
			smokeDesc.maxRotationSpeed = 0.8f;
			smokeDesc.minColor = { 0.06f, 0.06f, 0.07f, 0.55f };
			smokeDesc.maxColor = { 0.16f, 0.14f, 0.14f, 0.78f };
			smokeDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kCurlNoise |
			                  GPUParticleFlags::kSoftParticle | GPUParticleFlags::kWorldUnitsPerSec;
			smokeDesc.shape = GPUParticleShape::SmokeCloud;
			smokeDesc.drag = 1.4f;
			smokeDesc.curlStrength = 7.5f;
			smokeDesc.curlFrequency = 0.08f;
			smokeDesc.emissiveIntensity = 1.0f;
			smokeDesc.softDistance = 4.5f;

			smokeDesc.origin = firePos1;
			smokeDesc.count = 4u;
			gpu->EnqueueRichEmit(smokeDesc);

			smokeDesc.origin = firePos2;
			smokeDesc.count = 2u;
			gpu->EnqueueRichEmit(smokeDesc);

			// C. 飛散する火の粉・燃焼スパーク（地形バウンド対応）
			const Vector3 sparkBaseVel = Add(Multiply(0.35f, scene.gameOverVelocity_), Multiply(-14.0f, planeFwd));
			GpuParticleEmitDesc sparkDesc{};
			sparkDesc.randomPositionRange = 0.8f;
			sparkDesc.minVelocity = Add(sparkBaseVel, { -8.0f, -4.0f, -8.0f });
			sparkDesc.maxVelocity = Add(sparkBaseVel, {  8.0f, 10.0f,  8.0f });
			sparkDesc.acceleration = { 0.0f, -18.0f, 0.0f };
			sparkDesc.minLifeTime = 0.35f;
			sparkDesc.maxLifeTime = 0.75f;
			sparkDesc.minScale = 0.16f;
			sparkDesc.maxScale = 0.36f;
			sparkDesc.endScale = 0.04f;
			sparkDesc.scaleEasing = 0.75f;
			sparkDesc.minColor = { 1.0f, 0.68f, 0.18f, 0.95f };
			sparkDesc.maxColor = { 1.0f, 0.96f, 0.48f, 1.00f };
			sparkDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kAdditive |
			                  GPUParticleFlags::kBlackbody | GPUParticleFlags::kStretched |
			                  GPUParticleFlags::kFloorBounce | GPUParticleFlags::kWorldUnitsPerSec;
			sparkDesc.shape = GPUParticleShape::SparkStreak;
			sparkDesc.drag = 0.4f;
			sparkDesc.stretchFactor = 0.065f;
			sparkDesc.minTemperature = 0.82f;
			sparkDesc.maxTemperature = 1.12f;
			sparkDesc.coolingRate = 0.7f;
			sparkDesc.floorY = crashFloorY;
			sparkDesc.useCustomFloorY = true;
			sparkDesc.restitution = 0.45f;
			sparkDesc.emissiveIntensity = 1.9f;

			sparkDesc.origin = firePos1;
			sparkDesc.count = 6u;
			gpu->EnqueueRichEmit(sparkDesc);

			sparkDesc.origin = firePos2;
			sparkDesc.count = 4u;
			gpu->EnqueueRichEmit(sparkDesc);
		}

		// 炎の動的ライト
		PointLight* pLight = Object3dCommon::GetInstance()->GetPointLightData();
		if (pLight) {
			pLight->position = firePos1;
			pLight->color = { 1.0f, 0.55f, 0.12f, 1.0f };
			pLight->intensity = 14.0f + 5.0f * std::sin(scene.endSeqTimer_ * 30.0f);
			pLight->radius = 120.0f;
			pLight->decay = 2.0f;
		}
	}
}

void StageGameOverBaseState::DrawSignalLostOverlay(StageScene& scene, float degradeT, int sigPct) {
	float screenW = static_cast<float>(WinApp::kClientWidth);
	float screenH = static_cast<float>(WinApp::kClientHeight);
	float cardAlpha = std::clamp(degradeT / 0.20f, 0.0f, 1.0f);

	// 画面水平ジッター
	float jitterX = std::sin(scene.endSeqTimer_ * 110.0f) * (3.0f + 18.0f * degradeT);
	if (std::fmod(scene.endSeqTimer_, 0.09f) < (0.02f + 0.04f * degradeT)) {
		jitterX += ((std::rand() % 24) - 12) * degradeT;
	}

	// 赤黒ノイズベール
	scene.DrawEndSeqSolidRect({ 0.0f, 0.0f }, { screenW, screenH }, { 0.12f, 0.01f, 0.01f, (0.05f + 0.40f * degradeT) * cardAlpha });

	// 走査線インターレースグリッチ
	float glitchOffset1 = std::fmod(scene.endSeqTimer_ * 950.0f, screenH);
	scene.DrawEndSeqSolidRect({ 0.0f, glitchOffset1 }, { screenW, 22.0f }, { 0.95f, 0.95f, 1.0f, (0.08f + 0.32f * degradeT) }, BlendMode::kAdd);
	float glitchOffset2 = std::fmod(scene.endSeqTimer_ * 1400.0f + 240.0f, screenH);
	scene.DrawEndSeqSolidRect({ 0.0f, glitchOffset2 }, { screenW, 44.0f }, { 1.0f, 0.15f, 0.15f, (0.10f + 0.35f * degradeT) }, BlendMode::kAdd);
	float glitchOffset3 = std::fmod(scene.endSeqTimer_ * 600.0f + 480.0f, screenH);
	scene.DrawEndSeqSolidRect({ 0.0f, glitchOffset3 }, { screenW, 10.0f }, { 0.2f, 0.8f, 1.0f, (0.08f + 0.25f * degradeT) }, BlendMode::kAdd);

	// 中央警告カード
	float cardW = 780.0f;
	float cardH = 165.0f;
	float cardX = (screenW - cardW) * 0.5f + jitterX;
	float cardY = (screenH - cardH) * 0.5f;

	// カード背景と赤枠
	scene.DrawEndSeqSolidRect({ cardX, cardY }, { cardW, cardH }, { 0.08f, 0.01f, 0.01f, 0.94f * cardAlpha });
	scene.DrawEndSeqHollowBorder({ cardX, cardY }, { cardW, cardH }, { 1.0f, 0.25f, 0.20f, 0.95f * cardAlpha }, 2.5f);
	scene.DrawEndSeqSolidRect({ cardX, cardY }, { cardW, 4.0f }, { 1.0f, 0.40f, 0.40f, 1.0f * cardAlpha });

	if (sigPct > 0) {
		// シグナル減衰中
		float pulse = (0.7f + 0.3f * std::sin(scene.endSeqTimer_ * 25.0f)) * cardAlpha;
		TextRenderer::GetInstance()->Print(
			"HackGen",
			"// TELEMETRY LINK CRITICAL // (通信減衰中)",
			screenW * 0.5f + jitterX,
			cardY + 18.0f,
			34.0f,
			{ 1.0f, 0.65f, 0.20f, pulse },
			{ 0.5f, 0.0f }
		);

		// シグナルバー表示
		int barTotal = 16;
		int barFilled = (sigPct * barTotal) / 100;
		std::string barStr = "[" + std::string(barFilled, '#') + std::string(barTotal - barFilled, '.') + "]";
		char buf[128];
		snprintf(buf, sizeof(buf), "SIGNAL STRENGTH: %s %d%%", barStr.c_str(), sigPct);
		TextRenderer::GetInstance()->Print(
			"HackGen",
			buf,
			screenW * 0.5f + jitterX,
			cardY + 68.0f,
			22.0f,
			{ 1.0f, 0.85f, 0.85f, 0.95f * cardAlpha },
			{ 0.5f, 0.0f }
		);

		char lossBuf[128];
		float lossPct = 100.0f - sigPct * 2.0f;
		if (lossPct < 0.0f) lossPct = 0.0f;
		if (lossPct > 99.9f) lossPct = 99.9f;
		snprintf(lossBuf, sizeof(lossBuf), "PACKET LOSS: %.1f%% // RF CARRIER DRIFTING // RETRY LINK...", lossPct);
		TextRenderer::GetInstance()->Print(
			"HackGen",
			lossBuf,
			screenW * 0.5f + jitterX,
			cardY + 112.0f,
			14.0f,
			{ 0.95f, 0.45f, 0.40f, 0.90f * cardAlpha },
			{ 0.5f, 0.0f }
		);
	} else {
		// 完全途絶
		float signalPulse = (0.7f + 0.3f * std::sin(scene.endSeqTimer_ * 30.0f)) * cardAlpha;
		const char* signalLostTitle = (std::fmod(scene.endSeqTimer_, 0.12f) < 0.03f) ? "S!GN#L L0ST // ERR" : "// SIGNAL LOST // (通信途絶)";

		// RGBスプリット
		TextRenderer::GetInstance()->Print(
			"HackGen",
			signalLostTitle,
			screenW * 0.5f + jitterX + 4.0f,
			cardY + 20.0f,
			44.0f,
			{ 0.10f, 0.85f, 1.0f, signalPulse * 0.6f },
			{ 0.5f, 0.0f }
		);
		TextRenderer::GetInstance()->Print(
			"HackGen",
			signalLostTitle,
			screenW * 0.5f + jitterX - 4.0f,
			cardY + 20.0f,
			44.0f,
			{ 1.0f, 0.15f, 0.15f, signalPulse * 0.8f },
			{ 0.5f, 0.0f }
		);
		TextRenderer::GetInstance()->Print(
			"HackGen",
			signalLostTitle,
			screenW * 0.5f + jitterX,
			cardY + 20.0f,
			44.0f,
			{ 1.0f, 0.95f, 0.95f, signalPulse },
			{ 0.5f, 0.0f }
		);

		TextRenderer::GetInstance()->Print(
			"HackGen",
			"NO CARRIER DETECTED // CONNECTION DROPPED",
			screenW * 0.5f + jitterX,
			cardY + 76.0f,
			22.0f,
			{ 1.0f, 0.85f, 0.85f, 0.95f * cardAlpha },
			{ 0.5f, 0.0f }
		);

		TextRenderer::GetInstance()->Print(
			"HackGen",
			"CARRIER FREQUENCY TERMINATED // SYSTEM FAULT 0x000000FA",
			screenW * 0.5f + jitterX,
			cardY + 114.0f,
			14.0f,
			{ 0.95f, 0.40f, 0.40f, 0.85f * cardAlpha },
			{ 0.5f, 0.0f }
		);
	}
}

// ============================================================
// StageGameOverCriticalState
// ============================================================
void StageGameOverCriticalState::Update(StageScene& scene, float dt) {
	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();
	UpdateCrashPhysicsAndEffects(scene, dt);

	if (scene.endSeqTimer_ >= 0.35f) {
		float p = (scene.endSeqTimer_ - 0.35f) / 1.05f; // 0.0 -> 1.0
		float easeNoise = p * p; // 二次曲線で穏やかに立ち上がり

		ActivePostEffect noise;
		noise.type = PostEffectType::kRandom;
		noise.intensity = easeNoise * 0.20f;
		postEffect->AddActiveEffect(noise);

		ActivePostEffect scan;
		scan.type = PostEffectType::kScanLine;
		scan.intensity = easeNoise * 0.20f;
		scan.dirX = 600.0f;
		scan.dirY = -8.0f;
		postEffect->AddActiveEffect(scan);

		ActivePostEffect ca;
		ca.type = PostEffectType::kChromaticAberration;
		ca.intensity = easeNoise * 0.025f;
		postEffect->AddActiveEffect(ca);
	}

	if (scene.endSeqTimer_ >= 1.4f) {
		scene.ChangeEndSequenceState(std::make_unique<StageGameOverSignalLostState>());
	}
}

void StageGameOverCriticalState::DrawUI(StageScene& scene) {
	float screenW = static_cast<float>(WinApp::kClientWidth);
	float screenH = static_cast<float>(WinApp::kClientHeight);

	float blinkPhase = std::fmod(scene.endSeqTimer_, 0.12f);
	bool isBlinkOn = (blinkPhase < 0.07f);

	float jitterX = 0.0f;
	if (scene.endSeqTimer_ >= 0.35f) {
		float p = (scene.endSeqTimer_ - 0.35f) / 1.05f;
		jitterX = std::sin(scene.endSeqTimer_ * 90.0f) * (2.5f * p);
	}

	if (isBlinkOn) {
		float bannerW = 740.0f;
		float bannerH = 74.0f;
		float bannerX = (screenW - bannerW) * 0.5f + jitterX;
		float bannerY = 110.0f;

		// 赤色半透明バナー背景
		scene.DrawEndSeqSolidRect({ bannerX, bannerY }, { bannerW, bannerH }, { 0.45f, 0.02f, 0.02f, 0.85f });
		scene.DrawEndSeqSolidRect({ bannerX, bannerY }, { bannerW, 2.0f }, { 1.0f, 0.25f, 0.20f, 0.95f });
		scene.DrawEndSeqSolidRect({ bannerX, bannerY + bannerH - 2.0f }, { bannerW, 2.0f }, { 1.0f, 0.25f, 0.20f, 0.95f });

		const char* mainTitle = scene.isBailout_ ? "[ EMERGENCY BAILOUT // 脱出シーケンス ]" : "! CRITICAL DAMAGE // 操縦不能 !";
		const char* subTitle = scene.isBailout_
			? "PILOT EJECTED // CANOPY JETTISONED // TELEMETRY CUT"
			: "AIRFRAME COMPROMISED // HYDRAULICS OFFLINE // EJECT RECOMMENDED";

		TextRenderer::GetInstance()->Print(
			"HackGen",
			mainTitle,
			screenW * 0.5f + jitterX,
			bannerY + 10.0f,
			32.0f,
			{ 1.0f, 0.40f, 0.35f, 1.0f },
			{ 0.5f, 0.0f }
		);

		TextRenderer::GetInstance()->Print(
			"HackGen",
			subTitle,
			screenW * 0.5f + jitterX,
			bannerY + 46.0f,
			14.0f,
			{ 1.0f, 0.85f, 0.85f, 0.90f },
			{ 0.5f, 0.0f }
		);
	}

	// シグナル健全度
	int sigPct = 100;
	if (scene.endSeqTimer_ >= 0.35f) {
		float p = (scene.endSeqTimer_ - 0.35f) / 1.05f;
		sigPct = std::clamp(static_cast<int>(100.0f - p * 60.0f), 0, 100);
	}
	char sigBuf[64];
	if (sigPct >= 90) {
		snprintf(sigBuf, sizeof(sigBuf), "CARRIER SIGNAL: %d%% [||||||||||] TELEMETRY ACTIVE", sigPct);
	} else {
		snprintf(sigBuf, sizeof(sigBuf), "CARRIER SIGNAL: %d%% [||||||||  ] LINK INTEGRITY DEGRADING", sigPct);
	}
	TextRenderer::GetInstance()->Print(
		"HackGen",
		sigBuf,
		screenW * 0.5f + jitterX,
		screenH - 70.0f,
		15.0f,
		{ 1.0f, 0.70f, 0.30f, 0.85f },
		{ 0.5f, 0.0f }
	);
}

// ============================================================
// StageGameOverSignalLostState
// ============================================================
void StageGameOverSignalLostState::Update(StageScene& scene, float dt) {
	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();
	UpdateCrashPhysicsAndEffects(scene, dt);

	// Phase 2: ノイズが本格的に激化し、通信完全途絶へ
	float degradeT = std::clamp((scene.endSeqTimer_ - 1.4f) / 0.80f, 0.0f, 1.0f);
	float easeT = degradeT * degradeT * (3.0f - 2.0f * degradeT);

	ActivePostEffect scan;
	scan.type = PostEffectType::kScanLine;
	scan.intensity = 0.20f + 0.45f * easeT;
	scan.dirX = 500.0f - 260.0f * easeT;
	scan.dirY = -20.0f - 35.0f * easeT;
	postEffect->AddActiveEffect(scan);

	ActivePostEffect noise;
	noise.type = PostEffectType::kRandom;
	noise.intensity = 0.20f + 0.65f * easeT; // 0.20から0.85へと本格的な砂嵐へ
	postEffect->AddActiveEffect(noise);

	ActivePostEffect ca;
	ca.type = PostEffectType::kChromaticAberration;
	ca.intensity = 0.025f + 0.08f * easeT;
	postEffect->AddActiveEffect(ca);

	ActivePostEffect vig;
	vig.type = PostEffectType::kVignette;
	vig.intensity = 0.4f + 1.2f * easeT;
	postEffect->AddActiveEffect(vig);

	ActivePostEffect dist;
	dist.type = PostEffectType::kLensDistortion;
	dist.intensity = 0.08f + 0.25f * easeT;
	postEffect->AddActiveEffect(dist);

	if (scene.endSeqTimer_ >= 2.2f) {
		scene.ChangeEndSequenceState(std::make_unique<StageGameOverCrtShutdownState>());
	}
}

void StageGameOverSignalLostState::DrawUI(StageScene& scene) {
	float degradeT = std::clamp((scene.endSeqTimer_ - 1.4f) / 0.80f, 0.0f, 1.0f);
	int sigPct = (std::max)(0, static_cast<int>(40.0f * (1.0f - degradeT / 0.45f)));
	DrawSignalLostOverlay(scene, degradeT, sigPct);
}

// ============================================================
// StageGameOverCrtShutdownState
// ============================================================
void StageGameOverCrtShutdownState::Update(StageScene& scene, float dt) {
	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();
	UpdateCrashPhysicsAndEffects(scene, dt);

	// Phase 3
	ActivePostEffect noise;
	noise.type = PostEffectType::kRandom;
	noise.intensity = 0.85f;
	postEffect->AddActiveEffect(noise);

	ActivePostEffect scan;
	scan.type = PostEffectType::kScanLine;
	scan.intensity = 0.60f;
	scan.dirX = 240.0f;
	scan.dirY = -45.0f;
	postEffect->AddActiveEffect(scan);

	ActivePostEffect ca;
	ca.type = PostEffectType::kChromaticAberration;
	ca.intensity = 0.08f;
	postEffect->AddActiveEffect(ca);

	ActivePostEffect vig;
	vig.type = PostEffectType::kVignette;
	vig.intensity = 1.2f;
	postEffect->AddActiveEffect(vig);

	ActivePostEffect dist;
	dist.type = PostEffectType::kLensDistortion;
	dist.intensity = 0.35f;
	postEffect->AddActiveEffect(dist);

	if (scene.endSeqTimer_ >= 2.55f) {
		postEffect->ClearActiveEffects();
		scene.sSceneId_ = SceneId::kGameOver;
	}
}

void StageGameOverCrtShutdownState::DrawUI(StageScene& scene) {
	DrawSignalLostOverlay(scene, 1.0f, 0);

	float screenW = static_cast<float>(WinApp::kClientWidth);
	float screenH = static_cast<float>(WinApp::kClientHeight);
	float crtT = std::clamp((scene.endSeqTimer_ - 2.2f) / 0.35f, 0.0f, 1.0f);
	float centerY = screenH * 0.5f;
	float centerX = screenW * 0.5f;

	if (crtT < 0.55f) {
		// Phase 1
		float p = crtT / 0.55f;
		float collapse = 1.0f - std::pow(1.0f - p, 3.0f);
		float halfH = (screenH * 0.5f) * (1.0f - collapse);
		if (halfH < 2.0f) halfH = 2.0f;

		scene.DrawEndSeqSolidRect({ 0.0f, 0.0f }, { screenW, centerY - halfH }, { 0.0f, 0.0f, 0.0f, 1.0f });
		scene.DrawEndSeqSolidRect({ 0.0f, centerY + halfH }, { screenW, screenH - (centerY + halfH) }, { 0.0f, 0.0f, 0.0f, 1.0f });

		// 水平高輝度ビーム
		float lineAlpha = 0.95f + 0.05f * std::sin(scene.endSeqTimer_ * 90.0f);
		scene.DrawEndSeqSolidRect({ 0.0f, centerY - 3.0f }, { screenW, 6.0f }, { 0.95f, 0.98f, 1.0f, lineAlpha }, BlendMode::kAdd);
	} else if (crtT < 0.85f) {
		// Phase 2
		float p = (crtT - 0.55f) / 0.30f;
		float shrink = 1.0f - p;
		float halfW = (screenW * 0.5f) * shrink;

		scene.DrawEndSeqSolidRect({ 0.0f, 0.0f }, { screenW, screenH }, { 0.0f, 0.0f, 0.0f, 1.0f });
		scene.DrawEndSeqSolidRect({ centerX - halfW, centerY - 3.0f }, { halfW * 2.0f, 6.0f }, { 1.0f, 1.0f, 1.0f, 1.0f }, BlendMode::kAdd);
	} else {
		// Phase 3
		float p = (crtT - 0.85f) / 0.15f;
		scene.DrawEndSeqSolidRect({ 0.0f, 0.0f }, { screenW, screenH }, { 0.0f, 0.0f, 0.0f, 1.0f });

		if (p < 0.60f) {
			float popAlpha = 1.0f - (p / 0.60f);
			scene.DrawEndSeqSolidRect({ centerX - 5.0f, centerY - 5.0f }, { 10.0f, 10.0f }, { 1.0f, 1.0f, 1.0f, popAlpha }, BlendMode::kAdd);
		}
	}
}

// ============================================================
// 時間切れ離脱系 (TimeOver_Abort / TimeOver_Withdraw)
// ============================================================
void StageScene::DrawTimeOverBanner() {
	float screenW = static_cast<float>(WinApp::kClientWidth);
	float fadeAlpha = std::clamp(endSeqTimer_ / 0.30f, 0.0f, 1.0f);

	int dotCount = 1 + static_cast<int>(endSeqTimer_ * 3.5f) % 5;
	std::string dots = std::string(dotCount, '.');

	float cardW = 760.0f;
	float cardH = 150.0f;
	float cardX = (screenW - cardW) * 0.5f;
	float cardY = 140.0f;

	DrawEndSeqSolidRect({ cardX, cardY }, { cardW, cardH }, { 0.04f, 0.02f, 0.01f, 0.90f * fadeAlpha });
	DrawEndSeqHollowBorder({ cardX, cardY }, { cardW, cardH }, { 1.0f, 0.70f, 0.15f, 0.95f * fadeAlpha }, 2.0f);
	DrawEndSeqSolidRect({ cardX, cardY }, { cardW, 4.0f }, { 1.0f, 0.85f, 0.30f, 1.0f * fadeAlpha });
	DrawEndSeqSolidRect({ cardX, cardY + cardH - 2.0f }, { cardW, 2.0f }, { 1.0f, 0.70f, 0.15f, 0.75f * fadeAlpha });

	float blink = (std::fmod(endSeqTimer_, 0.5f) < 0.38f) ? 1.0f : 0.65f;
	TextRenderer::GetInstance()->Print(
		"HackGen",
		"Time Over",
		screenW * 0.5f,
		cardY + 16.0f,
		42.0f,
		{ 1.0f, 0.75f, 0.18f, fadeAlpha * blink },
		{ 0.5f, 0.0f }
	);

	std::string msgStr = "ミッションから離脱します" + dots;
	TextRenderer::GetInstance()->Print(
		"HackGen",
		msgStr.c_str(),
		screenW * 0.5f,
		cardY + 70.0f,
		22.0f,
		{ 1.0f, 1.0f, 1.0f, fadeAlpha },
		{ 0.5f, 0.0f }
	);

	TextRenderer::GetInstance()->Print(
		"HackGen",
		"[ OPERATION TIME EXPIRED // AUTOPILOT RTB ENGAGED ]",
		screenW * 0.5f,
		cardY + 114.0f,
		13.0f,
		{ 1.0f, 0.75f, 0.30f, 0.85f * fadeAlpha },
		{ 0.5f, 0.0f }
	);
}

void StageTimeOverAbortState::Update(StageScene& scene, float dt) {
	scene.endSeqTimer_ += dt;
	scene.timeScale_ = 1.0f;

	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	// 翼のロールを水平に戻す目標姿勢
	Quaternion qLevel = LookRotation(scene.clearHorizontalDir_, { 0.0f, 1.0f, 0.0f });
	float levelT = std::clamp(scene.endSeqTimer_ / 0.9f, 0.0f, 1.0f);
	float smoothT = levelT * levelT * (3.0f - 2.0f * levelT);
	Quaternion currentOri = Slerp(scene.clearStartOrientation_, qLevel, smoothT);
	scene.flightModel_.SetOrientation(currentOri);

	// 巡航速度へ
	float speed = scene.clearStartSpeed_ + smoothT * (180.0f - scene.clearStartSpeed_);
	scene.flightModel_.SetVelocity(Multiply(speed, scene.flightModel_.GetForwardDirection()));

	// 走査線と警告ビネット
	ActivePostEffect scan;
	scan.type = PostEffectType::kScanLine;
	scan.intensity = 0.20f;
	scan.dirX = 650.0f;
	scan.dirY = -2.0f;
	postEffect->AddActiveEffect(scan);

	ActivePostEffect vig;
	vig.type = PostEffectType::kVignette;
	vig.intensity = 0.65f + 0.25f * std::sin(scene.endSeqTimer_ * 6.28f);
	postEffect->AddActiveEffect(vig);

	if (scene.endSeqTimer_ >= 1.4f) {
		scene.ChangeEndSequenceState(std::make_unique<StageTimeOverWithdrawState>());
	}
}

void StageTimeOverAbortState::DrawUI(StageScene& scene) {
	scene.DrawTimeOverBanner();
}

void StageTimeOverWithdrawState::Update(StageScene& scene, float dt) {
	scene.endSeqTimer_ += dt;
	scene.timeScale_ = 1.0f;

	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	Quaternion qLevel = LookRotation(scene.clearHorizontalDir_, { 0.0f, 1.0f, 0.0f });
	constexpr float kClimbAngle = 26.0f * (3.14159265f / 180.0f);
	Vector3 climbForward = Normalize(Add(
		Multiply(std::cos(kClimbAngle), scene.clearHorizontalDir_),
		{ 0.0f, std::sin(kClimbAngle), 0.0f }
	));
	Quaternion qClimb = LookRotation(climbForward, { 0.0f, 1.0f, 0.0f });

	float climbT = std::clamp((scene.endSeqTimer_ - 1.4f) / 1.2f, 0.0f, 1.0f);
	float smoothClimb = climbT * climbT * (3.0f - 2.0f * climbT);
	Quaternion currentOri = Slerp(qLevel, qClimb, smoothClimb);
	scene.flightModel_.SetOrientation(currentOri);

	// 急加速して戦域外へ離脱
	float speed = 180.0f + smoothClimb * 420.0f;
	scene.flightModel_.SetVelocity(Multiply(speed, scene.flightModel_.GetForwardDirection()));

	// 加速のラジアルブラー
	ActivePostEffect blur;
	blur.type = PostEffectType::kRadialBlur;
	blur.kernelSize = 6;
	blur.intensity = smoothClimb * 0.06f;
	postEffect->AddActiveEffect(blur);

	// 離脱完了に向けたフェード暗転
	float fadeT = std::clamp((scene.endSeqTimer_ - 2.5f) / 0.9f, 0.0f, 1.0f);
	ActivePostEffect vig;
	vig.type = PostEffectType::kVignette;
	vig.intensity = 0.70f + fadeT * 3.5f;
	postEffect->AddActiveEffect(vig);

	if (scene.endSeqTimer_ >= 3.4f) {
		postEffect->ClearActiveEffects();
		scene.sSceneId_ = SceneId::kGameOver;
	}
}

void StageTimeOverWithdrawState::DrawUI(StageScene& scene) {
	scene.DrawTimeOverBanner();
}

// ============================================================
// ステージクリア系 (Clear_HudShutdown / Clear_AutopilotReturn / Clear_TacticalMapZoom)
// ============================================================
void StageClearHudShutdownState::Update(StageScene& scene, float dt) {
	scene.endSeqTimer_ += dt;
	scene.timeScale_ = 1.0f;

	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	// 翼のロールを水平に戻す目標姿勢
	Quaternion qLevel = LookRotation(scene.clearHorizontalDir_, { 0.0f, 1.0f, 0.0f });

	// 最初の0.8秒でクリア突入時の姿勢から水平姿勢へ滑らかに復帰
	float levelT = std::clamp(scene.endSeqTimer_ / 0.8f, 0.0f, 1.0f);
	float smoothT = levelT * levelT * (3.0f - 2.0f * levelT);
	Quaternion currentOri = Slerp(scene.clearStartOrientation_, qLevel, smoothT);
	scene.flightModel_.SetOrientation(currentOri);

	// クリア開始速度から巡航加速
	float speed = scene.clearStartSpeed_ + smoothT * (180.0f - scene.clearStartSpeed_);
	Vector3 curFwd = scene.flightModel_.GetForwardDirection();
	scene.flightModel_.SetVelocity(Multiply(speed, curFwd));

	ActivePostEffect bloom;
	bloom.type = PostEffectType::kBloom;
	bloom.intensity = 2.5f;
	bloom.dirX = 1.2f;
	bloom.dirY = 0.7f;
	postEffect->AddActiveEffect(bloom);

	if (scene.endSeqTimer_ >= 1.2f) {
		scene.ChangeEndSequenceState(std::make_unique<StageClearAutopilotReturnState>());
	}
}

void StageClearHudShutdownState::DrawUI(StageScene& scene) {
	float screenW = static_cast<float>(WinApp::kClientWidth);
	float screenH = static_cast<float>(WinApp::kClientHeight);

	float bannerW = 880.0f;
	float bannerH = 120.0f;
	float bannerX = (screenW - bannerW) * 0.5f;
	float bannerY = screenH * 0.5f - 60.0f;

	// 発光バックグラウンド
	float pulseAlpha = 0.88f + 0.12f * std::sin(scene.endSeqTimer_ * 15.0f);
	scene.DrawEndSeqSolidRect({ bannerX, bannerY }, { bannerW, bannerH }, { 0.02f, 0.11f, 0.03f, 0.92f });
	scene.DrawEndSeqHollowBorder({ bannerX, bannerY }, { bannerW, bannerH }, { 0.45f, 0.82f, 0.48f, pulseAlpha }, 3.0f);
	scene.DrawEndSeqSolidRect({ bannerX, bannerY }, { bannerW, 4.0f }, { 0.68f, 0.92f, 0.70f, 1.0f });

	// 巨大な "OPERATION CLEARED" スタンプ
	TextRenderer::GetInstance()->Print(
		"HackGen",
		"// OPERATION CLEARED //",
		screenW * 0.5f,
		bannerY + 14.0f,
		48.0f,
		{ 0.48f, 0.84f, 0.50f, 1.0f },
		{ 0.5f, 0.0f }
	);

	TextRenderer::GetInstance()->Print(
		"HackGen",
		"ALL PRIMARY OBJECTIVES ACHIEVED // AIRSPACE SECURED (作戦空域完全制圧)",
		screenW * 0.5f,
		bannerY + 74.0f,
		20.0f,
		{ 0.76f, 0.94f, 0.78f, 0.95f },
		{ 0.5f, 0.0f }
	);
}

void StageClearAutopilotReturnState::Update(StageScene& scene, float dt) {
	scene.endSeqTimer_ += dt;
	scene.timeScale_ = 1.0f;

	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	// 水平巡航姿勢と、目標上昇姿勢
	Quaternion qLevel = LookRotation(scene.clearHorizontalDir_, { 0.0f, 1.0f, 0.0f });

	// ピッチアップ上昇
	constexpr float kClimbAngle = 38.0f * (3.14159265f / 180.0f);
	Vector3 climbForward = Normalize(Add(
		Multiply(std::cos(kClimbAngle), scene.clearHorizontalDir_),
		{ 0.0f, std::sin(kClimbAngle), 0.0f }
	));
	Quaternion qClimb = LookRotation(climbForward, { 0.0f, 1.0f, 0.0f });

	// 1.3秒間かけて機首を持ち上げ
	float climbT = std::clamp((scene.endSeqTimer_ - 1.2f) / 1.3f, 0.0f, 1.0f);
	float smoothClimb = climbT * climbT * (3.0f - 2.0f * climbT);
	Quaternion currentOri = Slerp(qLevel, qClimb, smoothClimb);
	scene.flightModel_.SetOrientation(currentOri);

	// 急加速
	float speed = 180.0f + smoothClimb * 480.0f;
	Vector3 curFwd = scene.flightModel_.GetForwardDirection();
	scene.flightModel_.SetVelocity(Multiply(speed, curFwd));

	// ラジアルブラー
	ActivePostEffect blur;
	blur.type = PostEffectType::kRadialBlur;
	blur.kernelSize = 8;
	blur.intensity = smoothClimb * 0.08f;
	postEffect->AddActiveEffect(blur);

	// 色収差
	ActivePostEffect ca;
	ca.type = PostEffectType::kChromaticAberration;
	ca.intensity = smoothClimb * 0.04f;
	postEffect->AddActiveEffect(ca);

	if (scene.endSeqTimer_ >= 2.5f) {
		scene.ChangeEndSequenceState(std::make_unique<StageClearTacticalMapZoomState>());
	}
}

void StageClearAutopilotReturnState::DrawUI(StageScene& scene) {
	(void)scene;
	float screenW = static_cast<float>(WinApp::kClientWidth);
	float screenH = static_cast<float>(WinApp::kClientHeight);

	float bannerW = 760.0f;
	float bannerH = 80.0f;
	float bannerX = (screenW - bannerW) * 0.5f;
	float bannerY = screenH * 0.5f + 80.0f;

	scene.DrawEndSeqSolidRect({ bannerX, bannerY }, { bannerW, bannerH }, { 0.02f, 0.08f, 0.025f, 0.85f });
	scene.DrawEndSeqHollowBorder({ bannerX, bannerY }, { bannerW, bannerH }, { 0.42f, 0.78f, 0.45f, 0.90f }, 1.5f);

	TextRenderer::GetInstance()->Print(
		"HackGen",
		"ENTERING AUTOPILOT MODE... RETURNING TO BASE",
		screenW * 0.5f,
		bannerY + 14.0f,
		24.0f,
		{ 0.50f, 0.86f, 0.53f, 1.0f },
		{ 0.5f, 0.0f }
	);

	TextRenderer::GetInstance()->Print(
		"HackGen",
		"(自動操縦移行... 帰還中)",
		screenW * 0.5f,
		bannerY + 46.0f,
		18.0f,
		{ 0.72f, 0.90f, 0.74f, 0.90f },
		{ 0.5f, 0.0f }
	);
}

void StageClearTacticalMapZoomState::Update(StageScene& scene, float dt) {
	scene.endSeqTimer_ += dt;
	scene.timeScale_ = 1.0f;

	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	// 機体離脱
	constexpr float kClimbAngle = 38.0f * (3.14159265f / 180.0f);
	Vector3 climbForward = Normalize(Add(
		Multiply(std::cos(kClimbAngle), scene.clearHorizontalDir_),
		{ 0.0f, std::sin(kClimbAngle), 0.0f }
	));
	Quaternion qClimb = LookRotation(climbForward, { 0.0f, 1.0f, 0.0f });
	scene.flightModel_.SetOrientation(qClimb);
	scene.flightModel_.SetVelocity(Multiply(660.0f, scene.flightModel_.GetForwardDirection()));

	ActivePostEffect scan;
	scan.type = PostEffectType::kScanLine;
	scan.intensity = 0.25f;
	scan.dirX = 500.0f;
	scan.dirY = -3.0f;
	postEffect->AddActiveEffect(scan);

	ActivePostEffect vig;
	vig.type = PostEffectType::kVignette;
	vig.intensity = 1.1f;
	postEffect->AddActiveEffect(vig);

	if (scene.endSeqTimer_ >= 3.8f) {
		postEffect->ClearActiveEffects();
		// クリアリザルトへ記録を保存して遷移
		auto& res = GameResult::GetInstance();
		res.missionCleared = true;
		res.isHalcyonDaysTutorial = MissionManager::GetInstance().GetCurrentMission().isTutorialDebrief;
		res.isClearAutoDemo = MissionManager::GetInstance().GetCurrentMission().isClearAutoDemo;
		res.enemiesDestroyed = scene.enemyManager_.GetDestroyedCount();
		res.clearTimeSeconds = scene.missionElapsedTime_;
		res.playerHPRemaining = scene.playerHP_;
		res.playerMaxHP = scene.playerMaxHP_;
		scene.sSceneId_ = SceneId::kClear;
	}
}

void StageClearTacticalMapZoomState::DrawUI(StageScene& scene) {
	float screenW = static_cast<float>(WinApp::kClientWidth);
	float screenH = static_cast<float>(WinApp::kClientHeight);
	float mapTimer = scene.endSeqTimer_ - 2.8f; // 0.0s 〜 1.7s

	const float gridSpacing = 64.0f;
	float gridScrollX = std::fmod(scene.endSeqTimer_ * 32.0f, gridSpacing);
	float gridScrollY = std::fmod(scene.endSeqTimer_ * 20.0f, gridSpacing);
	Vector4 gridLineCol = { 0.22f, 0.44f, 0.25f, 0.22f };

	for (float gx = -gridSpacing + gridScrollX; gx < screenW + gridSpacing; gx += gridSpacing) {
		scene.DrawEndSeqSolidRect({ gx, 0.0f }, { 1.0f, screenH }, gridLineCol);
	}
	for (float gy = -gridSpacing + gridScrollY; gy < screenH + gridSpacing; gy += gridSpacing) {
		scene.DrawEndSeqSolidRect({ 0.0f, gy }, { screenW, 1.0f }, gridLineCol);
	}

	// 戦術マップ走査ライングリッド風オーバーレイ
	float scanPulse = 0.18f + 0.06f * std::sin(scene.endSeqTimer_ * 12.0f);
	scene.DrawEndSeqSolidRect({ 0.0f, 0.0f }, { screenW, screenH }, { 0.01f, 0.07f, 0.02f, scanPulse });

	// 四隅の戦術座標ブラケット
	float bracketLen = 50.0f;
	float margin = 40.0f;
	Vector4 tactCol = { 0.42f, 0.78f, 0.45f, 0.85f };
	scene.DrawEndSeqSolidRect({ margin, margin }, { bracketLen, 2.0f }, tactCol);
	scene.DrawEndSeqSolidRect({ margin, margin }, { 2.0f, bracketLen }, tactCol);
	scene.DrawEndSeqSolidRect({ screenW - margin - bracketLen, margin }, { bracketLen, 2.0f }, tactCol);
	scene.DrawEndSeqSolidRect({ screenW - margin, margin }, { 2.0f, bracketLen }, tactCol);
	scene.DrawEndSeqSolidRect({ margin, screenH - margin }, { bracketLen, 2.0f }, tactCol);
	scene.DrawEndSeqSolidRect({ margin, screenH - margin - bracketLen }, { 2.0f, bracketLen }, tactCol);
	scene.DrawEndSeqSolidRect({ screenW - margin - bracketLen, screenH - margin }, { bracketLen, 2.0f }, tactCol);
	scene.DrawEndSeqSolidRect({ screenW - margin, screenH - margin - bracketLen }, { 2.0f, bracketLen }, tactCol);

	// リアルタイムGPS・衛星テレメトリ情報
	int latNoise = static_cast<int>(std::abs(std::sin(scene.endSeqTimer_ * 14.0f)) * 99.0f);
	int lonNoise = static_cast<int>(std::abs(std::cos(scene.endSeqTimer_ * 18.0f)) * 99.0f);
	char coordBuf[128];
	snprintf(coordBuf, sizeof(coordBuf), "SAT_ORBIT: 420.4KM | LAT: 35.68%02d N | LON: 139.76%02d E | RATE: 10.4 Gbps", latNoise, lonNoise);
	TextRenderer::GetInstance()->Print(
		"HackGen",
		"TACTICAL MAP // SATELLITE ORBIT VIEW [GRID: 44-ALPHA]",
		margin + 10.0f,
		margin + 8.0f,
		16.0f,
		tactCol
	);
	TextRenderer::GetInstance()->Print(
		"HackGen",
		coordBuf,
		margin + 10.0f,
		margin + 28.0f,
		12.0f,
		{ 0.46f, 0.80f, 0.49f, 0.75f }
	);

	// 自機アイコンと円形走査レーダー波
	float pX = screenW * 0.5f;
	float pY = screenH * 0.5f;

	// レーダー走査パルス波
	float pulseCycle = std::fmod(scene.endSeqTimer_ * 1.5f, 1.0f);
	float ringRad = 20.0f + pulseCycle * 140.0f;
	float ringAlpha = (1.0f - pulseCycle) * 0.70f;
	scene.DrawEndSeqHollowBorder({ pX - ringRad, pY - ringRad }, { ringRad * 2.0f, ringRad * 2.0f }, { 0.40f, 0.78f, 0.43f, ringAlpha }, 1.5f);

	// 自機アイコンシンボル
	scene.DrawEndSeqSolidRect({ pX - 12.0f, pY - 1.0f }, { 24.0f, 2.0f }, { 0.50f, 0.86f, 0.53f, 0.95f });
	scene.DrawEndSeqSolidRect({ pX - 1.0f, pY - 12.0f }, { 2.0f, 24.0f }, { 0.50f, 0.86f, 0.53f, 0.95f });
	scene.DrawEndSeqHollowBorder({ pX - 8.0f, pY - 8.0f }, { 16.0f, 16.0f }, { 0.50f, 0.86f, 0.53f, 0.95f }, 1.5f);

	// 自機コールサイン
	TextRenderer::GetInstance()->Print(
		"HackGen",
		"▲ PLAYER [MiG-21] (RTB)",
		pX + 16.0f,
		pY - 14.0f,
		12.5f,
		{ 0.50f, 0.86f, 0.53f, 0.90f }
	);

	// 移行直後の鋭利な垂直急ズーム＋走査デジタルワイプ
	if (mapTimer < 0.26f) {
		float wipeProg = mapTimer / 0.26f;
		float bandH = screenH * 0.25f;
		float bandY = wipeProg * (screenH + bandH) - bandH;
		scene.DrawEndSeqSolidRect({ 0.0f, bandY }, { screenW, bandH }, { 0.42f, 0.82f, 0.45f, (1.0f - wipeProg) * 0.75f }, BlendMode::kAdd);
		scene.DrawEndSeqSolidRect({ 0.0f, bandY + bandH * 0.5f }, { screenW, 4.0f }, { 0.78f, 0.95f, 0.80f, (1.0f - wipeProg) * 0.95f }, BlendMode::kAdd);
	}

	if (scene.endSeqTimer_ >= 3.5f) {
		float stampT = std::clamp((scene.endSeqTimer_ - 3.5f) / 0.14f, 0.0f, 1.0f);
		float stampScale = 1.0f + 1.2f * (1.0f - stampT) * (1.0f - stampT);

		float boxW = 540.0f * stampScale;
		float boxH = 130.0f * stampScale;
		float boxX = (screenW - boxW) * 0.5f;
		float boxY = (screenH - boxH) * 0.5f;

		Vector4 stampCol = { 0.95f, 0.25f, 0.18f, 0.95f };
		scene.DrawEndSeqHollowBorder({ boxX, boxY }, { boxW, boxH }, stampCol, 4.0f * stampScale);
		scene.DrawEndSeqHollowBorder({ boxX + 6.0f * stampScale, boxY + 6.0f * stampScale }, { boxW - 12.0f * stampScale, boxH - 12.0f * stampScale }, stampCol, 1.5f * stampScale);

		TextRenderer::GetInstance()->Print(
			"HackGen",
			"SECTOR CLEARED",
			screenW * 0.5f,
			boxY + 22.0f * stampScale,
			44.0f * stampScale,
			stampCol,
			{ 0.5f, 0.0f }
		);

		TextRenderer::GetInstance()->Print(
			"HackGen",
			"(セクター制圧)",
			screenW * 0.5f,
			boxY + 74.0f * stampScale,
			22.0f * stampScale,
			{ 1.0f, 0.85f, 0.80f, 0.95f },
			{ 0.5f, 0.0f }
		);
	}

	// 戦術マップとリザルト画面の視覚的繋がり
	if (mapTimer >= 0.60f) {
		float transBannerW = 740.0f;
		float transBannerH = 52.0f;
		float transBannerX = (screenW - transBannerW) * 0.5f;
		float transBannerY = screenH - 100.0f;
		scene.DrawEndSeqSolidRect({ transBannerX, transBannerY }, { transBannerW, transBannerH }, { 0.02f, 0.08f, 0.16f, 0.92f });
		scene.DrawEndSeqHollowBorder({ transBannerX, transBannerY }, { transBannerW, transBannerH }, { 0.25f, 0.85f, 1.0f, 0.95f }, 1.5f);
		TextRenderer::GetInstance()->Print(
			"HackGen",
			"TRANSFERRING TELEMETRY TO TACTICAL TERMINAL // DEBRIEF READY...",
			screenW * 0.5f,
			transBannerY + 16.0f,
			18.0f,
			{ 0.40f, 0.95f, 1.0f, 1.0f },
			{ 0.5f, 0.0f }
		);
	}
}

// ============================================================
// ゲームオーバー / クリア演出シーケンス更新 (State Pattern)
// ============================================================
void StageScene::UpdateEndSequence(float dt) {
	if (!endSequenceState_) {
		endSequenceState_ = std::make_unique<StageEndNoneState>();
	}
	isUpdatingEndSequence_ = true;
	endSequenceState_->Update(*this, dt);
	isUpdatingEndSequence_ = false;
	if (pendingEndSequenceState_) {
		ApplyEndSequenceStateChange(std::move(pendingEndSequenceState_));
	}
}

// ============================================================
// ゲームオーバー / クリア演出UI描画 (State Pattern)
// ============================================================
void StageScene::DrawEndSequenceUI() {
	if (endSequenceState_) {
		endSequenceState_->DrawUI(*this);
	}
}
