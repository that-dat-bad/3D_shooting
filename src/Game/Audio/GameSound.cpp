#include "GameSound.h"
#include <algorithm>
#include <cmath>
using namespace dawnEngine;

GameSound* GameSound::GetInstance() {
	static GameSound instance;
	return &instance;
}

void GameSound::Initialize() {
	if (initialized_) {
		return;
	}
	AudioManager* audio = AudioManager::GetInstance();
	if (!audio) {
		return;
	}

	// BGM・ループ環境音ロード
	bgmTitle_        = audio->SoundLoadFile("assets/sounds/bgm_title_os.wav");
	bgmCombat_       = audio->SoundLoadFile("assets/sounds/bgm_combat.wav");
	loopJetEngine_   = audio->SoundLoadFile("assets/sounds/loop_jet_engine.wav");
	loopAfterburner_ = audio->SoundLoadFile("assets/sounds/loop_afterburner.wav");
	loopSeekerGrowl_ = audio->SoundLoadFile("assets/sounds/loop_seeker_growl.wav");
	loopSeekerLock_  = audio->SoundLoadFile("assets/sounds/loop_seeker_lock.wav");

	// ワンショット効果音ロード
	seAbIgnite_      = audio->SoundLoadFile("assets/sounds/se_ab_ignite.wav");
	seGunShot_       = audio->SoundLoadFile("assets/sounds/se_gun_shot.wav");
	seMissileLaunch_ = audio->SoundLoadFile("assets/sounds/se_missile_launch.wav");
	seFlarePop_      = audio->SoundLoadFile("assets/sounds/se_flare_pop.wav");
	seWeaponSwitch_  = audio->SoundLoadFile("assets/sounds/se_weapon_switch.wav");
	seHitImpact_     = audio->SoundLoadFile("assets/sounds/se_hit_impact.wav");
	seExplosion_     = audio->SoundLoadFile("assets/sounds/se_explosion.wav");
	seUiMove_        = audio->SoundLoadFile("assets/sounds/se_ui_move.wav");
	seUiClick_       = audio->SoundLoadFile("assets/sounds/se_ui_click.wav");
	seBootActivate_  = audio->SoundLoadFile("assets/sounds/se_boot_activate.wav");
	seRadioOpen_     = audio->SoundLoadFile("assets/sounds/se_radio_open.wav");
	seWarningBeep_   = audio->SoundLoadFile("assets/sounds/se_warning_beep.wav");
	seMissionClear_  = audio->SoundLoadFile("assets/sounds/se_mission_clear.wav");
	seAlarm_         = audio->SoundLoadFile("assets/sounds/Alarm01.wav");
	loopGroundRoll_  = audio->SoundLoadFile("assets/sounds/ground_roll.wav");
	loopBellyScrape_ = audio->SoundLoadFile("assets/sounds/belly_scrape.wav");
	loopGearHydraulic_ = audio->SoundLoadFile("assets/sounds/gear_hydraulic.wav");
	seTouchdown_     = audio->SoundLoadFile("assets/sounds/touchdown.wav");
	seDragChute_     = audio->SoundLoadFile("assets/sounds/drag_chute.wav");

	// エンジン層UI・エフェクトからの疎結合コールバックを登録
	audio->SetUIMoveCallback([]() { GameSound::GetInstance()->PlayUIMove(); });
	audio->SetUIClickCallback([]() { GameSound::GetInstance()->PlayUIClick(); });
	audio->SetHitImpactCallback([]() { GameSound::GetInstance()->PlayHitImpact(); });
	audio->SetExplosionCallback([]() { GameSound::GetInstance()->PlayExplosion(); });

	initialized_ = true;
}

void GameSound::Update(float dt) {
	const float safeDt = (std::max)(0.0f, dt);
	uiMoveCooldown_    = (std::max)(0.0f, uiMoveCooldown_ - safeDt);
	hitCooldown_       = (std::max)(0.0f, hitCooldown_ - safeDt);
	partBreakCooldown_ = (std::max)(0.0f, partBreakCooldown_ - safeDt);
	explosionCooldown_ = (std::max)(0.0f, explosionCooldown_ - safeDt);
	warningCooldown_   = (std::max)(0.0f, warningCooldown_ - safeDt);
	touchdownCooldown_ = (std::max)(0.0f, touchdownCooldown_ - safeDt);
}

