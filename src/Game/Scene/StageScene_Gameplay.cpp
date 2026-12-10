#include "StageSceneInternal.h"
#include "../Graphics/AeroVaporMeshRenderer.h"

using namespace MyMath;
using namespace StageSceneInternal;
using namespace dawnEngine;

// ============================================================
// プレイヤー入力・操縦更新
// ============================================================
void StageScene::UpdateFlightControls(float gameDeltaTime) {
	// ============================
	// マウスポインター制御
	// ============================
	HWND hwnd = Input::GetInstance() ? Input::GetInstance()->GetHwnd() : nullptr;
	bool isForeground = (hwnd && ::GetForegroundWindow() == hwnd);
	if (isForeground) {
#ifdef USE_IMGUI
		ImGui::SetMouseCursor(ImGuiMouseCursor_None);
#endif
		while (::ShowCursor(FALSE) >= 0) {}
		::SetCursor(nullptr);
	} else {
		while (::ShowCursor(TRUE) < 0) {}
		::SetCursor(::LoadCursor(nullptr, IDC_ARROW));
	}

	// ============================
	// プレイヤー入力 → Player
	// ============================
	if (sortieIntroTimer_ < sortieIntroDuration_) {
		flightModel_.SetControlInput(0.0f, 0.0f, 0.0f);
		const bool startOnGround = MissionManager::GetInstance().GetCurrentMission().playerStartOnGround;
		if (isFreeFlightMode_ && !startOnGround) {
			player_.ApplyThrottleImmediate(player_.GetThrottle());
		} else {
			flightModel_.SetThrottleInput(0.0f);
		}
		return;
	}

	// ゲームオーバー中・クリア演出中・終了シーケンス中は操作遮断
	if (isGameOver_ || isMissionCleared_ || GetEndSequence() != StageEndSequence::kNone) {
		flightModel_.SetControlInput(0.0f, 0.0f, 0.0f);
		return;
	}

	if (!isGameOver_) {
		const auto& missionManager = MissionManager::GetInstance();
		Player::ControlPermissions perms{};
		perms.allowSteering = missionManager.IsPlayerSteeringAllowed();
		perms.allowThrottle = missionManager.IsPlayerThrottleAllowed();
		perms.allowWeapon = missionManager.IsPlayerWeaponAllowed();
		perms.allowSystemActions = true;

		currentPlayerCmd_ = player_.CollectInput();
		Camera* activeCam = CameraManager::GetInstance()->GetActiveCamera();
		const int prevCountermeasureAmmo = player_.GetCountermeasures().GetRemainingAmmo();
		const Player::FrameEvents events = player_.UpdateControls(
			gameDeltaTime,
			kDeltaTime,
			currentPlayerCmd_,
			perms,
			activeCam,
			playerCamera_.GetFreeViewActive());
		if (player_.GetCountermeasures().GetRemainingAmmo() < prevCountermeasureAmmo) {
			GameSound::GetInstance()->PlayFlarePop();
		}

		frameActionTelemetry_.manualControlActive =
			(std::fabs(currentPlayerCmd_.manualPitch) > 0.01f ||
			 std::fabs(currentPlayerCmd_.manualRoll) > 0.01f ||
			 std::fabs(currentPlayerCmd_.manualYaw) > 0.01f);
		frameActionTelemetry_.flapCycled = perms.allowThrottle && currentPlayerCmd_.cycleFlaps;
		frameActionTelemetry_.airBrakeToggled = perms.allowThrottle && currentPlayerCmd_.toggleAirBrake;
		frameActionTelemetry_.gearToggled = perms.allowThrottle && currentPlayerCmd_.toggleGear;
		frameActionTelemetry_.aoaLimiterToggled = perms.allowThrottle && currentPlayerCmd_.toggleAoALimiter;
		frameActionTelemetry_.countermeasureTriggered =
			(player_.GetCountermeasures().GetRemainingAmmo() < prevCountermeasureAmmo);
		frameActionTelemetry_.nvdToggled = events.nvdToggled;

		if (events.pauseRequested) {
			SetPaused(true);
			return;
		}
		if (events.nvdToggled) {
			isNvdActive_ = !isNvdActive_;
		}
		if (events.bailoutRequested) {
			const bool isClearDemo =
				MissionManager::GetInstance().GetCurrentMission().name.find("CLEAR DEMO") != std::string::npos;
			if (isClearDemo) {
				TriggerGameClear();
			} else {
				isBailout_ = true;
				TriggerGameOver();
			}
			return;
		}
	} else {
		flightModel_.SetControlInput(0.0f, 0.0f, 0.0f);
		flightModel_.SetThrottleInput(0.0f);
	}
}

// ============================================================
// 射撃・兵装入力更新
// ============================================================
void StageScene::UpdateCombatFiring(float gameDeltaTime) {
	const bool allowWeapon = MissionManager::GetInstance().IsPlayerWeaponAllowed();
	const bool allowWeaponSwitch = IsGameplayActive() && !isPaused_ && !combatBootSequence_.IsWaitingForSpace();
	const bool canFireWeapon = !isMissionCleared_ && !isMissionFailed_ &&
		sortieIntroTimer_ >= sortieIntroDuration_;

	Player::ControlPermissions perms{};
	perms.allowWeapon = allowWeapon;

	const bool prevMissileSelected = player_.IsMissileSelected();
	const Player::FrameEvents weaponEvents = player_.UpdateWeapons(
		gameDeltaTime,
		currentPlayerCmd_,
		perms,
		allowWeaponSwitch,
		canFireWeapon,
		bulletManager_,
		missileManager_,
		CameraManager::GetInstance()->GetActiveCamera());
	if (player_.IsMissileSelected() != prevMissileSelected) {
		GameSound::GetInstance()->PlayWeaponSwitch();
	}
	if (weaponEvents.firedGunThisFrame) {
		GameSound::GetInstance()->PlayGunShot();
	}
	if (weaponEvents.firedMissileThisFrame) {
		GameSound::GetInstance()->PlayMissileLaunch();
	}

	frameActionTelemetry_.weaponSwitched = (player_.IsMissileSelected() != prevMissileSelected);
	frameActionTelemetry_.isMissileSelected = player_.IsMissileSelected();
	frameActionTelemetry_.firedGun = weaponEvents.firedGunThisFrame;
	frameActionTelemetry_.firedMissile = weaponEvents.firedMissileThisFrame;
}

