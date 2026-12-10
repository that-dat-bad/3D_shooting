#pragma once
#include <memory>
#include "../../engine/base/Math/MyMath.h"
#include "../FlightModel/FlightModel.h"
#include "../FlightModel/FlightInstructor.h"
#include "../FlightModel/MouseAimController.h"
#include "../FlightModel/Payload/Gunpod.h"
#include "../FlightModel/Payload/MissileLauncher.h"
#include "../Effect/CountermeasureSystem.h"

class BulletManager;
namespace DawnEngine { class Camera; }
class MissileManager;

// プレイヤー: 入力収集・機体操縦・武装・カウンターメジャーを統合管理
class Player {
public:
	enum class ControlMode {
		Manual = 0,
		Autopilot = 1
	};

	enum class WeaponMode {
		Gun = 0,
		Missile = 1
	};

	struct ControlPermissions {
		bool allowSteering = true;
		bool allowThrottle = true;
		bool allowWeapon = true;
		bool allowSystemActions = true;
	};

	struct Command {
		bool throttleUp = false;
		bool throttleUpTrigger = false;
		bool throttleDown = false;
		bool throttleDownTrigger = false;
		float manualPitch = 0.0f;
		float manualRoll = 0.0f;
		float manualYaw = 0.0f;
		long mouseDeltaX = 0;
		long mouseDeltaY = 0;
		long mouseWheelDelta = 0;
		bool isCursorLocked = false;
		bool toggleMouseAim = false;
		bool toggleInstructor = false;
		bool toggleAoALimiter = false;
		bool cycleFlaps = false;
		bool toggleAirBrake = false;
		bool toggleGear = false;
		bool toggleDragChute = false;
		bool wheelBrake = false;
		bool fireGun = false;
		bool fireMissile = false;
		bool triggerCountermeasure = false;
		bool toggleNvd = false;
		bool triggerBailout = false;
		bool triggerPause = false;
	};

	struct FrameEvents {
		bool pauseRequested = false;
		bool bailoutRequested = false;
		bool nvdToggled = false;
		bool firedGunThisFrame = false;
		bool firedMissileThisFrame = false;
	};

	struct MuzzleFlashState {
		float timer = 0.0f;
		int count = 0;
		float randomScale = 1.0f;
		float randomRoll = 0.0f;
		float randomAlpha = 1.0f;
		MyMath::Vector3 lastMuzzleLocalOffset{ 0.0f, 0.0f, 8.0f };
	};

	void Initialize(FlightModel* flightModel, const GunPodData& gunpodData, int maxCountermeasures = 60);
	void ResetForSortie(float initialThrottle, const MyMath::Vector3& initialForward, bool startOnGround = false);

	void SetControlMode(ControlMode mode);
	ControlMode GetControlMode() const { return controlMode_; }
	void EnterAutopilot(bool invulnerable = true, bool disableGEffects = true);

	Command CollectInput() const;

	FrameEvents UpdateControls(
		float gameDeltaTime,
		float fixedDeltaTime,
		const Command& cmd,
		const ControlPermissions& perms,
		const DawnEngine::Camera* activeCamera,
		bool isFreeViewActive);

	FrameEvents UpdateWeapons(
		float gameDeltaTime,
		const Command& cmd,
		const ControlPermissions& perms,
		bool allowWeaponSwitch,
		bool canFireWeapon,
		BulletManager& bulletManager,
		MissileManager& missileManager,
		DawnEngine::Camera* activeCamera);

	void UpdateSystems(float gameDeltaTime, bool updateGunPod = true);

	// --- スロットル / WEP ---
	float GetThrottle() const { return throttle_; }
	void SetThrottle(float throttle) { throttle_ = throttle; }
	void ApplyThrottleImmediate(float throttle);
	bool& GetHoldWForWepRef() { return holdWForWep_; }
	const bool& GetHoldWForWepRef() const { return holdWForWep_; }

	// --- マウスエイム / インストラクター ---
	bool IsMouseAimEnabled() const { return mouseAimEnabled_; }
	void SetMouseAimEnabled(bool enabled) { mouseAimEnabled_ = enabled; mouseAimController_.SetEnabled(enabled); }
	MouseAimController& GetMouseAimController() { return mouseAimController_; }
	const MouseAimController& GetMouseAimController() const { return mouseAimController_; }
	void ResetMouseAimToForward();

	FlightInstructor& GetFlightInstructor() { return flightInstructor_; }
	const FlightInstructor& GetFlightInstructor() const { return flightInstructor_; }

	// --- 武装・カウンターメジャー ---
	WeaponMode GetActiveWeaponMode() const { return activeWeaponMode_; }
	bool IsMissileSelected() const { return activeWeaponMode_ == WeaponMode::Missile; }

	GunPod& GetGunPod() { return gunpod_; }
	const GunPod& GetGunPod() const { return gunpod_; }
	void ReinitializeGunPod(const GunPodData& data);

	MissileLauncher* GetMissileLauncher() { return missileLauncher_; }
	const MissileLauncher* GetMissileLauncher() const { return missileLauncher_; }

	CountermeasureSystem& GetCountermeasures() { return countermeasures_; }
	const CountermeasureSystem& GetCountermeasures() const { return countermeasures_; }

	// --- 射撃ビジュアル状態 ---
	bool IsFiringThisFrame() const { return isFiringThisFrame_; }
	const MuzzleFlashState& GetMuzzleFlashState() const { return muzzleFlash_; }
	void ResetMuzzleFlash();

private:
	FlightModel* flightModel_ = nullptr;
	MouseAimController mouseAimController_;
	FlightInstructor flightInstructor_;
	GunPod gunpod_;
	MissileLauncher* missileLauncher_ = nullptr; // 所有権は flightModel_ が保持
	CountermeasureSystem countermeasures_;

	ControlMode controlMode_ = ControlMode::Manual;
	bool mouseAimEnabled_ = true;
	WeaponMode activeWeaponMode_ = WeaponMode::Gun;
	float weaponSwitchCooldown_ = 0.0f;

	float throttle_ = 0.6f;
	float wepDetentTimer_ = 0.0f;
	bool holdWForWep_ = false;
	float manualPitchSmoothed_ = 0.0f;
	float manualRollSmoothed_ = 0.0f;
	float manualYawSmoothed_ = 0.0f;

	bool isFiringThisFrame_ = false;
	MuzzleFlashState muzzleFlash_{};
};