void GameSound::Finalize() {
	if (!initialized_) {
		return;
	}
	StopAllLoops();

	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->ClearSoundCallbacks();
		audio->SoundUnload(&bgmTitle_);
		audio->SoundUnload(&bgmCombat_);
		audio->SoundUnload(&loopJetEngine_);
		audio->SoundUnload(&loopAfterburner_);
		audio->SoundUnload(&loopSeekerGrowl_);
		audio->SoundUnload(&loopSeekerLock_);
		audio->SoundUnload(&seAbIgnite_);
		audio->SoundUnload(&seGunShot_);
		audio->SoundUnload(&seMissileLaunch_);
		audio->SoundUnload(&seFlarePop_);
		audio->SoundUnload(&seWeaponSwitch_);
		audio->SoundUnload(&seHitImpact_);
		audio->SoundUnload(&seExplosion_);
		audio->SoundUnload(&seUiMove_);
		audio->SoundUnload(&seUiClick_);
		audio->SoundUnload(&seBootActivate_);
		audio->SoundUnload(&seRadioOpen_);
		audio->SoundUnload(&seWarningBeep_);
		audio->SoundUnload(&seMissionClear_);
		audio->SoundUnload(&seAlarm_);
		audio->SoundUnload(&loopGroundRoll_);
		audio->SoundUnload(&loopBellyScrape_);
		audio->SoundUnload(&loopGearHydraulic_);
		audio->SoundUnload(&seTouchdown_);
		audio->SoundUnload(&seDragChute_);
	}
	initialized_ = false;
}

void GameSound::StartTitleBgm() {
	if (!initialized_) return;
	AudioManager* audio = AudioManager::GetInstance();
	if (!audio) return;

	if (hBgmTitle_ == 0 || !audio->IsVoicePlaying(hBgmTitle_)) {
		hBgmTitle_ = audio->PlayWave(bgmTitle_, 0.24f, 1.0f, true);
	}
}

void GameSound::StopTitleBgm() {
	if (hBgmTitle_ != 0) {
		if (AudioManager* audio = AudioManager::GetInstance()) {
			audio->StopVoice(hBgmTitle_);
		}
		hBgmTitle_ = 0;
	}
}

void GameSound::StartCombatBgm() {
	if (!initialized_) return;
	AudioManager* audio = AudioManager::GetInstance();
	if (!audio) return;

	if (hBgmCombat_ == 0 || !audio->IsVoicePlaying(hBgmCombat_)) {
		hBgmCombat_ = audio->PlayWave(bgmCombat_, 0.22f, 1.0f, true);
	} else {
		audio->SetVoiceVolume(hBgmCombat_, 0.22f);
	}
}

void GameSound::StopCombatBgm() {
	if (hBgmCombat_ != 0) {
		if (AudioManager* audio = AudioManager::GetInstance()) {
			audio->StopVoice(hBgmCombat_);
		}
		hBgmCombat_ = 0;
	}
}

void GameSound::StopStageLoops() {
	AudioManager* audio = AudioManager::GetInstance();
	if (audio) {
		audio->StopVoice(hJetEngine_);
		audio->StopVoice(hAfterburner_);
		audio->StopVoice(hSeekerGrowl_);
		audio->StopVoice(hSeekerLock_);
		audio->StopVoice(hGroundRoll_);
		audio->StopVoice(hBellyScrape_);
		audio->StopVoice(hGearHydraulic_);
	}
	hJetEngine_ = 0;
	hAfterburner_ = 0;
	hSeekerGrowl_ = 0;
	hSeekerLock_ = 0;
	hGroundRoll_ = 0;
	hBellyScrape_ = 0;
	hGearHydraulic_ = 0;
	prevAbIntensity_ = 0.0f;
}