// ============================================================
// 機体物理・翼端エフェクト更新
// ============================================================
void StageScene::UpdateFlightAndEffects(float gameDeltaTime) {
	// 環境の更新
	environmentManager_.Update(CameraManager::GetInstance()->GetActiveCamera(), gameDeltaTime);

	// クリア画面用の実飛行軌跡を記録
	const Vector3 curPos = flightModel_.GetPosition();
	if (!isMissionCleared_ && !isGameOver_) {
		auto& traj = GameResult::GetInstance().flightTrajectory;
		if (traj.empty() || (traj.size() < 6000 && (missionElapsedTime_ - traj.back().timeSec) >= 0.05f)) {
			TrajectorySample sample;
			sample.pos = curPos;
			sample.forward = flightModel_.GetForwardDirection();
			sample.up = flightModel_.GetUpDirection();
			sample.timeSec = missionElapsedTime_;
			traj.push_back(sample);
		}

		auto& unitTrajs = GameResult::GetInstance().unitTrajectories;
		const auto& enemies = enemyManager_.GetEnemies();
		if (unitTrajs.size() < enemies.size()) {
			unitTrajs.resize(enemies.size());
		}
		for (size_t i = 0; i < enemies.size(); ++i) {
			const Enemy* enemy = enemies[i].get();
			if (!enemy || !enemy->IsAircraftForDebrief()) {
				continue;
			}
			auto& ut = unitTrajs[i];
			if (ut.samples.empty()) {
				ut.faction = enemy->GetTacticalFaction();
				switch (ut.faction) {
				case TacticalFaction::Ally:    ut.callsign = "ALLY"; break;
				case TacticalFaction::Unknown: ut.callsign = "UNKNOWN"; break;
				default:                       ut.callsign = "HOSTILE"; break;
				}
			}

			if (!enemy->IsAlive() && !ut.isDestroyed) {
				ut.isDestroyed = true;
				ut.destroyedTimeSec = missionElapsedTime_;
				if (ut.samples.size() < 2000) {
					TrajectorySample finalSample;
					finalSample.pos = enemy->GetPosition();
					finalSample.forward = enemy->GetTrajectoryForward();
					finalSample.up = enemy->GetTrajectoryUp();
					finalSample.timeSec = missionElapsedTime_;
					ut.samples.push_back(finalSample);
				}
			}

			if (enemy->IsRenderActive()) {
				if (ut.samples.empty() || (ut.samples.size() < 2000 && (missionElapsedTime_ - ut.samples.back().timeSec) >= 0.12f)) {
					TrajectorySample uSample;
					uSample.pos = enemy->GetPosition();
					uSample.forward = enemy->GetTrajectoryForward();
					uSample.up = enemy->GetTrajectoryUp();
					uSample.timeSec = missionElapsedTime_;
					ut.samples.push_back(uSample);
				}
			}
		}
	}

	// 飛行モデルの更新
	if (isFreeFlightMode_) {
		flightModel_.SetGroundElevation(0.0f);
		flightModel_.SetWaterSurface(false, 0.0f, 0.0f);
	} else if (terrainChunkManager_ && terrainChunkManager_->IsLoaded()) {
		const auto surf = terrainChunkManager_->QuerySurfaceAt(curPos.x, curPos.z, -485.0f);
		float deckY = 0.0f;
		float effectiveLandY = surf.landY;
		if (airfieldManager_.QueryDeckHeightAt(curPos.x, curPos.z, deckY)) {
			effectiveLandY = (std::max)(effectiveLandY, deckY);
		}
		flightModel_.SetGroundElevation(effectiveLandY);
		flightModel_.SetWaterSurface(
			surf.type == TerrainChunkManager::SurfaceType::Water && effectiveLandY < surf.waterY,
			surf.waterY,
			surf.waterDepth);

		// War Thunder 風: 超低空水面飛行のウォータースプレー & 着水柱エフェクト
		if (!isGameOver_ && surf.type == TerrainChunkManager::SurfaceType::Water) {
			const float altAboveWater = curPos.y - surf.waterY;
			const float acSpeed = flightModel_.GetSpeed();
			if (flightModel_.IsInWaterContact()) {
				ParticleParameters splash;
				splash.minVelocity = { -18.0f, 12.0f, -18.0f };
				splash.maxVelocity = { 18.0f, 45.0f, 18.0f };
				splash.randomPositionRange = 3.5f;
				splash.minColor = { 0.85f, 0.93f, 1.0f, 0.75f };
				splash.maxColor = { 0.96f, 0.99f, 1.0f, 0.90f };
				splash.minLifeTime = 0.6f;
				splash.maxLifeTime = 1.4f;
				splash.minScale = 1.5f;
				splash.maxScale = 4.2f;
				splash.endScale = 7.5f;
				splash.fadeOut = true;
				ParticleManager::GetInstance()->Emit("Vortex", { curPos.x, surf.waterY + 0.5f, curPos.z }, splash, 12);
			} else if (altAboveWater > 0.2f && altAboveWater < 15.0f && acSpeed > 40.0f) {
				float intensity = (1.0f - altAboveWater / 15.0f) * (std::min)(1.0f, acSpeed / 120.0f);
				ParticleParameters spray;
				spray.minVelocity = { -6.0f, 2.0f, -6.0f };
				spray.maxVelocity = { 6.0f, 9.0f * intensity + 2.0f, 6.0f };
				spray.randomPositionRange = 2.0f;
				spray.minColor = { 0.90f, 0.96f, 1.0f, 0.30f * intensity };
				spray.maxColor = { 0.98f, 1.00f, 1.0f, 0.48f * intensity };
				spray.minLifeTime = 0.35f;
				spray.maxLifeTime = 0.65f;
				spray.minScale = 0.8f;
				spray.maxScale = 1.8f;
				spray.endScale = 3.6f;
				spray.fadeOut = true;
				ParticleManager::GetInstance()->Emit("Vortex", { curPos.x, surf.waterY + 0.3f, curPos.z }, spray, 3);
			}
		}
	}
	if (wasInSortieIntro_ && sortieIntroTimer_ >= sortieIntroDuration_) {
		wasInSortieIntro_ = false;
		const bool startOnGround = MissionManager::GetInstance().GetCurrentMission().playerStartOnGround;
		if (isFreeFlightMode_ && !startOnGround) {
			constexpr float kFreeFlightInitialSpeed = 400.0f / 3.6f;
			flightModel_.SetVelocity(Multiply(kFreeFlightInitialSpeed, flightModel_.GetForwardDirection()));
			player_.ApplyThrottleImmediate(player_.GetThrottle());
		}
		if (!isGameOver_ && !isMissionCleared_) {
			flightModel_.SetInvulnerable(false);
		}
	}

	if (!combatBootSequence_.IsWaitingForSpace()) {
		flightModel_.Update(gameDeltaTime);
	}

	// 現フレームの姿勢を先にビジュアルへ同期し、切断破片の位置・姿勢ズレを防ぐ
	aircraftVisualModel_.Update(flightModel_.GetWorldMatrix(), 0.0f);

	// 部位破壊イベントのチェックと破片放出
	CheckPartDestructionEvents();

	// ビジュアルモデルの動翼・フラップ・エアブレーキ・降着装置ボーン状態を同期
	{
		const auto& af = flightModel_.GetAirframe();
		const auto& noseLeg = flightModel_.GetGearLegState(GearLeg::Nose);
		const auto& mainLLeg = flightModel_.GetGearLegState(GearLeg::MainL);
		const auto& mainRLeg = flightModel_.GetGearLegState(GearLeg::MainR);

		AircraftVisualModel::ControlSurfaceState ctrlState{};
		ctrlState.pitch = flightModel_.GetPitchInput();
		ctrlState.roll = flightModel_.GetRollInput();
		ctrlState.yaw = flightModel_.GetYawInput();
		ctrlState.flap = flightModel_.GetFlapPosition();
		ctrlState.airBrake = flightModel_.GetAirBrakePosition();
		ctrlState.gear = flightModel_.GetGearPosition();
		ctrlState.canopy = 0.0f;
		ctrlState.throttle = flightModel_.GetCurrentThrottle();
		ctrlState.wheelSpinRadLegs[0] = noseLeg.wheelSpinRad;
		ctrlState.wheelSpinRadLegs[1] = mainLLeg.wheelSpinRad;
		ctrlState.wheelSpinRadLegs[2] = mainRLeg.wheelSpinRad;
		ctrlState.wheelSpinRad = (mainLLeg.wheelSpinRad + mainRLeg.wheelSpinRad) * 0.5f;
		ctrlState.oleoCompression[0] = noseLeg.compression;
		ctrlState.oleoCompression[1] = mainLLeg.compression;
		ctrlState.oleoCompression[2] = mainRLeg.compression;
		ctrlState.noseSteerRad = noseLeg.steerAngleRad;
		ctrlState.mach = flightModel_.GetSpeed() / 340.0f;
		aircraftVisualModel_.SetControlSurfaceState(ctrlState);

		// 地上滑走・接地・ブレーキスリップ・胴体擦過 VFX / SE / カメラシェイク
		static bool sScrapeLightActive = false;
		Camera* activeCam = CameraManager::GetInstance()->GetActiveCamera();
		ParticleManager* pm = ParticleManager::GetInstance();
		const float touchdownImp = flightModel_.GetFrameTouchdownImpulse();
		if (touchdownImp > 0.05f && !isGameOver_) {
			const float impNorm = std::clamp(touchdownImp / 3000.0f, 0.15f, 1.0f);
			GameSound::GetInstance()->PlayTouchdown(impNorm);
			if (activeCam) {
				activeCam->Shake(0.10f + 0.12f * impNorm, 0.25f + 0.65f * impNorm);
			}
			if (pm) {
				const uint32_t legMask = flightModel_.GetFrameTouchdownLegMask();
				const GearLeg legs[3] = { GearLeg::Nose, GearLeg::MainL, GearLeg::MainR };
				for (int i = 0; i < 3; ++i) {
					if ((legMask & (1u << i)) == 0u) { continue; }
					const auto& legState = flightModel_.GetGearLegState(legs[i]);
					const bool isDirt = (legState.surfaceMaterial == SurfaceMaterial::DirtGrass);
					ParticleParameters puff{};
					puff.minVelocity = { -0.125f, 0.025f, -0.125f };
					puff.maxVelocity = { 0.125f, 0.15f, 0.125f };
					puff.randomPositionRange = 0.25f;
					puff.minColor = isDirt ? Vector4{ 0.52f, 0.44f, 0.32f, 0.45f } : Vector4{ 0.88f, 0.90f, 0.92f, 0.48f };
					puff.maxColor = isDirt ? Vector4{ 0.64f, 0.55f, 0.40f, 0.62f } : Vector4{ 0.96f, 0.98f, 1.00f, 0.65f };
					puff.minLifeTime = 0.175f;
					puff.maxLifeTime = 0.35f;
					puff.minScale = 0.45f;
					puff.maxScale = 0.85f;
					puff.endScale = 2.2f;
					puff.fadeOut = true;
					pm->Emit("Vortex", legState.contactWorldPos, puff, 80);
				}
			}
		}

		if (flightModel_.WasDragChuteJustDeployed()) {
			GameSound::GetInstance()->PlayDragChuteDeploy();
			if (activeCam) {
				activeCam->Shake(0.16f, 0.45f);
			}
		}

		// 高推力＋ブレーキ押下時のタイヤスリップ白煙
		const float brakeSmoke = flightModel_.GetFrameBrakeSmokeIntensity();
		if (brakeSmoke > 0.12f && pm && !isGameOver_) {
			const auto& lLeg = flightModel_.GetGearLegState(GearLeg::MainL);
			const auto& rLeg = flightModel_.GetGearLegState(GearLeg::MainR);
			const FlightModel::GearLegState* mainPair[2] = { &lLeg, &rLeg };
			for (const FlightModel::GearLegState* ls : mainPair) {
				if (!ls->onGround || ls->broken) { continue; }
				ParticleParameters smoke{};
				smoke.minVelocity = { -0.07f, 0.02f, -0.07f };
				smoke.maxVelocity = { 0.07f, 0.11f, 0.07f };
				smoke.randomPositionRange = 0.18f;
				smoke.minColor = { 0.88f, 0.90f, 0.94f, 0.32f * brakeSmoke };
				smoke.maxColor = { 0.98f, 0.99f, 1.00f, 0.50f * brakeSmoke };
				smoke.minLifeTime = 0.15f;
				smoke.maxLifeTime = 0.30f;
				smoke.minScale = 0.35f;
				smoke.maxScale = 0.65f;
				smoke.endScale = 1.6f;
				smoke.fadeOut = true;
				pm->Emit("Vortex", ls->contactWorldPos, smoke, 20);
			}
		}

		// 未舗装路滑走の砂煙ダスト
		const float dirtDust = flightModel_.GetFrameDirtDustIntensity();
		if (dirtDust > 0.08f && pm && !isGameOver_) {
			const FlightModel::GearLegState* legsPtr[3] = { &noseLeg, &mainLLeg, &mainRLeg };
			for (const FlightModel::GearLegState* ls : legsPtr) {
				if (!ls->onGround || ls->broken || ls->surfaceMaterial != SurfaceMaterial::DirtGrass) { continue; }
				ParticleParameters dust{};
				dust.minVelocity = { -0.11f, 0.03f, -0.11f };
				dust.maxVelocity = { 0.11f, 0.16f, 0.11f };
				dust.randomPositionRange = 0.35f;
				dust.minColor = { 0.50f, 0.42f, 0.30f, 0.28f * dirtDust };
				dust.maxColor = { 0.62f, 0.54f, 0.38f, 0.45f * dirtDust };
				dust.minLifeTime = 0.225f;
				dust.maxLifeTime = 0.425f;
				dust.minScale = 0.6f;
				dust.maxScale = 1.2f;
				dust.endScale = 2.8f;
				dust.fadeOut = true;
				pm->Emit("Vortex", ls->contactWorldPos, dust, 20);
			}
		}

		// 滑走路面粗さによる微細振動シェイク
		const float rollIntensity = flightModel_.GetFrameRollRoughness() * std::clamp(flightModel_.GetFrameRollSpeed() / 60.0f, 0.0f, 1.0f);
		if (flightModel_.IsOnGround() && rollIntensity > 0.04f && activeCam && !isGameOver_) {
			activeCam->Shake(0.04f, 0.14f * rollIntensity);
		}

		// 胴体着陸・擦過時の火花＆黒煙＆動的ライト
		const float scrapeInt = flightModel_.GetFrameScrapeIntensity();
		if (scrapeInt > 0.08f && !isGameOver_) {
			const Vector3& scrapePos = flightModel_.GetFrameScrapeWorldPos();
			const Vector3 revDir = Multiply(-1.0f, flightModel_.GetForwardDirection());
			if (pm) {
				ParticleParameters spark{};
				spark.minVelocity = Add(Multiply(0.30f, revDir), { -0.125f, 0.075f, -0.125f });
				spark.maxVelocity = Add(Multiply(0.90f, revDir), { 0.125f, 0.275f, 0.125f });
				spark.randomPositionRange = 0.4f;
				spark.minColor = { 1.00f, 0.72f, 0.18f, 0.90f };
				spark.maxColor = { 1.00f, 0.92f, 0.45f, 1.00f };
				spark.minLifeTime = 0.07f;
				spark.maxLifeTime = 0.16f;
				spark.minScale = 0.12f;
				spark.maxScale = 0.24f;
				spark.endScale = 0.03f;
				spark.fadeOut = true;
				spark.isStretched = true;
				spark.stretchFactor = 5.0f;
				spark.stretchDir = revDir;
				pm->Emit("Vortex", scrapePos, spark, (scrapeInt > 0.45f) ? 60 : 40);

				ParticleParameters darkSmoke{};
				darkSmoke.minVelocity = { -0.075f, 0.04f, -0.075f };
				darkSmoke.maxVelocity = { 0.075f, 0.14f, 0.075f };
				darkSmoke.randomPositionRange = 0.4f;
				darkSmoke.minColor = { 0.18f, 0.18f, 0.18f, 0.28f * scrapeInt };
				darkSmoke.maxColor = { 0.32f, 0.32f, 0.32f, 0.45f * scrapeInt };
				darkSmoke.minLifeTime = 0.225f;
				darkSmoke.maxLifeTime = 0.425f;
				darkSmoke.minScale = 0.55f;
				darkSmoke.maxScale = 1.05f;
				darkSmoke.endScale = 2.4f;
				darkSmoke.fadeOut = true;
				pm->Emit("Vortex", scrapePos, darkSmoke, 20);
			}
			if (activeCam) {
				activeCam->Shake(0.06f, 0.24f * scrapeInt);
			}
			if (PointLight* pLight = Object3dCommon::GetInstance()->GetPointLightData()) {
				if (!sScrapeLightActive && pLight->intensity < 3.0f) {
					pLight->position = scrapePos;
					pLight->color = { 1.0f, 0.58f, 0.15f, 1.0f };
					pLight->intensity = 2.8f * scrapeInt;
					pLight->radius = 9.0f;
					sScrapeLightActive = true;
				} else if (sScrapeLightActive && pLight->intensity <= 3.0f) {
					pLight->position = scrapePos;
					pLight->color = { 1.0f, 0.58f, 0.15f, 1.0f };
					pLight->intensity = 2.8f * scrapeInt;
					pLight->radius = 9.0f;
				}
			}
		} else if (sScrapeLightActive) {
			if (PointLight* pLight = Object3dCommon::GetInstance()->GetPointLightData()) {
				if (pLight->intensity <= 3.0f) {
					pLight->intensity = 0.0f;
				}
			}
			sScrapeLightActive = false;
		}
		(void)af;
	}

	// ビジュアルモデルの更新
	aircraftVisualModel_.Update(flightModel_.GetWorldMatrix(), gameDeltaTime);

	// 自機アフターバーナーの更新 (WEP時のみ点火)
	if (afterburner_) {
		const float abIntensity = flightModel_.GetAfterburnerIntensity();
		afterburner_->Update(gameDeltaTime, abIntensity);
		if (!isGameOver_ && (combatBootSequence_.IsFinished() || sortieIntroTimer_ >= 4.50f)) {
			afterburnerParticles_.Update(
				gameDeltaTime,
				*afterburner_,
				flightModel_.GetWorldMatrix(),
				flightModel_.GetVelocity(),
				abIntensity);
		} else {
			afterburnerParticles_.Reset();
		}
	}

	// 破片オブジェクト群の物理シミュレーション更新
	DebrisManager::GetInstance()->Update(gameDeltaTime);

	// 破断箇所から尾を引くベイパー・燃料ミスト・残留火花の更新
	UpdateBreakSiteTrails(gameDeltaTime);

	// Blender MCP リアルタイム同期の更新
	TerrainSyncManager::GetInstance()->Update();

	const float currentG = flightModel_.GetCurrentG();
	const Vector3 aircraftPos = flightModel_.GetPosition();
	const Vector3 right = flightModel_.GetRightDirection();
	const Vector3 forward = flightModel_.GetForwardDirection();

	// --- 高速飛行時のスピード感演出 ---
	float curSpeed = flightModel_.GetSpeed();
	if (curSpeed > 135.0f && !isGameOver_) { // 約480km/h以上
		float shakeFactor = std::clamp((curSpeed - 135.0f) / 100.0f, 0.0f, 1.0f);

		// 自機前方の空間を高速で後方へ通り過ぎるスピードダスト
		if ((rand() % 100) < static_cast<int>(40 * shakeFactor)) {
			Vector3 streamSpawn = Add(aircraftPos, Multiply(16.0f + (rand() % 14), forward));
			streamSpawn = Add(streamSpawn, Multiply((rand() % 24 - 12) * 1.0f, right));
			streamSpawn = Add(streamSpawn, Multiply((rand() % 16 - 8) * 1.0f, flightModel_.GetUpDirection()));

			ParticleParameters streamParams;
			streamParams.minVelocity = Multiply(-0.95f * curSpeed, forward);
			streamParams.maxVelocity = Multiply(-1.05f * curSpeed, forward);
			streamParams.minColor = { 0.85f, 0.95f, 1.0f, 0.35f };
			streamParams.maxColor = { 0.95f, 1.0f, 1.0f, 0.65f };
			streamParams.minLifeTime = 0.20f;
			streamParams.maxLifeTime = 0.35f;
			streamParams.minScale = 0.06f;
			streamParams.maxScale = 0.12f;
			streamParams.endScale = 0.02f;
			streamParams.fadeOut = true;
			streamParams.isStretched = true;
			streamParams.stretchFactor = 16.0f;
			streamParams.stretchDir = Multiply(-1.0f, forward);
			ParticleManager::GetInstance()->Emit("Vortex", streamSpawn, streamParams, 1);
		}
	}

	// --- GPUパーティクル連携エフェクト群の更新 ---
	{
		const Vector3 acUp = flightModel_.GetUpDirection();
		const Vector3 acVel = flightModel_.GetVelocity();

		// 1. 航空機ウェイク場（翼端渦＆ジェット排気）＋極地吹雪／氷晶ダスト更新
		AmbientWeatherSystem::WakeSource wake{};
		wake.position = aircraftPos;
		wake.velocity = acVel;
		wake.forward = forward;
		wake.right = right;
		wake.halfWingspan = 4.50f;
		wake.currentG = currentG;
		wake.throttle = flightModel_.GetCurrentThrottle();
		wake.afterburnerIntensity = flightModel_.GetAfterburnerIntensity();
		wake.active = !isGameOver_;
		ambientWeather_.SubmitWakeSource(0u, wake);

		Camera* activeCam = CameraManager::GetInstance()->GetActiveCamera();
		const Vector3 weatherCenter = activeCam ? activeCam->GetTranslate() : aircraftPos;
		ambientWeather_.Update(gameDeltaTime, weatherCenter);

		// 2. カウンターメジャー（チャフ＆フレア）更新
		player_.UpdateSystems(gameDeltaTime, false);

		// 3. 高G主翼上面ベイパークラウド・遷音速ベイパー・音速突破ソニックブーム更新
		if (!isGameOver_) {
			AeroVaporSystem::AircraftAeroState aero{};
			aero.position = aircraftPos;
			aero.velocity = acVel;
			aero.forward = forward;
			aero.right = right;
			aero.up = acUp;
			aero.speed = curSpeed;
			aero.currentG = currentG;
			aero.aoaRad = flightModel_.GetCurrentAoA();
			aero.criticalAoARad = flightModel_.GetAirframe().GetCriticalAoA();
			aero.halfWingspan = 4.50f;
			aero.isStalling = flightModel_.IsStalling();
			aeroVapor_.Update(gameDeltaTime, aero);

			if (aeroVapor_.ConsumeSonicBoomTriggered() && activeCam) {
				activeCam->Shake(0.35f, 1.8f);
			}
		}
	}
}

