#pragma once
#include "../../engine/Audio/AudioManager.h"

// ゲーム全体の仮BGM・SE・ループ環境音を一元管理するファサード
class GameSound {
public:
	struct StageFlightAudioParams {
		bool isPaused = false;
		bool isActiveFlight = false;
		float throttle = 0.6f;
		float afterburnerIntensity = 0.0f;
		float speedMps = 0.0f;
		bool isMissileSelected = false;
		int seekerState = 0; // 0:Off, 1:WarmingUp, 2:Searching, 3:Locking, 4:Locked
		float seekerLockProgress = 0.0f;
		bool isStalling = false;
		bool isLowHp = false;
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
	void PlayExplosion();
	void PlayAfterburnerIgnite();
	void PlayMissionClear();
	void PlayGameOverAlarm();

private:
	GameSound() = default;

	bool initialized_ = false;

	// ロード済みサウンドデータ
	SoundData bgmTitle_{};
	SoundData bgmCombat_{};
	SoundData loopJetEngine_{};
	SoundData loopAfterburner_{};
	SoundData loopSeekerGrowl_{};
	SoundData loopSeekerLock_{};

	SoundData seAbIgnite_{};
	SoundData seGunShot_{};
	SoundData seMissileLaunch_{};
	SoundData seFlarePop_{};
	SoundData seWeaponSwitch_{};
	SoundData seHitImpact_{};
	SoundData seExplosion_{};
	SoundData seUiMove_{};
	SoundData seUiClick_{};
	SoundData seBootActivate_{};
	SoundData seRadioOpen_{};
	SoundData seWarningBeep_{};
	SoundData seMissionClear_{};
	SoundData seAlarm_{};

	// アクティブなループボイスハンドル
	VoiceHandle hBgmTitle_ = 0;
	VoiceHandle hBgmCombat_ = 0;
	VoiceHandle hJetEngine_ = 0;
	VoiceHandle hAfterburner_ = 0;
	VoiceHandle hSeekerGrowl_ = 0;
	VoiceHandle hSeekerLock_ = 0;

	// 多重発火抑制・状態遷移用タイマー
	float uiMoveCooldown_ = 0.0f;
	float hitCooldown_ = 0.0f;
	float explosionCooldown_ = 0.0f;
	float warningCooldown_ = 0.0f;
	float prevAbIntensity_ = 0.0f;
	float smoothedJetPitch_ = 0.9f;
	float smoothedJetVol_ = 0.2f;
	uint32_t gunShotSeq_ = 0;
};