void GameSound::StopAllLoops() {
	StopTitleBgm();
	StopCombatBgm();
	StopStageLoops();
}

void GameSound::UpdateStageFlightAudio(const StageFlightAudioParams& params, float dt) {
	if (!initialized_) return;
	AudioManager* audio = AudioManager::GetInstance();
	if (!audio) return;

	if (params.isPaused) {
		if (hBgmCombat_ != 0) {
			audio->SetVoiceVolume(hBgmCombat_, 0.08f);
		}
		StopStageLoops();
		return;
	}

	if (!params.isActiveFlight) {
		if (hJetEngine_ != 0) audio->SetVoiceVolume(hJetEngine_, 0.10f);
		if (hAfterburner_ != 0) {
			audio->StopVoice(hAfterburner_);
			hAfterburner_ = 0;
		}
		if (hSeekerGrowl_ != 0) {
			audio->StopVoice(hSeekerGrowl_);
			hSeekerGrowl_ = 0;
		}
		if (hSeekerLock_ != 0) {
			audio->StopVoice(hSeekerLock_);
			hSeekerLock_ = 0;
		}
		if (hGroundRoll_ != 0) {
			audio->StopVoice(hGroundRoll_);
			hGroundRoll_ = 0;
		}
		if (hBellyScrape_ != 0) {
			audio->StopVoice(hBellyScrape_);
			hBellyScrape_ = 0;
		}
		if (hGearHydraulic_ != 0) {
			audio->StopVoice(hGearHydraulic_);
			hGearHydraulic_ = 0;
		}
		prevAbIntensity_ = 0.0f;
		return;
	}

	// 通常飛行：戦闘BGMの音量を適正化
	StartCombatBgm();

	// 1. ジェットエンジン音（エンジン停止・推力0%時は完全無音化）
	const float throttleNorm = std::clamp(params.throttle, 0.0f, 1.3f);
	const float speedNorm = std::clamp(params.speedMps / 260.0f, 0.0f, 1.0f);
	const bool engineActive = params.engineRunning && throttleNorm > 0.005f;
	const float targetVol = engineActive
		? (0.04f + 0.30f * std::clamp(throttleNorm, 0.0f, 1.0f) + 0.08f * speedNorm)
		: 0.0f;
	const float targetPitch = engineActive
		? (0.72f + 0.48f * throttleNorm + 0.15f * speedNorm)
		: 0.65f;
	const float alpha = 1.0f - std::exp(-8.0f * (std::max)(0.0f, dt));
	smoothedJetVol_ += (targetVol - smoothedJetVol_) * alpha;
	smoothedJetPitch_ += (targetPitch - smoothedJetPitch_) * alpha;

	if (!engineActive && smoothedJetVol_ <= 0.008f) {
		smoothedJetVol_ = 0.0f;
		if (hJetEngine_ != 0) {
			audio->StopVoice(hJetEngine_);
			hJetEngine_ = 0;
		}
	} else {
		if (hJetEngine_ == 0 || !audio->IsVoicePlaying(hJetEngine_)) {
			hJetEngine_ = audio->PlayWave(loopJetEngine_, smoothedJetVol_, smoothedJetPitch_, true);
		} else {
			audio->SetVoiceVolume(hJetEngine_, smoothedJetVol_);
			audio->SetVoicePitch(hJetEngine_, smoothedJetPitch_);
		}
	}

	// 2. アフターバーナー音（WEP点火トリガー＆燃焼ループ）
	const float ab = engineActive ? std::clamp(params.afterburnerIntensity, 0.0f, 1.0f) : 0.0f;
	if (prevAbIntensity_ <= 0.15f && ab > 0.15f) {
		PlayAfterburnerIgnite();
	}
	prevAbIntensity_ = ab;

	if (ab > 0.05f) {
		const float abVol = 0.38f * ab;
		if (hAfterburner_ == 0 || !audio->IsVoicePlaying(hAfterburner_)) {
			hAfterburner_ = audio->PlayWave(loopAfterburner_, abVol, 0.95f + 0.15f * ab, true);
		} else {
			audio->SetVoiceVolume(hAfterburner_, abVol);
			audio->SetVoicePitch(hAfterburner_, 0.95f + 0.15f * ab);
		}
	} else if (hAfterburner_ != 0) {
		audio->StopVoice(hAfterburner_);
		hAfterburner_ = 0;
	}

	// 3. IRミサイルシーカー探索・ロックオントーン
	if (params.isMissileSelected && (params.seekerState == 2 || params.seekerState == 3)) {
		if (hSeekerLock_ != 0) {
			audio->StopVoice(hSeekerLock_);
			hSeekerLock_ = 0;
		}
		const float growlPitch = (params.seekerState == 3)
			? (1.05f + 0.35f * std::clamp(params.seekerLockProgress, 0.0f, 1.0f))
			: 0.95f;
		const float growlVol = (params.seekerState == 3) ? 0.24f : 0.14f;
		if (hSeekerGrowl_ == 0 || !audio->IsVoicePlaying(hSeekerGrowl_)) {
			hSeekerGrowl_ = audio->PlayWave(loopSeekerGrowl_, growlVol, growlPitch, true);
		} else {
			audio->SetVoiceVolume(hSeekerGrowl_, growlVol);
			audio->SetVoicePitch(hSeekerGrowl_, growlPitch);
		}
	} else if (params.isMissileSelected && params.seekerState == 4) {
		if (hSeekerGrowl_ != 0) {
			audio->StopVoice(hSeekerGrowl_);
			hSeekerGrowl_ = 0;
		}
		if (hSeekerLock_ == 0 || !audio->IsVoicePlaying(hSeekerLock_)) {
			hSeekerLock_ = audio->PlayWave(loopSeekerLock_, 0.24f, 1.0f, true);
		}
	} else {
		if (hSeekerGrowl_ != 0) {
			audio->StopVoice(hSeekerGrowl_);
			hSeekerGrowl_ = 0;
		}
		if (hSeekerLock_ != 0) {
			audio->StopVoice(hSeekerLock_);
			hSeekerLock_ = 0;
		}
	}

	// 4. 地上滑走・胴体摩擦・脚油圧ループ音
	if (params.isOnGround && params.groundRollSpeed > 1.0f) {
		const float rollNorm = std::clamp(params.groundRollSpeed / 70.0f, 0.0f, 1.0f);
		const float roughNorm = std::clamp(params.groundRoughness, 0.0f, 1.0f);
		const float rollVol = std::clamp(rollNorm * (0.22f + 0.14f * roughNorm), 0.02f, 0.42f);
		const float rollPitch = 0.75f + 0.65f * rollNorm + 0.12f * roughNorm;
		if (hGroundRoll_ == 0 || !audio->IsVoicePlaying(hGroundRoll_)) {
			hGroundRoll_ = audio->PlayWave(loopGroundRoll_, rollVol, rollPitch, true);
		} else {
			audio->SetVoiceVolume(hGroundRoll_, rollVol);
			audio->SetVoicePitch(hGroundRoll_, rollPitch);
		}
	} else if (hGroundRoll_ != 0) {
		audio->StopVoice(hGroundRoll_);
		hGroundRoll_ = 0;
	}

	if (params.bellyScrapeIntensity > 0.05f) {
		const float scrapeNorm = std::clamp(params.bellyScrapeIntensity, 0.0f, 1.0f);
		const float scrapeVol = 0.42f * scrapeNorm;
		const float scrapePitch = 0.85f + 0.35f * scrapeNorm;
		if (hBellyScrape_ == 0 || !audio->IsVoicePlaying(hBellyScrape_)) {
			hBellyScrape_ = audio->PlayWave(loopBellyScrape_, scrapeVol, scrapePitch, true);
		} else {
			audio->SetVoiceVolume(hBellyScrape_, scrapeVol);
			audio->SetVoicePitch(hBellyScrape_, scrapePitch);
		}
	} else if (hBellyScrape_ != 0) {
		audio->StopVoice(hBellyScrape_);
		hBellyScrape_ = 0;
	}

	if (params.isGearMoving) {
		if (hGearHydraulic_ == 0 || !audio->IsVoicePlaying(hGearHydraulic_)) {
			hGearHydraulic_ = audio->PlayWave(loopGearHydraulic_, 0.24f, 1.0f, true);
		}
	} else if (hGearHydraulic_ != 0) {
		audio->StopVoice(hGearHydraulic_);
		hGearHydraulic_ = 0;
	}

	// 5. 失速・重損傷アラート
	if ((params.isStalling || params.isLowHp) && warningCooldown_ <= 0.0f) {
		audio->PlayWave(seWarningBeep_, 0.28f, params.isStalling ? 1.08f : 0.96f, false);
		warningCooldown_ = 0.85f;
	}
}