// ============================================================
// 戦闘・敵・ミッション・当たり判定更新
// ============================================================
void StageScene::ApplyMissionLiveSyncUpdate() {
	if (MissionManager::GetInstance().GetCurrentMission().name.find("CLEAR DEMO") != std::string::npos) {
		return;
	}
	MissionData liveData{};
	std::string livePath;
	bool restartRequested = false;
	if (!MissionSyncManager::GetInstance()->ConsumePendingUpdate(liveData, livePath, restartRequested)) {
		return;
	}

	auto& missionManager = MissionManager::GetInstance();
	missionManager.ApplyLiveMissionData(liveData, livePath);
	SyncAirfieldsAndTerrain(liveData);

	if (restartRequested) {
		GameResult::GetInstance().isRetry = true;
		Restart();
		return;
	}

	if (combatBootSequence_.IsWaitingForSpace()) {
		Vector3 syncPos = liveData.playerPosition;
		if (liveData.playerStartOnGround) {
			float landY = terrainChunkManager_ && terrainChunkManager_->IsLoaded()
				? terrainChunkManager_->GetTerrainHeightAt(syncPos.x, syncPos.z, syncPos.y)
				: syncPos.y;
			float deckY = 0.0f;
			if (airfieldManager_.QueryDeckHeightAt(syncPos.x, syncPos.z, deckY)) {
				landY = (std::max)(landY, deckY);
			}
			syncPos.y = landY + flightModel_.GetAirframe().GetGearHeight();
			flightModel_.SetGroundElevation(landY);
			flightModel_.ForceGearExtended();
			flightModel_.SetVelocity({ 0.0f, 0.0f, 0.0f });
			player_.ResetForSortie(0.0f, flightModel_.GetForwardDirection(), true);
		}
		flightModel_.SetPosition(syncPos);
		const float yawRad = liveData.playerYawDeg * StageRadioDefaults::kDegToRad;
		const float halfYaw = yawRad * StageRadioDefaults::kHalfAngleFactor;
		flightModel_.SetOrientation({
			StageRadioDefaults::kZeroTimeLimit,
			std::sin(halfYaw),
			StageRadioDefaults::kZeroTimeLimit,
			std::cos(halfYaw)
		});
		if (liveData.playerStartOnGround) {
			flightModel_.SetVelocity({ 0.0f, 0.0f, 0.0f });
			player_.ResetForSortie(0.0f, flightModel_.GetForwardDirection(), true);
		}
		player_.ResetMouseAimToForward();
	}

	static const std::vector<EnemySpawnData> kEmptyAir = {};
	static const std::vector<GroundEnemySpawnData> kEmptyGround = {};
	missileManager_.Clear();
	missileManager_.ResetSeeker();
	enemyManager_.SetWaypointPaths(liveData.waypointPaths);
	enemyManager_.SetTerrainChunkManager(terrainChunkManager_);
	enemyManager_.Initialize(
		enableEnemies_ ? liveData.enemies : kEmptyAir,
		aircraftConfig_.GetAirframe(),
		aircraftConfig_.GetEngine(),
		aircraftConfig_.GetGunpod(),
		&flightModel_,
		&bulletManager_,
		enableEnemies_ ? liveData.groundEnemies : kEmptyGround
	);
	missionManager.BindEnemyManager(&enemyManager_);
	missionManager.ResetRuntimeState();
}

void StageScene::UpdateCombatAndMission(float gameDeltaTime) {
	// ブリーフィング中のSPACEキー入力待機中は戦闘処理・敵更新・目標評価を完全停止
	if (combatBootSequence_.IsWaitingForSpace()) {
		return;
	}

	if (hitMarkerTimer_ > 0.0f) {
		hitMarkerTimer_ = (std::max)(0.0f, hitMarkerTimer_ - gameDeltaTime);
	}

	if (gameDeltaTime > 0.0001f) {
		player_.GetGunPod().Update(gameDeltaTime);
		bulletManager_.Update(gameDeltaTime);
		enemyManager_.Update(gameDeltaTime);

		const bool seekerEnabled =
			player_.IsMissileSelected() &&
			MissionManager::GetInstance().IsPlayerWeaponAllowed() &&
			IsGameplayActive() &&
			!isPaused_;
		const MissileLauncher* launcher = player_.GetMissileLauncher();
		const int remainingMissiles = launcher ? launcher->GetCurrentMissiles() : 0;
		missileManager_.UpdateSeeker(
			gameDeltaTime,
			seekerEnabled,
			remainingMissiles,
			flightModel_.GetPosition(),
			flightModel_.GetForwardDirection(),
			enemyManager_
		);
		missileManager_.Update(gameDeltaTime, enemyManager_, isFreeFlightMode_ ? nullptr : terrainChunkManager_);
	}

	if (enemyManager_.GetLastHitMarkerTriggered()) {
		hitMarkerTimer_ = 0.22f;
	}

	auto& missionManager = MissionManager::GetInstance();
	for (const auto& enemy : enemyManager_.GetEnemies()) {
		if (!enemy) { continue; }
		const std::string brokenLog = enemy->ConsumeBrokenPartLog();
		if (!brokenLog.empty()) {
			missionManager.PushSystemLog("SYS", brokenLog, false);
		}
	}

	// ミッション目標 & トリガー評価
	const auto& activeMission = missionManager.GetCurrentMission();
	if (IsGameplayActive()) {
		if (activeMission.minAmmoReserve > 0 && player_.GetGunPod().GetCurrentAmmo() < activeMission.minAmmoReserve) {
			player_.GetGunPod().ReplenishAmmo();
		}
		if (activeMission.autoReplenishMissiles) {
			if (MissileLauncher* launcher = player_.GetMissileLauncher();
			    launcher && launcher->GetCurrentMissiles() <= 0 && missileManager_.GetActiveMissileCount() == 0) {
				launcher->ReplenishMissiles();
			}
		}
		if (activeMission.autoReplenishCountermeasures &&
		    player_.GetCountermeasures().GetRemainingAmmo() < 6) {
			player_.GetCountermeasures().Replenish();
		}

		bool aimMovedThisFrame = false;
		Input* input = Input::GetInstance();
		if (input && input->IsCursorLocked()) {
			const Input::MouseMove rawMove = input->GetMouseMove();
			if (std::abs(rawMove.lX) >= 1 || std::abs(rawMove.lY) >= 1) {
				aimMovedThisFrame = true;
			}
		}
		const Vector3 curAimDir = player_.GetMouseAimController().GetTargetDirection();
		if (!hasPrevAimDir_) {
			prevAimDir_ = curAimDir;
			hasPrevAimDir_ = true;
		} else {
			if (MyMath::Length(Subtract(curAimDir, prevAimDir_)) >= 0.0025f) {
				aimMovedThisFrame = true;
			}
			prevAimDir_ = curAimDir;
		}

		frameActionTelemetry_.throttle = player_.GetThrottle();
		frameActionTelemetry_.isWepActive = flightModel_.IsWepActive();
		frameActionTelemetry_.aimMoved = aimMovedThisFrame;
		frameActionTelemetry_.isMissileSelected = player_.IsMissileSelected();
		frameActionTelemetry_.missileLocked = missileManager_.IsLocked();
		frameActionTelemetry_.isOnGround = flightModel_.IsOnGround() || flightModel_.IsBellyOnGround();
		frameActionTelemetry_.speedMps = flightModel_.GetSpeed();
		if (input) {
			frameActionTelemetry_.cameraZoomToggled = input->TriggerMouse(1);
			frameActionTelemetry_.freeViewHeld = input->PushKey(DIK_C);
		}

		missionManager.EvaluateObjectives(
			flightModel_.GetPosition(),
			playerHP_,
			enemyManager_.GetDestroyedCount(),
			enemyManager_.IsAllDestroyed(),
			missionElapsedTime_,
			&enemyManager_,
			gameDeltaTime,
			player_.GetThrottle(),
			aimMovedThisFrame,
			radioCommunicator_.IsActive(),
			&frameActionTelemetry_
		);
		missionManager.EvaluateTriggers(
			flightModel_.GetPosition(),
			playerHP_,
			enemyManager_.GetDestroyedCount(),
			missionElapsedTime_,
			&enemyManager_,
			gameDeltaTime
		);
	}
	missionManager.UpdateMessages(gameDeltaTime);
	if (missionManager.ConsumePendingIgniteOutpost()) {
		enemyManager_.IgniteLastWatchtower();
	}
	if (enableEnemies_) {
		const std::vector<EnemySpawnData> pendingAir = missionManager.PopPendingEnemySpawns();
		if (!pendingAir.empty()) {
			enemyManager_.SpawnAirEnemies(pendingAir);
		}
		const std::vector<GroundEnemySpawnData> pendingGround = missionManager.PopPendingGroundEnemySpawns();
		if (!pendingGround.empty()) {
			enemyManager_.SpawnGroundEnemies(pendingGround);
		}
	} else {
		(void)missionManager.PopPendingEnemySpawns();
		(void)missionManager.PopPendingGroundEnemySpawns();
	}
	UpdateRadioCommunications(gameDeltaTime);

	// 衝突判定
	if (!isGameOver_) {
		collisionSystem_.ClearAll();
		collisionSystem_.Register(&playerBody_);

		for (auto& bullet : bulletManager_.GetBullets()) {
			collisionSystem_.Register(&bullet);
		}
		for (auto& missile : missileManager_.GetMissiles()) {
			collisionSystem_.Register(&missile);
		}
		for (auto* enemy : enemyManager_.GetAliveEnemies()) {
			collisionSystem_.Register(enemy);
		}
		for (auto* groundEnemy : enemyManager_.GetAliveGroundEnemies()) {
			collisionSystem_.Register(groundEnemy);
		}
		collisionSystem_.UpdateAll();
	}

	// クリア判定
	if (!isFreeFlightMode_ && !isMissionCleared_ && !isMissionFailed_) {
		if (missionManager.IsTriggerMissionFail() || missionManager.IsAnyPrimaryObjectiveFailed()) {
			TriggerGameOver();
		} else if (missionManager.IsTriggerMissionComplete() || missionManager.AreAllPrimaryObjectivesCompleted()) {
			if (activeMission.fadeOutOnClear) {
				clearFadeOutActive_ = true;
				clearFadeOutTimer_ = 0.0f;
				isMissionCleared_ = true;
			} else {
				TriggerGameClear();
			}
		} else if (activeMission.objectives.empty() && enemyManager_.IsAllDestroyed()) {
			TriggerGameClear();
		}
	}
	if (false) {
		TriggerGameClear();
	}

	// 機体壊滅判定
	if (!isMissionFailed_ && flightModel_.GetAirframe().IsDestroyed()) {
		TriggerGameOver();
	}
}

