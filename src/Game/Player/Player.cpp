#include "Player.h"
#include "../Bullet/BulletManager.h"
#include "../Bullet/MissileManager.h"
#include "../Effect/GunCombatEffectEmitter.h"
#include "../../engine/Graphics/Camera/Camera.h"
#include "../../engine/Graphics/Model/Object3dCommon.h"
#include "../../engine/Graphics/Particle/EffectManager.h"
#include "../../engine/Graphics/Particle/ParticleManager.h"
#include "../../engine/io/Input.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace MyMath;
using namespace dawnEngine;

void Player::Initialize(FlightModel* flightModel, const GunPodData& gunpodData, int maxCountermeasures) {
	flightModel_ = flightModel;

	mouseAimController_.Initialize();
	mouseAimEnabled_ = true;

	gunpod_.Initialize(gunpodData);
	muzzleFlash_ = {};
	muzzleFlash_.lastMuzzleLocalOffset = gunpod_.GetLastFiredMuzzleOffset();

	missileLauncher_ = nullptr;
	if (flightModel_) {
		flightModel_->ClearPayloads();
		auto launcher = std::make_unique<MissileLauncher>();
		launcher->Initialize(MissileLauncherData{});
		missileLauncher_ = launcher.get();
		flightModel_->AddPayload(std::move(launcher));
	}

	countermeasures_.Reset(maxCountermeasures);
	activeWeaponMode_ = WeaponMode::Gun;
	weaponSwitchCooldown_ = 0.0f;
	isFiringThisFrame_ = false;
	controlMode_ = ControlMode::Manual;
	throttle_ = 0.6f;
	wepDetentTimer_ = 0.0f;
	manualPitchSmoothed_ = 0.0f;
	manualRollSmoothed_ = 0.0f;
	manualYawSmoothed_ = 0.0f;
}

void Player::ResetForSortie(float initialThrottle, const Vector3& initialForward, bool startOnGround) {
	throttle_ = initialThrottle;
	wepDetentTimer_ = 0.0f;
	controlMode_ = ControlMode::Manual;
	isFiringThisFrame_ = false;
	manualPitchSmoothed_ = 0.0f;
	manualRollSmoothed_ = 0.0f;
	manualYawSmoothed_ = 0.0f;
	ResetMuzzleFlash();

	if (flightModel_) {
		flightModel_->SetAutopilot(false);
		flightModel_->SetThrottle(throttle_);
		flightModel_->SetThrottleInput(throttle_);
		flightModel_->SetFlapMode(FlapMode::Raised);
		flightModel_->SetAirBrakeInput(false);
		if (startOnGround) {
			flightModel_->ForceGearExtended();
		} else {
			flightModel_->SetGearDesired(false);
		}
		flightModel_->SetWheelBrakeInput(false);
		flightModel_->SetAoALimiterEnabled(true);
	}
	mouseAimController_.ResetToDirection(initialForward);
}

void Player::SetControlMode(ControlMode mode) {
	controlMode_ = mode;
	if (flightModel_) {
		flightModel_->SetAutopilot(mode == ControlMode::Autopilot);
		if (mode == ControlMode::Autopilot) {
			manualPitchSmoothed_ = 0.0f;
			manualRollSmoothed_ = 0.0f;
			manualYawSmoothed_ = 0.0f;
			flightModel_->SetControlInput(0.0f, 0.0f, 0.0f);
		}
	}
}

void Player::EnterAutopilot(bool invulnerable, bool disableGEffects) {
	controlMode_ = ControlMode::Autopilot;
	isFiringThisFrame_ = false;
	manualPitchSmoothed_ = 0.0f;
	manualRollSmoothed_ = 0.0f;
	manualYawSmoothed_ = 0.0f;
	if (!flightModel_) {
		return;
	}
	flightModel_->SetAutopilot(true);
	flightModel_->SetControlInput(0.0f, 0.0f, 0.0f);
	if (invulnerable) {
		flightModel_->SetInvulnerable(true);
	}
	if (disableGEffects) {
		flightModel_->SetGEffectsEnabled(false);
		flightModel_->ResetGEffects();
	}
}

