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
	DawnEngine::SoundData bgmTitle_{};
	DawnEngine::SoundData bgmCombat_{};
	DawnEngine::SoundData loopJetEngine_{};
	DawnEngine::SoundData loopAfterburner_{};
	DawnEngine::SoundData loopSeekerGrowl_{};
	DawnEngine::SoundData loopSeekerLock_{};

	DawnEngine::SoundData seAbIgnite_{};
	DawnEngine::SoundData seGunShot_{};
	DawnEngine::SoundData seMissileLaunch_{};
	DawnEngine::SoundData seFlarePop_{};
	DawnEngine::SoundData seWeaponSwitch_{};
	DawnEngine::SoundData seHitImpact_{};
	DawnEngine::SoundData seExplosion_{};
	DawnEngine::SoundData seUiMove_{};
	DawnEngine::SoundData seUiClick_{};
	DawnEngine::SoundData seBootActivate_{};
	DawnEngine::SoundData seRadioOpen_{};
	DawnEngine::SoundData seWarningBeep_{};
	DawnEngine::SoundData seMissionClear_{};
	DawnEngine::SoundData seAlarm_{};
	DawnEngine::SoundData loopGroundRoll_{};
	DawnEngine::SoundData loopBellyScrape_{};
	DawnEngine::SoundData loopGearHydraulic_{};
	DawnEngine::SoundData seTouchdown_{};
	DawnEngine::SoundData seDragChute_{};

	// アクティブなループボイスハンドル
	DawnEngine::VoiceHandle hBgmTitle_ = 0;
	DawnEngine::VoiceHandle hBgmCombat_ = 0;
	DawnEngine::VoiceHandle hJetEngine_ = 0;
	DawnEngine::VoiceHandle hAfterburner_ = 0;
	DawnEngine::VoiceHandle hSeekerGrowl_ = 0;
	DawnEngine::VoiceHandle hSeekerLock_ = 0;
	DawnEngine::VoiceHandle hGroundRoll_ = 0;
	DawnEngine::VoiceHandle hBellyScrape_ = 0;
	DawnEngine::VoiceHandle hGearHydraulic_ = 0;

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