// ============================================================
// カメラ・スカイボックス更新
// ============================================================
void StageScene::UpdateRadioCommunications(float gameDeltaTime) {
	auto& missionManager = MissionManager::GetInstance();
	std::vector<RadioMessage> pendingRadio = missionManager.PopPendingRadioMessages();
	for (const auto& msg : pendingRadio) {
		radioCommunicator_.Enqueue(msg);
	}

	if (sortieIntroTimer_ < sortieIntroDuration_ ||
	    isGameOver_ ||
	    isMissionCleared_ ||
	    GetEndSequence() != StageEndSequence::kNone) {
		return;
	}

	const bool suppressGenericRadio =
		missionManager.HasRadioDialogueTriggers() ||
		missionManager.GetCurrentMission().disableGenericRadio;

	if (!hasSentSortieRadio_) {
		hasSentSortieRadio_ = true;
		if (!suppressGenericRadio && !radioCommunicator_.IsActive()) {
			radioCommunicator_.Enqueue(
				StageRadioDefaults::kAwacsName,
				StageRadioDefaults::kSortieDialogue,
				RadioFaction::Awacs);
		}
	}

	const int destroyedCount = enemyManager_.GetDestroyedCount();
	if (destroyedCount > lastRadioKillCount_) {
		lastRadioKillCount_ = destroyedCount;
		if (!suppressGenericRadio && pendingRadio.empty() && !enemyManager_.IsAllDestroyed()) {
			const bool isWingmanLine =
				((destroyedCount % StageRadioDefaults::kAlternateModulo) == StageRadioDefaults::kEvenRemainder);
			if (isWingmanLine) {
				radioCommunicator_.Enqueue(
					StageRadioDefaults::kWingmanName,
					StageRadioDefaults::kKillWingmanDialogue,
					RadioFaction::Ally);
			} else {
				radioCommunicator_.Enqueue(
					StageRadioDefaults::kAwacsName,
					StageRadioDefaults::kKillAwacsDialogue,
					RadioFaction::Awacs);
			}
		}
	}

	if (!suppressGenericRadio && !hasSentDamageWarningRadio_ && playerMaxHP_ > RadioDefaults::kZero) {
		const float hpRatio = playerHP_ / playerMaxHP_;
		if (hpRatio > RadioDefaults::kZero && hpRatio <= StageRadioDefaults::kCriticalHpRatioThreshold) {
			hasSentDamageWarningRadio_ = true;
			radioCommunicator_.Interrupt(
				StageRadioDefaults::kAwacsName,
				StageRadioDefaults::kCriticalDamageDialogue,
				RadioFaction::Awacs);
		}
	}

	radioCommunicator_.Update(gameDeltaTime);
}

void StageScene::UpdateCamera(float gameDeltaTime) {
	Vector3 pos = flightModel_.GetPosition();
	Vector3 euler = PlayerCamera::QuaternionToEuler(flightModel_.GetOrientation());

	aircraftObject_->SetTranslate(pos);
	aircraftObject_->SetRotate(euler);
	aircraftObject_->Update();

	if (sortieIntroTimer_ < sortieIntroDuration_) {
		combatBootSequence_.Update(gameDeltaTime);

		const bool startOnGround = MissionManager::GetInstance().GetCurrentMission().playerStartOnGround;
		if (combatBootSequence_.IsWaitingForSpace() || startOnGround) {
			sortieIntroTimer_ = combatBootSequence_.IsWaitingForSpace() ? 0.0f : combatBootSequence_.GetTimer();
			flightModel_.SetVelocity({ 0.0f, 0.0f, 0.0f });
		} else {
			sortieIntroTimer_ = combatBootSequence_.GetTimer();
			float introProg = std::clamp(sortieIntroTimer_ / sortieIntroDuration_, 0.0f, 1.0f);

			float boostSpeed = isFreeFlightMode_
				? (400.0f / 3.6f)
				: (22.0f + 28.0f * (1.0f - std::exp(-introProg * 2.2f)));
			flightModel_.SetVelocity(Multiply(boostSpeed, flightModel_.GetForwardDirection()));
		}

		Vector3 forward = flightModel_.GetForwardDirection();
		Vector3 right = flightModel_.GetRightDirection();
		Vector3 up = flightModel_.GetUpDirection();

		if (combatBootSequence_.IsQuickMode()) {
			// クイックリトライ・リスタート時は横からのドローン追従カメラではなく、即座に通常自機追従カメラ視点にする
			playerCamera_.Update(gameDeltaTime, &flightModel_, &player_.GetMouseAimController(), player_.IsMouseAimEnabled());
		} else {
			Vector3 camPos{};
			Vector3 lookTarget{};

			if (sortieIntroTimer_ < 2.30f) {
				float sideT = sortieIntroTimer_ / 2.30f;
				float forwardOffset = 6.0f - 2.0f * sideT;
				Vector3 camOffset = Add(Add(Multiply(forwardOffset, forward), Multiply(13.0f, right)), Multiply(-0.6f, up));
				camPos = Add(pos, camOffset);
				lookTarget = Add(pos, Multiply(2.0f, forward));
			} else {
				float orbitDuration = (std::max)(0.1f, sortieIntroDuration_ - 2.30f);
				float orbitProg = std::clamp((sortieIntroTimer_ - 2.30f) / orbitDuration, 0.0f, 1.0f);
				float smoothOrbit = orbitProg * orbitProg * (3.0f - 2.0f * orbitProg);

				float angle = (3.14159265f * 0.50f) + smoothOrbit * (3.14159265f * 0.50f);
				float dist = 14.0f + 16.0f * smoothOrbit;
				float height = -0.6f + 3.8f * smoothOrbit;

				float localX = dist * std::sin(angle);
				float localZ = -dist * std::cos(angle);
				Vector3 camOffset = Add(Add(Multiply(localZ, forward), Multiply(localX, right)), Multiply(height, up));
				camPos = Add(pos, camOffset);

				Vector3 endLookTarget = Add(pos, Add(Multiply(90.0f, forward), Multiply(3.2f, up)));
				Vector3 startLookTarget = Add(pos, Multiply(2.0f, forward));
				lookTarget = Lerp(startLookTarget, endLookTarget, smoothOrbit);
			}

			if (startOnGround) {
				camPos.y = (std::max)(camPos.y, flightModel_.GetGroundElevation() + 1.5f);
			}
			playerCamera_.SnapTo(camPos, lookTarget);
		}
	} else if (GetEndSequence() == StageEndSequence::kClearTacticalMapZoom) {
		float zoomProg = std::clamp((endSeqTimer_ - 2.8f) / 1.5f, 0.0f, 1.0f);
		float easeZoom = zoomProg * zoomProg;
		Vector3 mapCamPos = { pos.x, pos.y + 25.0f + 1600.0f * easeZoom, pos.z };
		Vector3 mapLookTarget = { pos.x, pos.y, pos.z + 0.1f };
		playerCamera_.SnapTo(mapCamPos, mapLookTarget);
	} else if (isGameOver_ && GetEndSequence() != StageEndSequence::kTimeOverAbort && GetEndSequence() != StageEndSequence::kTimeOverWithdraw) {
		// エースコンバット風 撃墜・炎上追尾カメラ
		Vector3 velDir = gameOverVelocity_;
		Vector3 horizDir = { velDir.x, 0.0f, velDir.z };
		if (Length(horizDir) > 0.1f) {
			horizDir = Normalize(horizDir);
		} else {
			horizDir = { 0.0f, 0.0f, 1.0f };
		}
		Vector3 horizRight = { horizDir.z, 0.0f, -horizDir.x };

		// 時間経過とともに燃え落ちる機体が遠ざかる演出
		float pullProg = std::clamp(endSeqTimer_ / 2.2f, 0.0f, 1.0f);
		float camDist = 28.0f + 12.0f * pullProg;
		float camHeight = 6.5f + 2.5f * (1.0f - pullProg);
		float camSide = 5.5f + 1.5f * std::sin(endSeqTimer_ * 1.6f);

		Vector3 targetCamPos = Add(Add(pos, Multiply(-camDist, horizDir)), Add(Multiply(camSide, horizRight), { 0.0f, camHeight, 0.0f }));
		Vector3 lookTarget = Add(pos, Multiply(0.5f, flightModel_.GetForwardDirection()));

		playerCamera_.SnapTo(targetCamPos, lookTarget);
	} else {
		playerCamera_.Update(gameDeltaTime, &flightModel_, &player_.GetMouseAimController(), player_.IsMouseAimEnabled());
	}

	// 最新フレームのカメラViewProjection行列を自機3DモデルのWVP定数バッファへ即時反映
	aircraftVisualModel_.Update(flightModel_.GetWorldMatrix(), 0.0f);

	if (skybox_) {
		skybox_->Update();
	}
}