Player::Command Player::CollectInput() const {
	Command cmd{};
	Input* input = Input::GetInstance();
	if (!input) {
		return cmd;
	}

	cmd.throttleUp = input->PushKey(DIK_W);
	cmd.throttleUpTrigger = input->TriggerKey(DIK_W);
	cmd.throttleDown = input->PushKey(DIK_S);
	cmd.throttleDownTrigger = input->TriggerKey(DIK_S);

	if (input->PushKey(DIK_LSHIFT)) { cmd.manualPitch -= 1.0f; }
	if (input->PushKey(DIK_LCONTROL)) { cmd.manualPitch += 1.0f; }
	if (input->PushKey(DIK_A)) { cmd.manualRoll += 1.0f; }
	if (input->PushKey(DIK_D)) { cmd.manualRoll -= 1.0f; }
	if (input->PushKey(DIK_Q)) { cmd.manualYaw -= 1.0f; }
	if (input->PushKey(DIK_E)) { cmd.manualYaw += 1.0f; }

	const Input::MouseMove mouseMove = input->GetMouseMove();
	cmd.mouseDeltaX = mouseMove.lX;
	cmd.mouseDeltaY = mouseMove.lY;
	cmd.mouseWheelDelta = mouseMove.lZ;
	cmd.isCursorLocked = input->IsCursorLocked();

	cmd.toggleMouseAim = input->TriggerKey(DIK_M);
	cmd.toggleInstructor = input->TriggerKey(DIK_I);
	cmd.toggleAoALimiter = input->TriggerKey(DIK_Z);
	cmd.cycleFlaps = input->TriggerKey(DIK_F);
	cmd.toggleAirBrake = input->TriggerKey(DIK_H);
	cmd.toggleGear = input->TriggerKey(DIK_G);
	cmd.toggleDragChute = input->TriggerKey(DIK_K);
	cmd.wheelBrake = input->PushKey(DIK_B);

	cmd.fireGun = input->PushMouse(0);
	cmd.fireMissile = input->TriggerMouse(0);
	cmd.triggerCountermeasure = input->TriggerKey(DIK_X);

	cmd.toggleNvd = input->TriggerKey(DIK_N);
	cmd.triggerBailout = input->TriggerKey(DIK_J);
	cmd.triggerPause = input->TriggerKey(DIK_P);

	return cmd;
}