void GameSound::PlayUIMove() {
	if (!initialized_ || uiMoveCooldown_ > 0.0f) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seUiMove_, 0.30f, 1.0f, false);
		uiMoveCooldown_ = 0.045f;
	}
}

void GameSound::PlayUIClick() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seUiClick_, 0.38f, 1.0f, false);
	}
}

void GameSound::PlayBootActivate() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seBootActivate_, 0.42f, 1.0f, false);
	}
}

void GameSound::PlayRadioOpen() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seRadioOpen_, 0.36f, 1.0f, false);
	}
}

void GameSound::PlayGunShot() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		static constexpr float kPitchSeq[] = { 0.96f, 1.01f, 0.98f, 1.04f, 0.99f };
		const float pitch = kPitchSeq[gunShotSeq_ % 5u];
		++gunShotSeq_;
		audio->PlayWave(seGunShot_, 0.38f, pitch, false);
	}
}

void GameSound::PlayMissileLaunch() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seMissileLaunch_, 0.58f, 1.0f, false);
	}
}

void GameSound::PlayFlarePop() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seFlarePop_, 0.45f, 1.0f, false);
	}
}

void GameSound::PlayWeaponSwitch() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seWeaponSwitch_, 0.35f, 1.0f, false);
	}
}

void GameSound::PlayHitImpact() {
	if (!initialized_ || hitCooldown_ > 0.0f) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seHitImpact_, 0.42f, 1.0f, false);
		hitCooldown_ = 0.055f;
	}
}