// ============================================================
// デバッグUI & レティクルスクリーン投影
// ============================================================
void StageScene::UpdateDebugAndStatusUI(float gameDeltaTime) {
	(void)gameDeltaTime;
#ifdef USE_IMGUI
	Vector3 pos = flightModel_.GetPosition();
	Input* input = Input::GetInstance();

	ImGui::Begin("Flight Model Debug");

	ImGui::Text("=== Status ===");
	ImGui::Text("Position: (%.1f, %.1f, %.1f)", pos.x, pos.y, pos.z);

	Vector3 vel = flightModel_.GetVelocity();
	ImGui::Text("Velocity: (%.1f, %.1f, %.1f)", vel.x, vel.y, vel.z);
	ImGui::Text("Speed: %.1f m/s (%.1f km/h)", flightModel_.GetSpeed(), flightModel_.GetSpeed() * 3.6f);
	ImGui::Text("Altitude: %.1f m", pos.y);

	ImGui::Separator();
	ImGui::Text("=== Flight Data ===");
	ImGui::Text("AoA: %.1f deg | Sideslip: %.1f deg",
		flightModel_.GetCurrentAoA() * 57.2958f,
		flightModel_.GetCurrentSideslip() * 57.2958f);
	ImGui::Text("G-Force: %.1f G", flightModel_.GetCurrentG());
	bool aoaLim = flightModel_.IsAoALimiterEnabled();
	if (ImGui::Checkbox("AoA Limiter (FBW) [Z]", &aoaLim)) {
		flightModel_.SetAoALimiterEnabled(aoaLim);
	}
	if (flightModel_.IsAoALimiterActive()) {
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(0.3f, 0.9f, 1.0f, 1.0f), "[LIMITING]");
	}
	if (flightModel_.IsStalling()) {
		ImGui::TextColored(ImVec4(1, 0, 0, 1), "*** STALL ***");
	}
	if (flightModel_.GetBlackoutFactor() > 0.01f) {
		ImGui::TextColored(ImVec4(0.3f, 0.3f, 0.3f, 1), "Blackout: %.0f%%", flightModel_.GetBlackoutFactor() * 100.0f);
	}
	if (flightModel_.GetRedoutFactor() > 0.01f) {
		ImGui::TextColored(ImVec4(1, 0.2f, 0.2f, 1), "Redout: %.0f%%", flightModel_.GetRedoutFactor() * 100.0f);
	}

	ImGui::Separator();
	ImGui::Text("=== Engine ===");
	const float curThrottle = player_.GetThrottle();
	const bool isThrottleWep = curThrottle > flightModel_.GetNormalThrottleLimit() + 0.005f;
	if (isThrottleWep) {
		ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.20f, 1.0f), "Throttle: %.0f%% [WEP]", curThrottle * 100.0f);
	} else {
		ImGui::Text("Throttle: %.0f%%", curThrottle * 100.0f);
	}
	ImGui::Text("Engine Output: %.0f%%", flightModel_.GetCurrentThrottle() * 100.0f);
	const float abIntensityDbg = flightModel_.GetAfterburnerIntensity();
	if (abIntensityDbg > 0.001f) {
		ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.20f, 1.0f), "Afterburner: ON (%.0f%%)", abIntensityDbg * 100.0f);
	} else {
		ImGui::TextDisabled("Afterburner: OFF (0%%)");
	}
	ImGui::Checkbox("Hold W for WEP (Release -> 100%)", &player_.GetHoldWForWepRef());
	ImGui::Text("Fuel: %.1f kg", flightModel_.GetCurrentFuel());

	ImGui::Separator();
	ImGui::Text("=== Aero Devices ===");
	const char* flapModeLabels[] = { "Raised", "Combat", "Takeoff", "Landing" };
	const int flapIdx = std::clamp(static_cast<int>(flightModel_.GetFlapMode()), 0, 3);
	ImGui::Text("Flap: %s (%.0f%%)%s%s",
		flapModeLabels[flapIdx],
		flightModel_.GetFlapPosition() * 100.0f,
		flightModel_.IsFlapOverspeed() ? " [OVERSPEED]" : "",
		flightModel_.IsFlapDamaged() ? " [DAMAGED]" : "");
	ImGui::Text("AirBrake: %s (%.0f%%)",
		flightModel_.IsAirBrakeDesired() ? "OPEN" : "CLOSED",
		flightModel_.GetAirBrakePosition() * 100.0f);
	ImGui::Text("Gear: %s (%.0f%%)%s%s%s",
		flightModel_.IsGearDesired() ? "DOWN" : "UP",
		flightModel_.GetGearPosition() * 100.0f,
		flightModel_.IsGearOverspeed() ? " [OVERSPEED]" : "",
		flightModel_.IsGearDamaged() ? " [DAMAGED]" : "",
		flightModel_.IsOnGround() ? (flightModel_.IsWheelBrakeActive() ? " [GROUND/BRAKE]" : " [GROUND]") : "");

	ImGui::Separator();
	ImGui::Text("=== Damage Model ===");
	const auto& dm = flightModel_.GetDamageModel();
	for (int i = 0; i < DamageModel::kPartCount; ++i) {
		DamagePart part = static_cast<DamagePart>(i);
		const auto& st = dm.GetPartState(part);
		float hpRatio = st.GetHPRatio();

		ImVec4 color = ImVec4(1.0f - hpRatio, hpRatio, 0.2f, 1.0f);
		if (st.HasFlag(PartStatus::OnFire)) color = ImVec4(1.0f, 0.3f, 0.0f, 1.0f);
		if (st.HasFlag(PartStatus::Destroyed)) color = ImVec4(0.5f, 0.5f, 0.5f, 1.0f);

		std::string statusStr = "";
		if (st.HasFlag(PartStatus::OnFire)) statusStr += " [FIRE]";
		if (st.HasFlag(PartStatus::Leaking)) statusStr += " [LEAK]";
		if (st.HasFlag(PartStatus::Destroyed)) statusStr += " [DESTROYED]";

		ImGui::TextColored(color, "%-18s: %3.0f%% HP%s", DamageModel::GetPartName(part), hpRatio * 100.0f, statusStr.c_str());
	}

	if (ImGui::TreeNode("Destruction Test (War Thunder)")) {
		if (ImGui::Button("Break Left Wing")) {
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Wing_L, 999.0f);
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Wing1_L, 999.0f);
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Wing2_L, 999.0f);
		}
		ImGui::SameLine();
		if (ImGui::Button("Break Right Wing")) {
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Wing_R, 999.0f);
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Wing1_R, 999.0f);
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Wing2_R, 999.0f);
		}
		if (ImGui::Button("Break L Wingtip")) {
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Wing2_L, 999.0f);
		}
		ImGui::SameLine();
		if (ImGui::Button("Break R Wingtip")) {
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Wing2_R, 999.0f);
		}
		if (ImGui::Button("Rip Flaps")) {
			flightModel_.GetAirframe().BreakFlaps(flightModel_.GetFlapPosition() > 0.1f ? -1.0f : 1.0f);
		}
		ImGui::SameLine();
		if (ImGui::Button("Rip Gear")) {
			flightModel_.GetAirframe().BreakGear(flightModel_.GetGearPosition() > 0.1f ? -1.0f : 1.0f);
		}
		if (ImGui::Button("Destroy Engine")) {
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Engine1, 999.0f);
		}
		ImGui::SameLine();
		if (ImGui::Button("Break Rudder/Tail")) {
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Tail, 999.0f);
			flightModel_.GetDamageModel().ProcessHit(DamagePart::Rudder, 999.0f);
		}
		ImGui::TreePop();
	}

	ImGui::Separator();
	ImGui::Text("=== Mass ===");
	ImGui::Text("Total Mass: %.1f kg", flightModel_.GetTotalMass());

	ImGui::Separator();
	ImGui::Text("=== Camera ===");
	ImGui::DragFloat("Distance", &*playerCamera_.GetCameraDistancePtr(), 0.5f, 5.0f, 100.0f);
	ImGui::DragFloat("Height", &*playerCamera_.GetCameraHeightPtr(), 0.5f, 0.0f, 30.0f);
	ImGui::DragFloat("Pos Lag", &*playerCamera_.GetCameraPosLagPtr(), 0.1f, 0.5f, 20.0f);
	ImGui::DragFloat("Look Lag", &*playerCamera_.GetCameraLookLagPtr(), 0.1f, 0.5f, 30.0f);

	ImGui::Separator();
	ImGui::Text("=== Mouse Aim ===");
	const bool mouseAimOn = player_.IsMouseAimEnabled();
	auto& mouseAimCtrl = player_.GetMouseAimController();
	ImGui::Text("Mode: %s", mouseAimOn ? "MOUSE AIM" : "MANUAL");
	if (mouseAimOn) {
		int algoIdx = static_cast<int>(mouseAimCtrl.GetAlgorithmMode());
		const char* algoNames[] = {
			"Virtual Instructor (WT)",
			"Virtual Instructor + Predictor",
			"Legacy PID"
		};
		if (ImGui::Combo("Algorithm", &algoIdx, algoNames, 3)) {
			mouseAimCtrl.SetAlgorithmMode(static_cast<MouseAimController::AlgorithmMode>(algoIdx));
		}

		float sens = mouseAimCtrl.GetSensitivity();
		if (ImGui::SliderFloat("Sensitivity", &sens, 0.005f, 0.25f, "%.3f")) {
			mouseAimCtrl.SetSensitivity(sens);
		}
		Vector3 tDir = mouseAimCtrl.GetTargetDirection();
		ImGui::Text("Target Dir: (%.2f, %.2f, %.2f) | Err: %.1f deg",
			tDir.x, tDir.y, tDir.z, mouseAimCtrl.GetLastAngleErrorDeg());

		const auto& errHist = mouseAimCtrl.GetErrorHistory();
		ImGui::PlotLines("Angle Error (deg)", errHist.data(), static_cast<int>(errHist.size()),
			mouseAimCtrl.GetHistoryOffset(), nullptr, 0.0f, 60.0f, ImVec2(0, 50));

		if (mouseAimCtrl.GetAlgorithmMode() != MouseAimController::AlgorithmMode::LegacyPID) {
			if (ImGui::TreeNode("Virtual Instructor Tuning")) {
				ImGui::SliderFloat("Roll Bank Kp", &mouseAimCtrl.GetCascadeRollKpRef(), 0.5f, 8.0f);
				ImGui::SliderFloat("Roll Rate Kd", &mouseAimCtrl.GetCascadeRollKdRef(), 0.0f, 1.5f);
				ImGui::SliderFloat("Pitch Elev Kp", &mouseAimCtrl.GetCascadePitchKpRef(), 0.5f, 8.0f);
				ImGui::SliderFloat("Pitch Rate Kd", &mouseAimCtrl.GetCascadePitchKdRef(), 0.0f, 1.5f);
				ImGui::SliderFloat("Yaw Turn Kp", &mouseAimCtrl.GetCascadeYawKpRef(), 0.2f, 8.0f);
				ImGui::SliderFloat("Yaw/Slip Kd", &mouseAimCtrl.GetCascadeYawKdRef(), 0.0f, 1.5f);
				if (mouseAimCtrl.GetAlgorithmMode() == MouseAimController::AlgorithmMode::AnalyticalPredictor) {
					ImGui::SliderInt("Predict Steps", &mouseAimCtrl.GetPredictionStepsRef(), 1, 20);
					ImGui::SliderFloat("Predict dt", &mouseAimCtrl.GetPredictionStepDtRef(), 0.004f, 0.030f, "%.3f");
				}
				ImGui::TreePop();
			}
		} else if (ImGui::TreeNode("Legacy PID Tuning")) {
			auto pidSliders = [](const char* label, PIDController& pid) {
				if (ImGui::TreeNode(label)) {
					ImGui::SliderFloat("P", &pid.kP, 0.0f, 5.0f);
					ImGui::SliderFloat("I", &pid.kI, 0.0f, 2.0f);
					ImGui::SliderFloat("D", &pid.kD, 0.0f, 3.0f);
					ImGui::Text("Integral: %.3f", pid.integral);
					ImGui::TreePop();
				}
			};
			pidSliders("Pitch PID", mouseAimCtrl.GetPitchPID());
			pidSliders("Roll PID", mouseAimCtrl.GetRollPID());
			pidSliders("Yaw PID", mouseAimCtrl.GetYawPID());
			pidSliders("Bank Level PID", mouseAimCtrl.GetBankPID());
			ImGui::TreePop();
		}
	}

	auto& cmSystem = player_.GetCountermeasures();
	ImGui::Separator();
	ImGui::Text("=== Controls ===");
	ImGui::Text("Mouse: Aim direction");
	ImGui::Text("LShift/LCtrl: Pitch | A/D: Roll | Q/E: Yaw (override)");
	ImGui::Text("W/S: Throttle (Hold/Tap W at 100% -> WEP & A/B)");
	ImGui::Text("F: Flaps | H: AirBrake | G: Gear | Z: AoA Limiter | X: Flares (%d/%d)",
		cmSystem.GetRemainingAmmo(), cmSystem.GetMaxAmmo());
	ImGui::Text("M: Mouse Aim [%s]", mouseAimOn ? "ON" : "OFF");

	ImGui::Separator();
	if (ImGui::CollapsingHeader("GPU Particle Effects (Contest)")) {
		ImGui::Text("Mach: %.2f | Wing: %.0f%% | Stall: %.0f%% | Flares: %d/%d",
			aeroVapor_.GetCurrentMach(),
			aeroVapor_.GetCurrentWingVaporIntensity() * 100.0f,
			aeroVapor_.GetCurrentStallVaporIntensity() * 100.0f,
			cmSystem.GetRemainingAmmo(),
			cmSystem.GetMaxAmmo());
		ImGui::Text("Targets Alive -> Air: %d | Ground: %d",
			enemyManager_.GetAliveAirCount(),
			enemyManager_.GetAliveGroundCount());

		int weatherIdx = static_cast<int>(ambientWeather_.GetPreset());
		const char* weatherLabels[] = {
			AmbientWeatherSystem::GetPresetName(AmbientWeatherSystem::WeatherPreset::Off),
			AmbientWeatherSystem::GetPresetName(AmbientWeatherSystem::WeatherPreset::IceDust),
			AmbientWeatherSystem::GetPresetName(AmbientWeatherSystem::WeatherPreset::PolarBlizzard),
			AmbientWeatherSystem::GetPresetName(AmbientWeatherSystem::WeatherPreset::ArcticStorm)
		};
		if (ImGui::Combo("Polar Weather", &weatherIdx, weatherLabels, 4)) {
			ambientWeather_.SetPreset(static_cast<AmbientWeatherSystem::WeatherPreset>(weatherIdx));
		}

		if (ImGui::Button("Deploy Chaff & Flares [X]")) {
			cmSystem.TriggerSalvo();
		}
		ImGui::SameLine();
		if (ImGui::Button("Replenish Missiles & Flares")) {
			cmSystem.Replenish();
			if (MissileLauncher* launcher = player_.GetMissileLauncher()) {
				launcher->ReplenishMissiles();
			}
		}
		if (ImGui::Button("Test Sonic Boom")) {
			aeroVapor_.TriggerSonicBoom(
				flightModel_.GetPosition(),
				flightModel_.GetForwardDirection(),
				flightModel_.GetVelocity(),
				1.0f);
		}
		ImGui::SameLine();
		if (ImGui::Button("Test GPU Explosion Ahead")) {
			const Vector3 ahead = Add(flightModel_.GetPosition(), Multiply(65.0f, flightModel_.GetForwardDirection()));
			EffectManager::GetInstance()->EmitDestroyEffect(ahead);
		}
		AeroVaporMeshRenderer::GetInstance()->DrawDebugGui();
		if (ImGui::Button("Spawn Barrage Balloon Ahead")) {
			Vector3 spawnPos = Add(flightModel_.GetPosition(), Multiply(900.0f, flightModel_.GetForwardDirection()));
			spawnPos.y = (std::max)(140.0f, flightModel_.GetPosition().y + 30.0f);
			EnemySpawnData balloon{};
			balloon.position = spawnPos;
			balloon.modelPath = "Resources/models/barrage_balloon.gltf";
			balloon.health = 80.0f;
			balloon.aiType = AIType::BarrageBalloon;
			enemyManager_.SpawnAirEnemies({ balloon });
		}
		if (ImGui::Button("Spawn Air Target Ahead")) {
			Vector3 spawnPos = Add(flightModel_.GetPosition(), Multiply(1050.0f, flightModel_.GetForwardDirection()));
			spawnPos.y = (std::max)(180.0f, flightModel_.GetPosition().y + 40.0f);
			EnemySpawnData target{};
			target.position = spawnPos;
			target.modelPath = "Resources/models/m15.gltf";
			target.health = 80.0f;
			target.aiType = AIType::FollowWaypoint;
			target.behaviorTreeJson = R"({"useCustomParamsOnly":true,"overrideParams":{"engageDist":0.0,"fireRange":0.0,"patrolThrottle":0.62}})";
			enemyManager_.SpawnAirEnemies({ target });
		}
		ImGui::SameLine();
		if (ImGui::Button("Spawn Ground Target Ahead")) {
			Vector3 spawnPos = Add(flightModel_.GetPosition(), Multiply(850.0f, flightModel_.GetForwardDirection()));
			if (!isFreeFlightMode_ && terrainChunkManager_ && terrainChunkManager_->IsLoaded()) {
				const auto surf = terrainChunkManager_->QuerySurfaceAt(spawnPos.x, spawnPos.z, 0.0f);
				spawnPos.y = (surf.type == TerrainChunkManager::SurfaceType::Water)
					? (std::max)(surf.landY, surf.waterY)
					: surf.landY;
			} else {
				spawnPos.y = 0.0f;
			}
			GroundEnemySpawnData groundTarget{};
			groundTarget.position = spawnPos;
			groundTarget.aiType = GroundAIType::Structure;
			groundTarget.health = 80.0f;
			enemyManager_.SpawnGroundEnemies({ groundTarget });
		}
	}
	ImGui::Text("I: Instructor [%s]", player_.GetFlightInstructor().IsEnabled() ? "ON" : "OFF");
	ImGui::Text("P: Cursor Lock [%s]", (input && input->IsCursorLocked()) ? "LOCKED" : "FREE");

	ImGui::End();

	// === ゲーム情報UI ===
	ImGui::Begin("Mission Status");
	
	ImVec4 hpColor = (playerHP_ > 30.0f) ? ImVec4(0, 1, 0, 1) : ImVec4(1, 0, 0, 1);
	ImGui::TextColored(hpColor, "PLAYER HP: %.1f / %.1f", playerHP_, playerMaxHP_);
	ImGui::Separator();

	if (ImGui::Checkbox("Enable Enemies (敵出現 ON/OFF)", &enableEnemies_)) {
		Restart();
	}

	ImGui::Text("Total Enemies: %d / %d (Air: %d, Ground: %d)", 
		enemyManager_.GetDestroyedCount(), enemyManager_.GetTotalCount(),
		enemyManager_.GetAliveAirCount(), enemyManager_.GetAliveGroundCount());
	ImGui::Text("Ammo: %d / %d", player_.GetGunPod().GetCurrentAmmo(), player_.GetGunPod().GetMaxAmmo());
	ImGui::Text("Bullets Active: %u", bulletManager_.GetActiveBulletCount());
	ImGui::Text("Weapon Mode: %s (Scroll to Switch)", player_.IsMissileSelected() ? "MISSILE" : "GUN");
	if (MissileLauncher* launcher = player_.GetMissileLauncher()) {
		const auto& seeker = missileManager_.GetSeekerStatus();
		const char* seekerLabels[] = { "OFF", "WARMING", "SEARCH", "LOCKING", "LOCKED" };
		const int stIdx = std::clamp(static_cast<int>(seeker.state), 0, 4);
		ImGui::Text("Missiles: %d / %d | Active: %u | Seeker: %s (%.0f%%)",
			launcher->GetCurrentMissiles(),
			launcher->GetMaxMissiles(),
			missileManager_.GetActiveMissileCount(),
			seekerLabels[stIdx],
			seeker.lockProgress * 100.0f);
		if (ImGui::Button("Replenish Missiles")) {
			launcher->ReplenishMissiles();
		}
	}
	
	ImGui::Separator();
	ImGui::Text("=== Alive Air Enemies (%d) ===", enemyManager_.GetAliveAirCount());
	int enemyIndex = 0;
	for (auto* enemy : enemyManager_.GetAliveEnemies()) {
		float dist = MyMath::Length(MyMath::Subtract(enemy->GetPosition(), flightModel_.GetPosition()));
		const char* aiLabel = "Patrol (FollowWaypoint)";
		if (enemy->GetAIType() == AIType::ChaseAttack) {
			aiLabel = "Type A (ChaseAttack)";
		} else if (enemy->GetAIType() == AIType::CruiseEvade) {
			aiLabel = "Type B (CruiseEvade)";
		}
		ImGui::Text("[%d] %s | BT: %s", enemyIndex, aiLabel, enemy->GetActiveBehaviorName());
		ImGui::Text("   HP: %.1f / %.1f | Dist: %.1f m", enemy->GetHealth(), enemy->GetMaxHealth(), dist);
		ImGui::Text("   Pos: (%.1f, %.1f, %.1f)", enemy->GetPosition().x, enemy->GetPosition().y, enemy->GetPosition().z);
		enemyIndex++;
	}

	ImGui::Separator();
	ImGui::Text("=== Alive Ground Targets (%d) ===", enemyManager_.GetAliveGroundCount());
	int groundIndex = 0;
	for (auto* ground : enemyManager_.GetAliveGroundEnemies()) {
		float dist = MyMath::Length(MyMath::Subtract(ground->GetPosition(), flightModel_.GetPosition()));
		ImVec4 typeColor = (ground->GetAIType() == GroundAIType::Turret) ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f) :
			(ground->GetAIType() == GroundAIType::Structure) ? ImVec4(0.9f, 0.9f, 0.3f, 1.0f) : ImVec4(0.4f, 0.85f, 1.0f, 1.0f);
		ImGui::TextColored(typeColor, "[%d] %s", groundIndex, ground->GetAITypeString());
		ImGui::Text("   HP: %.1f/%.1f | Dist: %.1f m | InSight: %s", 
			ground->GetHealth(), ground->GetMaxHealth(), dist, ground->IsTargetInSight() ? "YES" : "NO");
		ImGui::Text("   Pos: (%.1f, %.1f, %.1f)", ground->GetPosition().x, ground->GetPosition().y, ground->GetPosition().z);
		groundIndex++;
	}

	ImGui::Separator();
	if (ImGui::CollapsingHeader("Radio Communicator (Ace Combat Style)")) {
		static char testSpeaker[StageRadioDefaults::kImGuiSpeakerBufferSize] = "Joker 2 Coster";
		static char testDialogue[StageRadioDefaults::kImGuiDialogueBufferSize] = "今はやめだ";
		static int testFactionIndex = static_cast<int>(RadioFaction::Ally);
		static float testHoldSeconds = RadioDefaults::kDefaultHoldSeconds;

		const char* factionLabels[] = { "Ally", "Awacs", "Enemy", "System" };
		constexpr int kFactionLabelCount = static_cast<int>(std::size(factionLabels));

		ImGui::InputText("Speaker", testSpeaker, sizeof(testSpeaker));
		ImGui::Combo("Faction", &testFactionIndex, factionLabels, kFactionLabelCount);
		ImGui::InputTextMultiline("Dialogue << >>", testDialogue, sizeof(testDialogue));
		ImGui::SliderFloat(
			"Hold (sec)",
			&testHoldSeconds,
			StageRadioDefaults::kImGuiMinHoldSeconds,
			StageRadioDefaults::kImGuiMaxHoldSeconds);

		const RadioFaction selectedFaction = static_cast<RadioFaction>(testFactionIndex);
		if (ImGui::Button("Enqueue Radio")) {
			radioCommunicator_.Enqueue(testSpeaker, testDialogue, selectedFaction, testHoldSeconds);
		}
		ImGui::SameLine();
		if (ImGui::Button("Interrupt Radio")) {
			radioCommunicator_.Interrupt(testSpeaker, testDialogue, selectedFaction, testHoldSeconds);
		}
		ImGui::SameLine();
		if (ImGui::Button("Skip")) {
			radioCommunicator_.SkipCurrent();
		}
		ImGui::SameLine();
		if (ImGui::Button("Clear")) {
			radioCommunicator_.Clear();
		}

		if (ImGui::Button("Preset: AWACS")) {
			radioCommunicator_.Enqueue(
				StageRadioDefaults::kAwacsName,
				StageRadioDefaults::kSortieDialogue,
				RadioFaction::Awacs);
		}
		ImGui::SameLine();
		if (ImGui::Button("Preset: Wingman")) {
			radioCommunicator_.Enqueue(
				StageRadioDefaults::kWingmanName,
				StageRadioDefaults::kKillWingmanDialogue,
				RadioFaction::Ally);
		}
		ImGui::SameLine();
		if (ImGui::Button("Preset: Enemy Ace")) {
			radioCommunicator_.Enqueue(
				StageRadioDefaults::kEnemyAceName,
				StageRadioDefaults::kPresetEnemyDialogue,
				RadioFaction::Enemy);
		}
	}

	if (isMissionCleared_) {
		ImGui::TextColored(ImVec4(0, 1, 0, 1), "*** MISSION CLEAR ***");
	}
	if (isMissionFailed_) {
		ImGui::TextColored(ImVec4(1, 0, 0, 1), "*** MISSION FAILED ***");
	}
	ImGui::End();

	DrawAircraftTuningEditor();
	if (terrainChunkManager_) {
		terrainChunkManager_->DrawImGui();
	}