Player::FrameEvents Player::UpdateControls(
	float gameDeltaTime,
	float fixedDeltaTime,
	const Command& cmd,
	const ControlPermissions& perms,
	const Camera* activeCamera,
	bool isFreeViewActive) {
	FrameEvents events{};
	if (!flightModel_ || controlMode_ == ControlMode::Autopilot) {
		return events;
	}

	Input* input = Input::GetInstance();

	// --- スロットル: War Thunder風 100%ディテント + WEP制御 ---
	if (perms.allowThrottle) {
		const float normalLimit = (std::max)(0.1f, flightModel_->GetNormalThrottleLimit());
		const float wepLimit = (std::max)(normalLimit, flightModel_->GetWepThrottleLimit());
		const bool hasWep = flightModel_->HasWep();

		constexpr float kDryThrottleRate = 0.8f;
		constexpr float kWepDetentDuration = 0.22f;
		constexpr float kWepEpsilon = 0.005f;

		if (cmd.throttleDown) {
			wepDetentTimer_ = 0.0f;
			if (cmd.throttleDownTrigger && throttle_ > normalLimit + kWepEpsilon) {
				throttle_ = normalLimit;
			} else {
				throttle_ -= kDryThrottleRate * gameDeltaTime;
			}
		} else if (cmd.throttleUp) {
			if (throttle_ < normalLimit - 0.001f) {
				throttle_ = (std::min)(throttle_ + kDryThrottleRate * gameDeltaTime, normalLimit);
				wepDetentTimer_ = 0.0f;
			} else if (hasWep) {
				const float wepRate = (std::max)(kDryThrottleRate, (wepLimit - normalLimit) * 2.0f);
				if (throttle_ <= normalLimit + kWepEpsilon) {
					if (cmd.throttleUpTrigger) {
						wepDetentTimer_ = kWepDetentDuration;
					} else {
						wepDetentTimer_ += gameDeltaTime;
					}
					if (wepDetentTimer_ >= kWepDetentDuration) {
						throttle_ += wepRate * gameDeltaTime;
					}
				} else {
					throttle_ += wepRate * gameDeltaTime;
				}
			}
		} else {
			wepDetentTimer_ = 0.0f;
			if (holdWForWep_ && throttle_ > normalLimit) {
				throttle_ = normalLimit;
			}
		}

		throttle_ = std::clamp(throttle_, 0.0f, hasWep ? wepLimit : normalLimit);

		// --- フラップ / エアブレーキ / ギア / AoAリミッター トグル ---
		if (cmd.cycleFlaps) {
			flightModel_->CycleFlapMode();
		}
		if (cmd.toggleAirBrake) {
			flightModel_->ToggleAirBrake();
		}
		if (cmd.toggleGear) {
			flightModel_->ToggleGear();
		}
		if (cmd.toggleDragChute) {
			flightModel_->ToggleDragChute();
		}
		if (cmd.toggleAoALimiter) {
			flightModel_->ToggleAoALimiter();
		}
	} else {
		wepDetentTimer_ = 0.0f;
		throttle_ += (0.65f - throttle_) * std::clamp(gameDeltaTime * 2.5f, 0.0f, 1.0f);
	}
	flightModel_->SetThrottleInput(throttle_);

	// --- マウスエイム ON/OFF トグル ---
	if (cmd.toggleMouseAim) {
		mouseAimEnabled_ = !mouseAimEnabled_;
		mouseAimController_.SetEnabled(mouseAimEnabled_);
		if (mouseAimEnabled_) {
			mouseAimController_.ResetToDirection(flightModel_->GetForwardDirection());
			if (input) { input->LockCursor(); }
		} else {
			if (input) { input->UnlockCursor(); }
		}
	}

	// --- システム系アクション: ポーズ / ナイトビジョン / カウンターメジャー / ベイルアウト ---
	if (perms.allowSystemActions) {
		if (cmd.triggerPause) {
			events.pauseRequested = true;
			return events;
		}
		if (cmd.toggleNvd) {
			events.nvdToggled = true;
		}
		if (cmd.triggerCountermeasure) {
			countermeasures_.TriggerSalvo();
		}
		if (cmd.triggerBailout) {
			events.bailoutRequested = true;
			return events;
		}
	}

	// --- 手動操舵入力 ---
	const bool hasManualInput = (std::fabs(cmd.manualPitch) > 0.01f ||
	                             std::fabs(cmd.manualRoll) > 0.01f ||
	                             std::fabs(cmd.manualYaw) > 0.01f);

	auto AdvanceManualAxis = [](float current, float target, float dt) {
		const float safeDt = (std::max)(0.0f, dt);
		const float clampedTarget = std::clamp(target, -1.0f, 1.0f);
		const float diff = clampedTarget - current;
		if (safeDt <= 0.0f) {
			return current;
		}
		if (std::fabs(diff) <= 1e-5f) {
			return clampedTarget;
		}
		constexpr float kPressRate = 5.0f;   // 押し込み: 0 -> ±1.0 約0.20s
		constexpr float kReleaseRate = 7.5f; // 戻し: ±1.0 -> 0 約0.13s
		constexpr float kReverseRate = 9.0f; // 反対入力時の切り返し
		float rate = kReleaseRate;
		if (std::fabs(clampedTarget) > 0.01f) {
			rate = (current * clampedTarget < -0.01f) ? kReverseRate : kPressRate;
		}
		const float maxStep = rate * safeDt;
		if (std::fabs(diff) <= maxStep) {
			return clampedTarget;
		}
		return current + (diff > 0.0f ? maxStep : -maxStep);
	};

	// --- 操舵入力の決定 ---
	float finalPitch = 0.0f;
	float finalRoll = 0.0f;
	float finalYaw = 0.0f;

	if (perms.allowSteering) {
		// マウス入力による目標方向の更新
		if (mouseAimEnabled_ && cmd.isCursorLocked && !isFreeViewActive && activeCamera) {
			const Matrix4x4& mat = activeCamera->GetWorldMatrix();
			Vector3 camRight = { mat.m[0][0], mat.m[0][1], mat.m[0][2] };
			Vector3 camUp = { mat.m[1][0], mat.m[1][1], mat.m[1][2] };
			constexpr float kBaseFovY = 0.45f;
			const float fovScale = std::clamp(
				std::tan(activeCamera->GetFovY() * 0.5f) / std::tan(kBaseFovY * 0.5f),
				0.25f, 1.5f);
			mouseAimController_.UpdateTargetDirection(cmd.mouseDeltaX, cmd.mouseDeltaY, camRight, camUp, fovScale);
		}

		// 失速中はエイム目標を機首方向へ戻す
		if (mouseAimEnabled_ && isFreeViewActive && flightModel_->IsStalling()) {
			Vector3 currentTarget = mouseAimController_.GetTargetDirection();
			Vector3 forward = flightModel_->GetForwardDirection();
			Vector3 newTarget = Normalize(Lerp(currentTarget, forward, 5.0f * fixedDeltaTime));
			mouseAimController_.ResetToDirection(newTarget);
		}

		if (mouseAimEnabled_ && !hasManualInput) {
			// マウスエイムモード
			MouseAimController::AircraftControlState controlState{};
			controlState.localAngularVelocity = flightModel_->GetAngularVelocity();
			controlState.speed = flightModel_->GetSpeed();
			controlState.aoa = flightModel_->GetCurrentAoA();
			controlState.sideslip = flightModel_->GetCurrentSideslip();
			controlState.currentG = flightModel_->GetCurrentG();
			controlState.availablePositiveG = flightModel_->GetAvailablePositiveG();
			controlState.positiveGLimit = flightModel_->GetAirframe().GetPositiveGLimit();
			controlState.negativeGLimit = flightModel_->GetAirframe().GetNegativeGLimit();
			controlState.controlEfficiency = flightModel_->GetCurrentControlEfficiency();
			controlState.aoaLimiterEnabled = flightModel_->IsAoALimiterEnabled();
			controlState.maxAllowedAoA = (std::max)(0.12f, flightModel_->GetAirframe().GetCriticalAoA() * 0.92f);
			controlState.isOnGround = flightModel_->IsOnGround() || flightModel_->IsBellyOnGround();
			controlState.isBellyOnGround = flightModel_->IsBellyOnGround();
			controlState.isGearExtended = flightModel_->IsGearDesired();
			controlState.agl = flightModel_->GetCurrentGroundAgl();
			controlState.weightOnWheelsRatio = flightModel_->GetWeightOnWheelsRatio();

			mouseAimController_.CalculateSteeringInput(
				flightModel_->GetOrientation(),
				fixedDeltaTime,
				finalPitch, finalRoll, finalYaw,
				controlState
			);
			manualPitchSmoothed_ = std::clamp(finalPitch, -1.0f, 1.0f);
			manualRollSmoothed_ = std::clamp(finalRoll, -1.0f, 1.0f);
			manualYawSmoothed_ = std::clamp(finalYaw, -1.0f, 1.0f);
		} else {
			// 手動操縦モード
			if (mouseAimEnabled_ && hasManualInput) {
				if (isFreeViewActive) {
					mouseAimController_.ResetToDirection(flightModel_->GetForwardDirection());
				} else {
					mouseAimController_.ResetControlState();
				}
			}

			// インストラクター ON/OFF
			if (cmd.toggleInstructor) {
				flightInstructor_.ToggleEnabled();
			}

			manualPitchSmoothed_ = AdvanceManualAxis(manualPitchSmoothed_, cmd.manualPitch, gameDeltaTime);
			manualRollSmoothed_ = AdvanceManualAxis(manualRollSmoothed_, cmd.manualRoll, gameDeltaTime);
			manualYawSmoothed_ = AdvanceManualAxis(manualYawSmoothed_, cmd.manualYaw, gameDeltaTime);

			// インストラクターによる補正
			flightInstructor_.ApplyCorrection(
				manualPitchSmoothed_, manualRollSmoothed_, manualYawSmoothed_,
				flightModel_->GetOrientation(),
				finalPitch, finalRoll, finalYaw,
				flightModel_->IsOnGround() || flightModel_->IsBellyOnGround()
			);
		}
	} else {
		manualPitchSmoothed_ = AdvanceManualAxis(manualPitchSmoothed_, 0.0f, gameDeltaTime);
		manualRollSmoothed_ = AdvanceManualAxis(manualRollSmoothed_, 0.0f, gameDeltaTime);
		manualYawSmoothed_ = AdvanceManualAxis(manualYawSmoothed_, 0.0f, gameDeltaTime);
		if (mouseAimEnabled_) {
			mouseAimController_.ResetToDirection(flightModel_->GetForwardDirection());
		}
		flightInstructor_.ApplyCorrection(
			0.0f, 0.0f, 0.0f,
			flightModel_->GetOrientation(),
			finalPitch, finalRoll, finalYaw,
			flightModel_->IsOnGround() || flightModel_->IsBellyOnGround()
		);
	}

	flightModel_->SetControlInput(finalPitch, finalRoll, finalYaw);

	// --- ホイールブレーキ (B専用 / Sアイドル補助; Hエアブレーキとは非連動) ---
	const bool brakeActive = perms.allowThrottle && flightModel_->IsOnGround() &&
		(cmd.wheelBrake || (cmd.throttleDown && throttle_ <= 0.05f));
	flightModel_->SetWheelBrakeInput(brakeActive);

	return events;
}

