#pragma once
#include "../../engine/Audio/AudioManager.h"

// ゲーム全体の仮BGM・SE・ループ環境音を一元管理するファサード
class GameSound {
public:
	struct StageFlightAudioParams {
		bool isPaused = false;
		bool isActiveFlight = false;
		bool engineRunning = true;
		float throttle = 0.6f;
		float afterburnerIntensity = 0.0f;
		float speedMps = 0.0f;
		bool isMissileSelected = false;
		int seekerState = 0; // 0:Off, 1:WarmingUp, 2:Searching, 3:Locking, 4:Locked
		float seekerLockProgress = 0.0f;
		bool isStalling = false;
		bool isLowHp = false;
		bool isOnGround = false;
		bool isBellyOnGround = false;
		float groundRollSpeed = 0.0f;
		float groundRoughness = 0.0f;
		float bellyScrapeIntensity = 0.0f;
		bool isGearMoving = false;
	};

	static GameSound* GetInstance();

	void Initialize();
	void Update(float dt);
	void Finalize();

	// BGM・ループ管理
	void StartTitleBgm();
	void StopTitleBgm();
	void StartCombatBgm();
	void StopCombatBgm();
	void StopStageLoops();
	void StopAllLoops();

	// ステージ飛行中の動的ループ音・警告音の更新
	void UpdateStageFlightAudio(const StageFlightAudioParams& params, float dt);

	// 各種ワンショットSE
	void PlayUIMove();
	void PlayUIClick();
	void PlayBootActivate();
	void PlayRadioOpen();
	void PlayGunShot();
	void PlayMissileLaunch();
	void PlayFlarePop();
	void PlayWeaponSwitch();
	void PlayHitImpact();
	void PlayPartBreak(bool isHeavy = false);
	void PlayExplosion();
	void PlayAfterburnerIgnite();
	void PlayMissionClear();
	void PlayGameOverAlarm();
	void PlayTouchdown(float intensity);
	void PlayDragChuteDeploy();

private:
	GameSound() = default;

	bool initialized_ = false;

	// ロード済みサウンドデータ
	dawnEngine::SoundData bgmTitle_{};
	dawnEngine::SoundData bgmCombat_{};
	dawnEngine::SoundData loopJetEngine_{};
	dawnEngine::SoundData loopAfterburner_{};
	dawnEngine::SoundData loopSeekerGrowl_{};
	dawnEngine::SoundData loopSeekerLock_{};

	dawnEngine::SoundData seAbIgnite_{};
	dawnEngine::SoundData seGunShot_{};
	dawnEngine::SoundData seMissileLaunch_{};
	dawnEngine::SoundData seFlarePop_{};
	dawnEngine::SoundData seWeaponSwitch_{};
	dawnEngine::SoundData seHitImpact_{};
	dawnEngine::SoundData seExplosion_{};
	dawnEngine::SoundData seUiMove_{};
	dawnEngine::SoundData seUiClick_{};
	dawnEngine::SoundData seBootActivate_{};
	dawnEngine::SoundData seRadioOpen_{};
	dawnEngine::SoundData seWarningBeep_{};
	dawnEngine::SoundData seMissionClear_{};
	dawnEngine::SoundData seAlarm_{};
	dawnEngine::SoundData loopGroundRoll_{};
	dawnEngine::SoundData loopBellyScrape_{};
	dawnEngine::SoundData loopGearHydraulic_{};
	dawnEngine::SoundData seTouchdown_{};
	dawnEngine::SoundData seDragChute_{};

	// アクティブなループボイスハンドル
	dawnEngine::VoiceHandle hBgmTitle_ = 0;
	dawnEngine::VoiceHandle hBgmCombat_ = 0;
	dawnEngine::VoiceHandle hJetEngine_ = 0;
	dawnEngine::VoiceHandle hAfterburner_ = 0;
	dawnEngine::VoiceHandle hSeekerGrowl_ = 0;
	dawnEngine::VoiceHandle hSeekerLock_ = 0;
	dawnEngine::VoiceHandle hGroundRoll_ = 0;
	dawnEngine::VoiceHandle hBellyScrape_ = 0;
	dawnEngine::VoiceHandle hGearHydraulic_ = 0;

	// 多重発火抑制・状態遷移用タイマー
	float uiMoveCooldown_ = 0.0f;
	float hitCooldown_ = 0.0f;
	float partBreakCooldown_ = 0.0f;
	float explosionCooldown_ = 0.0f;
	float warningCooldown_ = 0.0f;
	float touchdownCooldown_ = 0.0f;
	float prevAbIntensity_ = 0.0f;
	float smoothedJetPitch_ = 0.9f;
	float smoothedJetVol_ = 0.2f;
	uint32_t gunShotSeq_ = 0;
};