#endif
}

// ============================================================
// ポストエフェクト & 戦闘HUD更新
// ============================================================
void StageScene::UpdatePostEffects(float deltaTime) {
	// ゲームオーバー演出やクリア演出のポストエフェクトは UpdateEndSequence で一元管理するためここでは干渉しない
	if (isGameOver_ || GetEndSequence() != StageEndSequence::kNone) {
		return;
	}

	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	// 破損・被弾時の瞬間ショック波形 (0..1)
	if (damageFlashTimer_ > 0.0f) {
		damageFlashTimer_ = (std::max)(0.0f, damageFlashTimer_ - deltaTime);
	}
	float impactKick = 0.0f;
	if (damageFlashTimer_ > 0.0f) {
		const float normT = std::clamp(damageFlashTimer_ / (std::max)(0.01f, damageFlashDuration_), 0.0f, 1.0f);
		impactKick = normT * normT * damageFlashStrength_;
	}

	// 1. ナイトビジョン モード
	if (isNvdActive_) {
		ActivePostEffect amp;
		amp.type = PostEffectType::kLightAmp;
		amp.intensity = 2.5f;
		postEffect->AddActiveEffect(amp);

		ActivePostEffect tint;
		tint.type = PostEffectType::kColorTint;
		tint.colorR = 0.1f;
		tint.colorG = 0.95f;
		tint.colorB = 0.2f;
		postEffect->AddActiveEffect(tint);

		ActivePostEffect bloom;
		bloom.type = PostEffectType::kBloom;
		bloom.intensity = 3.0f;
		bloom.dirX = 1.2f;
		bloom.dirY = 0.75f;
		postEffect->AddActiveEffect(bloom);

		ActivePostEffect noise;
		noise.type = PostEffectType::kRandom;
		noise.intensity = 0.12f;
		postEffect->AddActiveEffect(noise);

		ActivePostEffect scan;
		scan.type = PostEffectType::kScanLine;
		scan.kernelSize = 0;
		scan.intensity = 0.15f;
		scan.dirX = 600.0f;
		scan.dirY = 5.0f;
		postEffect->AddActiveEffect(scan);

		ActivePostEffect ab;
		ab.type = PostEffectType::kChromaticAberration;
		ab.intensity = 0.015f + 0.011f * impactKick;
		postEffect->AddActiveEffect(ab);

		ActivePostEffect dist;
		dist.type = PostEffectType::kLensDistortion;
		dist.intensity = 0.18f;
		postEffect->AddActiveEffect(dist);
	} else if (!isGameOver_) {
		float bootBloom = 1.0f;
		float bootScan = 0.030f;
		float bootAberration = 0.004f;
		float bootVignette = 0.40f;
		float bloomStrength = 0.35f;  // 通常戦闘飛行時の適正ブルーム強度
		float bloomThreshold = 1.60f; // HDR空や機体ボディが過剰に白飛び発光しないしきい値

		if (sortieIntroTimer_ < sortieIntroDuration_) {
			bootVignette = 0.55f;

			if (sortieIntroTimer_ < 0.85f) {
				bootBloom = 0.0f;
				bootScan = 0.0f;
				bootAberration = 0.0f;
				bloomStrength = 0.0f;
			} else if (sortieIntroTimer_ < 1.35f) {
				float t = (sortieIntroTimer_ - 0.85f) / 0.50f;
				bootScan = 0.08f * (1.0f - t * 0.4f);
				bootAberration = 0.012f * (1.0f - t * 0.5f);
				bootBloom = 2.0f;
				bloomStrength = 0.65f;
				bloomThreshold = 1.35f;
			} else if (sortieIntroTimer_ < 3.40f) {
				bootBloom = 1.8f;
				bootScan = 0.040f;
				bootAberration = 0.006f;
				bloomStrength = 0.55f;
				bloomThreshold = 1.35f;
			} else if (sortieIntroTimer_ >= 4.55f && sortieIntroTimer_ <= 4.80f) {
				float flashT = (sortieIntroTimer_ - 4.55f) / 0.25f;
				float pulse = std::sin(flashT * 3.14159f);
				bootBloom = 1.8f + 0.8f * pulse;
				bootAberration = 0.012f * pulse;
				bloomStrength = 0.55f;
				bloomThreshold = 1.35f;
			}
		}

		ActivePostEffect bloom;
		bloom.type = PostEffectType::kBloom;
		bloom.intensity = bootBloom;
		bloom.dirX = bloomStrength;
		bloom.dirY = bloomThreshold;
		postEffect->AddActiveEffect(bloom);

		ActivePostEffect scan;
		scan.type = PostEffectType::kScanLine;
		scan.kernelSize = 0;
		scan.intensity = bootScan;
		scan.dirX = 640.0f;
		scan.dirY = 3.0f;
		postEffect->AddActiveEffect(scan);

		ActivePostEffect ab;
		ab.type = PostEffectType::kChromaticAberration;
		ab.intensity = bootAberration + 0.011f * impactKick;
		postEffect->AddActiveEffect(ab);

		if (impactKick > 0.01f) {
			ActivePostEffect radial;
			radial.type = PostEffectType::kRadialBlur;
			radial.kernelSize = 6;
			radial.intensity = 0.018f * impactKick;
			postEffect->AddActiveEffect(radial);
		}

		ActivePostEffect vig;
		vig.type = PostEffectType::kVignette;
		vig.intensity = bootVignette;
		postEffect->AddActiveEffect(vig);

		// 作戦ブリーフィング中：奥の3D景観に被写界深度をかけて手前のUIを際立たせる
		if (combatBootSequence_.IsWaitingForSpace()) {
			ActivePostEffect bgBlur;
			bgBlur.type = PostEffectType::kKawaseBlur;
			bgBlur.intensity = 2.4f;
			bgBlur.kernelSize = 2;
			postEffect->AddActiveEffect(bgBlur);
		}
	}

	// 2. 環境の更新
	if (!isNvdActive_) {
		environmentManager_.Update(CameraManager::GetInstance()->GetActiveCamera(), kDeltaTime);
	} else {
		environmentManager_.Update(nullptr, kDeltaTime);
	}

	// 3. Gフォースによるビネット
	if (!isMissionCleared_ && GetEndSequence() == StageEndSequence::kNone) {
		float blackout = flightModel_.GetBlackoutFactor();
		float redout = flightModel_.GetRedoutFactor();
		if (blackout > 0.0f || redout > 0.0f) {
			ActivePostEffect vig;
			vig.type = PostEffectType::kVignette;
			vig.intensity = blackout * 5.0f;
			vig.dirX = redout * 1.5f;
			vig.colorR = 0.9f;
			vig.colorG = 0.05f;
			vig.colorB = 0.05f;
			postEffect->AddActiveEffect(vig);
		}
	}

	// 4. 戦闘HUDの更新
	Camera* cam = CameraManager::GetInstance()->GetActiveCamera();
	StageHUDData hudData{};
	hudData.remainingTime = remainingTime_;
	hudData.elapsedTime = missionElapsedTime_;
	hudData.isElapsedTimerMode =
		(MissionManager::GetInstance().GetCurrentMission().timeLimit <= StageRadioDefaults::kZeroTimeLimit);
	hudData.currentAmmo = player_.GetGunPod().GetCurrentAmmo();
	hudData.maxAmmo = player_.GetGunPod().GetMaxAmmo();
	hudData.isFiring = player_.IsFiringThisFrame();
	hudData.aircraftPosition = flightModel_.GetPosition();
	hudData.aircraftVelocity = flightModel_.GetVelocity();
	hudData.aircraftForward = flightModel_.GetForwardDirection();
	hudData.mouseAimTargetDirection = player_.GetMouseAimController().GetTargetDirection();
	const bool showGameplayReticles =
		IsGameplayActive() &&
		!isPaused_ &&
		!isMissionCleared_ &&
		!isMissionFailed_ &&
		!isGameOver_ &&
		GetEndSequence() == StageEndSequence::kNone &&
		!combatBootSequence_.IsWaitingForSpace();
	hudData.showReticles = showGameplayReticles;
	hudData.mouseAimEnabled = player_.IsMouseAimEnabled() && showGameplayReticles;
	if (cam) {
		hudData.viewProjectionMatrix = cam->GetViewProjectionMatrix();
	}
	hudData.screenWidth = static_cast<float>(WinApp::kClientWidth);
	hudData.screenHeight = static_cast<float>(WinApp::kClientHeight);

	const auto& currentMission = MissionManager::GetInstance().GetCurrentMission();
	const bool isClearDemo = currentMission.name.find("CLEAR DEMO") != std::string::npos;
	hudData.isClearDemoMode = isClearDemo;
	if (isClearDemo) {
		for (const auto& obj : currentMission.objectives) {
			if (obj.type == ObjectiveType::Survive) {
				hudData.clearCountdownSec = (std::max)(0.0f, obj.duration - missionElapsedTime_);
				break;
			}
		}
	}

	const GroundSurfaceSample surfaceSample = flightModel_.QueryGroundAt(flightModel_.GetPosition().x, flightModel_.GetPosition().z);
	const float surfaceFloorY = (surfaceSample.hasWater && surfaceSample.waterY > surfaceSample.heightY)
		? surfaceSample.waterY
		: surfaceSample.heightY;
	const float rawAgl = (std::max)(0.0f, flightModel_.GetPosition().y - surfaceFloorY);
	const float currentAgl = (flightModel_.IsOnGround() || flightModel_.IsBellyOnGround())
		? 0.0f
		: (std::min)(rawAgl, flightModel_.GetCurrentGroundAgl());

	hudData.showFlightPathMarker =
		showGameplayReticles &&
		!flightModel_.IsOnGround() &&
		!flightModel_.IsBellyOnGround() &&
		(flightModel_.IsGearDesired() || currentAgl < 300.0f) &&
		flightModel_.GetSpeed() > 15.0f;

	if (!isGameOver_ &&
	    !combatBootSequence_.IsWaitingForSpace()) {
		auto& missionManager = MissionManager::GetInstance();
		const auto& objectives = missionManager.GetCurrentMission().objectives;

		float targetDamageRatio = 0.0f;
		for (const auto& obj : objectives) {
			if (obj.status == ObjectiveStatus::Active && obj.type == ObjectiveType::DestroyTarget) {
				const auto& allEnemies = enemyManager_.GetEnemies();
				if (obj.targetIndex >= 0 && obj.targetIndex < static_cast<int>(allEnemies.size())) {
					const auto* target = allEnemies[static_cast<size_t>(obj.targetIndex)].get();
					if (target && target->IsAlive() && target->GetAIType() == AIType::CanyonDrone) {
						targetDamageRatio = 1.0f - target->GetHealthRatio();
					}
				}
				break;
			}
		}

		for (const auto& enemyPtr : enemyManager_.GetEnemies()) {
			const Enemy* enemy = enemyPtr.get();
			if (!enemy) { continue; }
			if (enemy->GetAIType() == AIType::CanyonWesternFighter && !enemy->IsInDivePass()) {
				hudData.structuralTelemetry.visible = true;
				hudData.structuralTelemetry.portWingRatio = enemy->GetPortWingHpRatio();
				hudData.structuralTelemetry.stbdWingRatio = enemy->GetStbdWingHpRatio();
				hudData.structuralTelemetry.engineRatio = enemy->GetEngineHpRatio();
				hudData.structuralTelemetry.brokenPartIndex = enemy->GetBrokenPartIndex();
			}
			if (!enemy->IsAlive()) {
				continue;
			}
			if (enemy->GetAIType() == AIType::CanyonWesternFighter && enemy->IsInDivePass()) {
				hudData.showRwrAlert = true;
				continue;
			}
			StageHUDTargetMarker marker{};
			marker.worldPos = enemy->GetPosition();
			marker.velocity = enemy->GetVelocity();
			switch (enemy->GetAIType()) {
			case AIType::AllyWingman:
				marker.label = "ALLY // CORAX [M-21A]";
				marker.color = { 0.68f, 0.98f, 0.84f, 0.96f };
				marker.showLeadSight = false;
				break;
			case AIType::CanyonDrone:
				marker.label = "TRAINING DRONE [ORANGE]";
				marker.color = { 1.00f, 0.58f, 0.16f, 0.98f };
				marker.showLeadSight = true;
				break;
			case AIType::CanyonWesternFighter:
				marker.label = "UNKNOWN FIGHTER [WESTERN]";
				marker.color = { 1.00f, 0.28f, 0.26f, 0.98f };
				marker.showLeadSight = true;
				break;
			case AIType::BarrageBalloon:
				marker.label = "TARGET BALLOON";
				marker.color = { 1.00f, 0.62f, 0.18f, 0.98f };
				marker.showLeadSight = false;
				break;
			default:
				if (enemy->GetAIType() == AIType::ChaseAttack) {
					marker.label = "HOSTILE [INTERCEPTOR]";
				} else if (enemy->GetAIType() == AIType::CruiseEvade) {
					marker.label = "HOSTILE [ACE]";
				} else {
					marker.label = "HOSTILE [PATROL]";
				}
				marker.color = { 1.00f, 0.28f, 0.26f, 0.98f };
				marker.showLeadSight = true;
				break;
			}
			hudData.targetMarkers.push_back(std::move(marker));
		}

		const GroundEnemy* lastWatchtower = nullptr;
		for (const auto& groundPtr : enemyManager_.GetGroundEnemies()) {
			if (groundPtr && groundPtr->IsAlive() && groundPtr->GetAIType() == GroundAIType::Watchtower) {
				lastWatchtower = groundPtr.get();
			}
		}
		bool hasOutpostObjectiveActive = false;
		bool hasCombatStageStarted = false;
		for (const auto& obj : objectives) {
			if (obj.status == ObjectiveStatus::Active &&
			    obj.type == ObjectiveType::ReachArea &&
			    obj.startDelaySeconds > 0.0f) {
				hasOutpostObjectiveActive = true;
			}
			if (obj.type == ObjectiveType::DestroyTarget && obj.status != ObjectiveStatus::Inactive) {
				hasCombatStageStarted = true;
			}
		}

		for (auto* ground : enemyManager_.GetAliveGroundEnemies()) {
			if (!ground) { continue; }
			if (ground->GetAIType() == GroundAIType::Watchtower) {
				if (ground != lastWatchtower || hasCombatStageStarted || (!hasOutpostObjectiveActive && !ground->IsIgnited())) {
					continue;
				}
				StageHUDTargetMarker marker{};
				const Vector3 gPos = ground->GetPosition();
				marker.worldPos = { gPos.x, gPos.y + ground->GetWatchtowerTopOffsetY(), gPos.z };
				marker.velocity = { 0.0f, 0.0f, 0.0f };
				marker.label = ground->IsIgnited() ? "OUTPOST 04 // CARRIER LOST" : "OUTPOST 04";
				marker.color = ground->IsIgnited()
					? Vector4{ 1.00f, 0.84f, 0.28f, 0.98f }
					: Vector4{ 0.42f, 0.82f, 0.70f, 0.70f };
				marker.showLeadSight = false;
				hudData.targetMarkers.push_back(std::move(marker));
				continue;
			}
			StageHUDTargetMarker marker{};
			const Vector3 gPos = ground->GetPosition();
			marker.worldPos = { gPos.x, gPos.y + 2.0f, gPos.z };
			marker.velocity = { 0.0f, 0.0f, 0.0f };
			switch (ground->GetAIType()) {
			case GroundAIType::Turret:
				marker.label = "AAA [TURRET]";
				marker.color = { 1.00f, 0.48f, 0.16f, 0.96f };
				break;
			case GroundAIType::Structure:
				marker.label = "FACILITY";
				marker.color = { 1.00f, 0.84f, 0.24f, 0.96f };
				break;
			default:
				marker.label = "VEHICLE";
				marker.color = { 0.35f, 0.82f, 1.00f, 0.96f };
				break;
			}
			marker.showLeadSight = false;
			hudData.targetMarkers.push_back(std::move(marker));
		}
		for (const auto& obj : objectives) {
			if (obj.status != ObjectiveStatus::Active) {
				continue;
			}
			if (obj.type == ObjectiveType::LandAtAirfield) {
				StageHUDTargetMarker marker{};
				marker.worldPos = obj.areaCenter;
				marker.velocity = { 0.0f, 0.0f, 0.0f };
				marker.label = "LANDING RUNWAY";
				marker.color = { 0.25f, 0.95f, 0.85f, 0.98f };
				marker.showLeadSight = false;
				hudData.targetMarkers.push_back(std::move(marker));
				continue;
			}
			if (obj.type != ObjectiveType::ReachArea) {
				continue;
			}
			if (obj.enableBoundaryLineCheck) {
				if (obj.boundaryCrossed) {
					continue;
				}
				StageHUDTargetMarker marker{};
				marker.worldPos = obj.areaCenter;
				marker.velocity = { 0.0f, 0.0f, 0.0f };
				marker.label = "RTB SECTOR BOUNDARY";
				marker.color = { 0.28f, 0.92f, 1.00f, 0.90f };
				marker.showLeadSight = false;
				hudData.targetMarkers.push_back(std::move(marker));
			} else if (obj.gateTotalCount > 0) {
				StageHUDTargetMarker marker{};
				marker.worldPos = obj.areaCenter;
				marker.velocity = { 0.0f, 0.0f, 0.0f };
				const int stepNo = obj.gateStepIndex + 1;
				marker.label = (stepNo < 10 ? "WAYPOINT 0" : "WAYPOINT ") + std::to_string(stepNo);
				marker.color = { 0.30f, 1.00f, 0.65f, 1.00f };
				marker.showLeadSight = false;
				hudData.targetMarkers.push_back(std::move(marker));
			} else if (obj.startDelaySeconds <= 0.0f) {
				StageHUDTargetMarker marker{};
				marker.worldPos = obj.areaCenter;
				marker.velocity = { 0.0f, 0.0f, 0.0f };
				marker.label = "WAYPOINT";
				marker.color = { 0.35f, 0.95f, 0.45f, 0.96f };
				marker.showLeadSight = false;
				hudData.targetMarkers.push_back(std::move(marker));
			}
		}

		for (const auto& log : missionManager.GetActiveSystemLogs()) {
			StageHUDSysLogEntry hudLog{};
			hudLog.category = log.category;
			hudLog.timestampText = log.timestampText;
			hudLog.message = log.message;
			hudLog.ageSeconds = log.ageSeconds;
			hudData.systemLogs.push_back(std::move(hudLog));
		}

		hudData.guide.visible = missionManager.BuildActiveGuideHUD(
			player_.GetThrottle(),
			targetDamageRatio,
			hudData.guide.title,
			hudData.guide.sub,
			hudData.guide.showProgressBar,
			hudData.guide.progressRatio);

		missionManager.EvaluateAltitudeAlerts(
			currentAgl,
			flightModel_.GetPosition().y,
			hudData.showPullUpAlert,
			hudData.showHighAltCaution,
			flightModel_.IsOnGround() || flightModel_.IsBellyOnGround(),
			flightModel_.IsGearDesired(),
			flightModel_.GetVelocity().y);
	}

	hudData.hitMarkerTimer = hitMarkerTimer_;
	hudData.fadeOutAlpha = clearFadeOutActive_ ? std::clamp(clearFadeOutTimer_ / 1.65f, 0.0f, 1.0f) : 0.0f;

	{
		const auto& seeker = missileManager_.GetSeekerStatus();
		const MissileLauncher* launcher = player_.GetMissileLauncher();
		hudData.missileSeeker.isMissileSelected = player_.IsMissileSelected();
		hudData.missileSeeker.seekerState = static_cast<int>(seeker.state);
		hudData.missileSeeker.warmupProgress = seeker.warmupProgress;
		hudData.missileSeeker.lockProgress = seeker.lockProgress;
		hudData.missileSeeker.boresightWorldPoint = seeker.boresightWorldPoint;
		hudData.missileSeeker.seekerTrackWorldPoint = seeker.seekerTrackWorldPoint;
		hudData.missileSeeker.aircraftRight = flightModel_.GetRightDirection();
		hudData.missileSeeker.outerGimbalAngleDeg = seeker.outerGimbalAngleDeg;
		hudData.missileSeeker.innerAcqAngleDeg = seeker.innerAcqAngleDeg;
		hudData.missileSeeker.currentMissiles = launcher ? launcher->GetCurrentMissiles() : 0;
		hudData.missileSeeker.maxMissiles = launcher ? launcher->GetMaxMissiles() : 0;
		hudData.missileSeeker.cooldownRatio = launcher ? launcher->GetCooldownRatio() : 0.0f;
		hudData.missileSeeker.hasTarget = seeker.hasTarget;
		hudData.missileSeeker.targetDistanceMeters = seeker.targetDistance;
		for (const auto& m : missileManager_.GetMissiles()) {
			if (m.IsAlive()) {
				hudData.missileSeeker.activeMissilePositions.push_back(m.GetPosition());
			}
		}
	}

	{
		hudData.controlGuide.enabled = currentMission.showControlGuide && showGameplayReticles;
		hudData.controlGuide.mode = controlGuideMode_;
		hudData.controlGuide.isWepActive = flightModel_.IsWepActive();
		hudData.controlGuide.isMissileSelected = player_.IsMissileSelected();
		hudData.controlGuide.isMissileLocked = missileManager_.IsLocked();
		hudData.controlGuide.isFiringGun = player_.IsFiringThisFrame();
		hudData.controlGuide.flapMode = static_cast<int>(flightModel_.GetFlapMode());
		hudData.controlGuide.airBrakeActive = flightModel_.IsAirBrakeDesired();
		hudData.controlGuide.gearDesired = flightModel_.IsGearDesired();
		hudData.controlGuide.dragChuteDeployed = (flightModel_.GetAirframe().GetDragChuteState() == DragChuteState::Deploying || flightModel_.GetAirframe().GetDragChuteState() == DragChuteState::Deployed);
		hudData.controlGuide.aoaLimiterEnabled = flightModel_.IsAoALimiterEnabled();
		hudData.controlGuide.aoaLimiterActive = flightModel_.IsAoALimiterActive();
		hudData.controlGuide.countermeasureAmmo = player_.GetCountermeasures().GetRemainingAmmo();
		hudData.controlGuide.isZoomed = playerCamera_.IsZoomed();
		hudData.controlGuide.isFreeView = playerCamera_.GetFreeViewActive();
		hudData.controlGuide.isNvdActive = isNvdActive_;
		hudData.controlGuide.mouseAimEnabled = player_.IsMouseAimEnabled();
		hudData.controlGuide.instructorEnabled = player_.GetFlightInstructor().IsEnabled();
		hudData.controlGuide.manualPitchActive = std::fabs(currentPlayerCmd_.manualPitch) > 0.01f;
		hudData.controlGuide.manualRollActive = std::fabs(currentPlayerCmd_.manualRoll) > 0.01f;
		hudData.controlGuide.manualYawActive = std::fabs(currentPlayerCmd_.manualYaw) > 0.01f;
	}

	hud_.Update(deltaTime, hudData);

	// 5. War Thunder風フライト計器UIの更新
	FlightInfoUIData infoData{};
	const MissileLauncher* launcher = player_.GetMissileLauncher();
	infoData.throttle = player_.GetThrottle();
	infoData.normalThrottleLimit = flightModel_.GetNormalThrottleLimit();
	infoData.isWepActive = flightModel_.IsWepActive();
	infoData.speed = flightModel_.GetSpeed();
	infoData.currentAmmo = player_.GetGunPod().GetCurrentAmmo();
	infoData.maxAmmo = player_.GetGunPod().GetMaxAmmo();
	infoData.currentMissiles = launcher ? launcher->GetCurrentMissiles() : 0;
	infoData.maxMissiles = launcher ? launcher->GetMaxMissiles() : 0;
	infoData.isMissileSelected = player_.IsMissileSelected();
	infoData.missileSeekerState = static_cast<int>(missileManager_.GetSeekerStatus().state);
	infoData.absoluteAltitude = flightModel_.GetPosition().y;
	infoData.relativeAltitude = currentAgl;
	infoData.screenWidth = static_cast<float>(WinApp::kClientWidth);
	infoData.screenHeight = static_cast<float>(WinApp::kClientHeight);
	infoData.alpha = 1.0f;
	infoData.flapMode = static_cast<int>(flightModel_.GetFlapMode());
	infoData.flapPosition = flightModel_.GetFlapPosition();
	infoData.flapOverspeed = flightModel_.IsFlapOverspeed();
	infoData.flapDamaged = flightModel_.IsFlapDamaged();
	infoData.airBrakeActive = flightModel_.IsAirBrakeDesired();
	infoData.airBrakePosition = flightModel_.GetAirBrakePosition();
	infoData.gearDesired = flightModel_.IsGearDesired();
	infoData.gearPosition = flightModel_.GetGearPosition();
	infoData.gearOverspeed = flightModel_.IsGearOverspeed();
	infoData.gearDamaged = flightModel_.IsGearDamaged();
	infoData.gearLegBroken[0] = flightModel_.GetAirframe().IsGearLegBroken(GearLeg::Nose);
	infoData.gearLegBroken[1] = flightModel_.GetAirframe().IsGearLegBroken(GearLeg::MainL);
	infoData.gearLegBroken[2] = flightModel_.GetAirframe().IsGearLegBroken(GearLeg::MainR);
	infoData.isOnGround = flightModel_.IsOnGround();
	infoData.isBellyOnGround = flightModel_.IsBellyOnGround();
	infoData.isWheelBrakeActive = flightModel_.IsWheelBrakeActive();
	infoData.dragChuteState = static_cast<int>(flightModel_.GetAirframe().GetDragChuteState());
	infoData.verticalSpeedMps = flightModel_.GetVelocity().y;
	infoData.aoaLimiterEnabled = flightModel_.IsAoALimiterEnabled();
	infoData.aoaLimiterActive = flightModel_.IsAoALimiterActive();
	infoUI_.Update(deltaTime, infoData);
}