Player::FrameEvents Player::UpdateWeapons(
	float gameDeltaTime,
	const Command& cmd,
	const ControlPermissions& perms,
	bool allowWeaponSwitch,
	bool canFireWeapon,
	BulletManager& bulletManager,
	MissileManager& missileManager,
	Camera* activeCamera) {
	FrameEvents events{};
	isFiringThisFrame_ = false;
	if (!flightModel_) {
		return events;
	}

	if (weaponSwitchCooldown_ > 0.0f) {
		weaponSwitchCooldown_ = (std::max)(0.0f, weaponSwitchCooldown_ - gameDeltaTime);
	}

	// マウススクロールホイールで機関砲 / ミサイルを切り替え
	if (controlMode_ != ControlMode::Autopilot && perms.allowWeapon && allowWeaponSwitch) {
		if (cmd.mouseWheelDelta != 0 && weaponSwitchCooldown_ <= 0.0f) {
			activeWeaponMode_ = (activeWeaponMode_ == WeaponMode::Gun) ? WeaponMode::Missile : WeaponMode::Gun;
			weaponSwitchCooldown_ = 0.12f;
		}
	}

	const bool allowFiring = (controlMode_ != ControlMode::Autopilot) && perms.allowWeapon && canFireWeapon;
	if (allowFiring && activeWeaponMode_ == WeaponMode::Gun && cmd.fireGun) {
		int ammoBefore = gunpod_.GetCurrentAmmo();
		gunpod_.Fire();
		if (gunpod_.GetCurrentAmmo() < ammoBefore) {
			isFiringThisFrame_ = true;
			events.firedGunThisFrame = true;

			Vector3 aircraftPos = flightModel_->GetPosition();
			Vector3 aircraftRight = flightModel_->GetRightDirection();
			Vector3 aircraftUp = flightModel_->GetUpDirection();
			Vector3 aircraftForward = flightModel_->GetForwardDirection();
			Vector3 aircraftVelocity = flightModel_->GetVelocity();

			muzzleFlash_.lastMuzzleLocalOffset = gunpod_.GetLastFiredMuzzleOffset();
			Vector3 firePos = Add(
				aircraftPos,
				Add(
					Add(
						Multiply(muzzleFlash_.lastMuzzleLocalOffset.x, aircraftRight),
						Multiply(muzzleFlash_.lastMuzzleLocalOffset.y, aircraftUp)),
					Multiply(muzzleFlash_.lastMuzzleLocalOffset.z, aircraftForward)
				)
			);
			Vector3 fireDir = aircraftForward;

			float muzzleSpeed = 500.0f;
			Vector3 muzzleVelocity = Multiply(muzzleSpeed, fireDir);
			Vector3 bulletVelocity = Add(aircraftVelocity, muzzleVelocity);

			bulletManager.SpawnBullet(firePos, bulletVelocity, 10.0f);
			GunCombatEffectEmitter::EmitMuzzleGas(firePos, fireDir, aircraftVelocity, aircraftUp);

			// --- 薬莢の放出エフェクト ---
			{
				Vector3 casingPos = Add(aircraftPos, Multiply(-2.0f, aircraftForward));
				casingPos = Add(casingPos, Multiply(-0.4f, aircraftRight));
				casingPos = Add(casingPos, Multiply(-0.5f, aircraftUp));

				ParticleParameters casingParams;
				Vector3 localMinVel = Add(Add(Multiply(-2.0f, aircraftRight), Multiply(-3.0f, aircraftUp)), Multiply(-18.0f, aircraftForward));
				Vector3 localMaxVel = Add(Add(Multiply(-0.5f, aircraftRight), Multiply(-1.0f, aircraftUp)), Multiply(-10.0f, aircraftForward));

				casingParams.minVelocity = Add(aircraftVelocity, localMinVel);
				casingParams.maxVelocity = Add(aircraftVelocity, localMaxVel);
				casingParams.acceleration = { 0.0f, -9.8f, 0.0f };
				casingParams.minLifeTime = 1.2f;
				casingParams.maxLifeTime = 1.8f;
				casingParams.minScale = 0.12f;
				casingParams.maxScale = 0.18f;
				casingParams.endScale = 0.08f;
				casingParams.fadeOut = true;
				casingParams.minColor = { 0.95f, 0.75f, 0.15f, 1.0f };
				casingParams.maxColor = { 1.0f, 0.85f, 0.30f, 1.0f };
				casingParams.minRotation = 0.0f;
				casingParams.maxRotation = 6.283185f;
				casingParams.minRotationSpeed = -15.0f;
				casingParams.maxRotationSpeed = 15.0f;
				casingParams.randomPositionRange = 0.0f;

				ParticleManager::GetInstance()->Emit("Casing", casingPos, casingParams, 1);
			}

			// マズルフラッシュの間引き
			muzzleFlash_.count++;
			if (muzzleFlash_.count % 2 == 0) {
				EffectManager::GetInstance()->EmitMuzzleFlash(firePos, fireDir);
				muzzleFlash_.timer = 0.08f;

				muzzleFlash_.randomScale = 0.8f + (rand() % 40) / 100.0f;
				muzzleFlash_.randomRoll = (rand() % 628) / 100.0f;
				muzzleFlash_.randomAlpha = 0.8f + (rand() % 20) / 100.0f;

				PointLight* pLight = Object3dCommon::GetInstance()->GetPointLightData();
				if (pLight) {
					pLight->position = firePos;
					pLight->color = { 1.0f, 0.4f, 0.05f, 1.0f };
					pLight->intensity = 8.0f;
					pLight->radius = 30.0f;
					pLight->decay = 2.0f;
				}
			}
		}
	} else if (allowFiring && activeWeaponMode_ == WeaponMode::Missile && cmd.fireMissile) {
		if (missileLauncher_ && missileLauncher_->IsReadyToFire() && missileManager.IsLocked()) {
			Vector3 localPylonOffset{};
			if (missileLauncher_->TryConsumeMissile(localPylonOffset)) {
				const Vector3 acPos = flightModel_->GetPosition();
				const Vector3 acRight = flightModel_->GetRightDirection();
				const Vector3 acUp = flightModel_->GetUpDirection();
				const Vector3 acFwd = flightModel_->GetForwardDirection();
				const Vector3 launchPos = Add(
					acPos,
					Add(Add(Multiply(localPylonOffset.x, acRight), Multiply(localPylonOffset.y, acUp)), Multiply(localPylonOffset.z, acFwd))
				);

				if (missileManager.LaunchLockedMissile(launchPos, flightModel_->GetVelocity(), acFwd)) {
					events.firedMissileThisFrame = true;
					if (activeCamera) {
						activeCamera->Shake(0.18f, 1.2f);
					}
				}
			}
		}
	}

	if (muzzleFlash_.timer > 0.0f) {
		muzzleFlash_.timer -= gameDeltaTime;
	}

	// 動的ライトの減衰
	PointLight* pLight = Object3dCommon::GetInstance()->GetPointLightData();
	if (pLight && pLight->intensity > 0.0f) {
		pLight->intensity -= (std::max)(24.0f, pLight->intensity * 8.0f) * gameDeltaTime;
		if (pLight->intensity < 0.0f) { pLight->intensity = 0.0f; }
	}

	return events;
}