void GameSound::PlayPartBreak(bool isHeavy) {
	if (!initialized_ || partBreakCooldown_ > 0.0f) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seHitImpact_, isHeavy ? 0.62f : 0.50f, isHeavy ? 0.68f : 0.82f, false);
		audio->PlayWave(seFlarePop_, 0.42f, isHeavy ? 0.58f : 0.72f, false);
		if (isHeavy) {
			audio->PlayWave(seExplosion_, 0.36f, 1.18f, false);
		}
		audio->PlayWave(seWarningBeep_, 0.22f, 0.92f, false);
		partBreakCooldown_ = 0.08f;
	}
}

void GameSound::PlayExplosion() {
	if (!initialized_ || explosionCooldown_ > 0.0f) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seExplosion_, 0.62f, 1.0f, false);
		explosionCooldown_ = 0.12f;
	}
}

void GameSound::PlayAfterburnerIgnite() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seAbIgnite_, 0.48f, 1.0f, false);
	}
}

void GameSound::PlayMissionClear() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seMissionClear_, 0.48f, 1.0f, false);
	}
}

void GameSound::PlayGameOverAlarm() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seAlarm_, 0.35f, 1.0f, false);
	}
}

void GameSound::PlayTouchdown(float intensity) {
	if (!initialized_ || touchdownCooldown_ > 0.0f) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		const float t = std::clamp(intensity, 0.15f, 1.0f);
		audio->PlayWave(seTouchdown_, 0.28f + 0.34f * t, 0.92f + 0.16f * t, false);
		touchdownCooldown_ = 0.14f;
	}
}

void GameSound::PlayDragChuteDeploy() {
	if (!initialized_) return;
	if (AudioManager* audio = AudioManager::GetInstance()) {
		audio->PlayWave(seDragChute_, 0.50f, 1.0f, false);
	}
}