void Player::UpdateSystems(float gameDeltaTime, bool updateGunPod) {
	if (updateGunPod && gameDeltaTime > 0.0001f) {
		gunpod_.Update(gameDeltaTime);
	}
	if (!flightModel_) {
		return;
	}

	CountermeasureSystem::AircraftEmitterState cmState{};
	cmState.position = flightModel_->GetPosition();
	cmState.velocity = flightModel_->GetVelocity();
	cmState.forward = flightModel_->GetForwardDirection();
	cmState.right = flightModel_->GetRightDirection();
	cmState.up = flightModel_->GetUpDirection();
	cmState.floorY = flightModel_->GetGroundElevation();
	countermeasures_.Update(gameDeltaTime, cmState);
}

void Player::ApplyThrottleImmediate(float throttle) {
	throttle_ = throttle;
	if (flightModel_) {
		flightModel_->SetThrottle(throttle_);
		flightModel_->SetThrottleInput(throttle_);
	}
}

void Player::ResetMouseAimToForward() {
	if (flightModel_) {
		mouseAimController_.ResetToDirection(flightModel_->GetForwardDirection());
	}
}

void Player::ReinitializeGunPod(const GunPodData& data) {
	gunpod_.Initialize(data);
	muzzleFlash_.lastMuzzleLocalOffset = gunpod_.GetLastFiredMuzzleOffset();
}

void Player::ResetMuzzleFlash() {
	isFiringThisFrame_ = false;
	muzzleFlash_.timer = 0.0f;
}
