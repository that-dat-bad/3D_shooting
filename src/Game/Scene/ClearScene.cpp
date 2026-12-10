#define DIRECTINPUT_VERSION     0x0800
#include <dinput.h>
#include "ClearScene.h"
#include "../Audio/GameSound.h"
#include "../../engine/Graphics/Sprite/SpriteCommon.h"
#include "../../engine/Graphics/Text/TextRenderer.h"
#include "../../engine/Graphics/System/TextureManager.h"
#include "../../engine/Graphics/PostProcess/PostEffect.h"
#include "../../engine/Graphics/Model/Object3dCommon.h"
#include "../../engine/Graphics/Model/PrimitiveModel.h"
#include "../../engine/Graphics/Camera/CameraManager.h"
#include "../Environment/TerrainChunkManager.h"
#include "../System/GameResult.h"
#include "../System/AsyncPreloadManager.h"
#include "../../engine/Graphics/UI/UITextRegistry.h"
#include "../../io/Input.h"
#include "WinApp.h"
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <chrono>
#include "../../engine/base/Math/Easing.h"

#ifdef USE_IMGUI
#include "../../../external/imgui/imgui.h"
#endif
using namespace dawnEngine;

// 画面サイズ定数
static constexpr float kScreenWidth = static_cast<float>(WinApp::kClientWidth);
static constexpr float kScreenHeight = static_cast<float>(WinApp::kClientHeight);

ClearScene::ClearScene() {
	sSceneId_ = SceneId::kClear;
}

ClearScene::~ClearScene() {
}

void ClearScene::PrewarmAssets() {
	if (!isUIInitialized_) {
#ifdef _DEBUG
		auto tStart = std::chrono::high_resolution_clock::now();
#endif
		SpriteCommon* spriteCommon = SpriteCommon::GetInstance();

		// 必須テクスチャのロード
		TextureManager::GetInstance()->LoadTexture("assets/textures/white1x1.png");
		TextureManager::GetInstance()->LoadTexture("assets/textures/circle2.png");

		// ============================
		// 疑似OS環境および背景パネル初期化
		// ============================
		InitializeOS(spriteCommon, PseudoOS::Theme::TacticalCyan,
			"DAWN_OS TACTICAL OPERATION DEBRIEF [v4.12.0]",
			"MISSION DIRECTIVE // STATUS: OBJECTIVE ACCOMPLISHED",
			"DAWN_OS : MISSION DEBRIEF",
			{ 0.01f, 0.02f, 0.05f, 0.95f });

		// スタートメニュー項目の登録
		std::vector<PseudoOS::StartMenuItem> smItems = {
			{ "[01] REPLAY COMBAT SORTIE", [this]() { replayButton_.Click(); }, false },
			{ "[02] RETURN TO ROOT OS (TITLE)", [this]() { titleButton_.Click(); }, false },
			{ "[03] RESET WINDOW POSITIONS", [this]() {
				pseudoOS_.ResetWindowPositions();
			}, false },
			{ "[04] SYSTEM LOGOUT", []() { ::PostQuitMessage(0); }, true }
		};
		pseudoOS_.SetStartMenuItems(smItems);

		pseudoOS_.ClearWindows();

		// Window 0: メインデブリーフィングコンソール
		PseudoOS::Window win0;
		win0.id = 0;
		win0.title = "DEBRIEF : OPERATION DAWN [SUCCESS]";
		win0.pos = { 700.0f, 44.0f };
		win0.size = { 540.0f, 632.0f };
		win0.normalPos = win0.pos;
		win0.normalSize = win0.size;
		win0.titleBarHeight = 34.0f;
		win0.isOpen = true;
		win0.isMinimized = false;
		win0.animScale = 0.0f;
		win0.onDrawContent = [this](const PseudoOS::Window& win, PseudoOS* os) {
			DrawDebriefWindow(win);
		};
		pseudoOS_.AddWindow(win0);

		// メイン操作ウィンドウを初期状態で最前面＆FOCUSに設定
		pseudoOS_.BringWindowToFront(0);

		// ============================
		// 「MISSION COMPLETE」テキスト
		// ============================
		missionCompleteText_.Initialize("HackGen", "MISSION COMPLETE // DEBRIEF", 26.0f);
		missionCompleteText_.SetAnchorPoint({ 0.5f, 0.0f });
		missionCompleteText_.SetColor({ 0.25f, 0.95f, 0.85f, 1.0f });

		// ============================
		// リザルト情報テキスト
		// ============================
		float fontSize = 18.0f;
		Vector4 labelColor = { 0.55f, 0.85f, 0.95f, 0.95f };
		Vector4 valueColor = { 0.95f, 1.0f, 1.0f, 1.0f };

		// 撃破数
		enemiesDestroyedLabel_.Initialize("HackGen", "ENEMIES DESTROYED     :", fontSize);
		enemiesDestroyedLabel_.SetColor(labelColor);

		enemiesDestroyedValue_.Initialize("HackGen", "0 UNITS", 22.0f);
		enemiesDestroyedValue_.SetAnchorPoint({ 1.0f, 0.0f });
		enemiesDestroyedValue_.SetColor(valueColor);

		// クリアタイム
		clearTimeLabel_.Initialize("HackGen", "TOTAL SORTIE TIME     :", fontSize);
		clearTimeLabel_.SetColor(labelColor);

		clearTimeValue_.Initialize("HackGen", "00:00", 22.0f);
		clearTimeValue_.SetAnchorPoint({ 1.0f, 0.0f });
		clearTimeValue_.SetColor(valueColor);

		// 残りHP
		hpRemainingLabel_.Initialize("HackGen", "SURVIVING INTEGRITY   :", fontSize);
		hpRemainingLabel_.SetColor(labelColor);

		hpRemainingValue_.Initialize("HackGen", "100 %", 22.0f);
		hpRemainingValue_.SetAnchorPoint({ 1.0f, 0.0f });
		hpRemainingValue_.SetColor({ 0.3f, 1.0f, 0.5f, 1.0f });

		// ============================
		// ボタン配置
		// ============================
		float buttonWidth = 236.0f;
		float buttonHeight = 44.0f;

		replayButton_.Initialize(spriteCommon, "[01] REPLAY MISSION", 18.0f);
		replayButton_.SetLeftAligned(true, 42.0f);
		replayButton_.SetSize({ buttonWidth, buttonHeight });
		replayButton_.SetNormalColor({ 0.03f, 0.14f, 0.20f, 0.88f });
		replayButton_.SetHoverColor({ 0.08f, 0.35f, 0.50f, 0.95f });
		replayButton_.SetSelectedColor({ 0.12f, 0.55f, 0.75f, 0.98f });
		replayButton_.SetTextColor({ 0.40f, 0.90f, 1.00f, 0.95f });
		replayButton_.SetSelectedTextColor({ 0.90f, 1.00f, 1.00f, 1.0f });
		replayButton_.SetOnClick([this]() {
			btnClickFlashTimer_ = 0.18f;
			clickedButtonIdx_ = 0;
			isRewinding_ = true;
			rewindTimer_ = 0.0f;
			const std::string curMissionPath = MissionManager::GetInstance().GetCurrentFilePath();
			if (!curMissionPath.empty()) {
				AsyncPreloadManager::GetInstance()->StartStagePreloadAsync(curMissionPath);
			} else {
				AsyncPreloadManager::GetInstance()->StartStagePreloadAsync();
			}
		});

		titleButton_.Initialize(spriteCommon, "[02] RETURN TO BASE", 18.0f);
		titleButton_.SetLeftAligned(true, 42.0f);
		titleButton_.SetSize({ buttonWidth, buttonHeight });
		titleButton_.SetNormalColor({ 0.03f, 0.14f, 0.20f, 0.88f });
		titleButton_.SetHoverColor({ 0.08f, 0.35f, 0.50f, 0.95f });
		titleButton_.SetSelectedColor({ 0.12f, 0.55f, 0.75f, 0.98f });
		titleButton_.SetTextColor({ 0.40f, 0.90f, 1.00f, 0.95f });
		titleButton_.SetSelectedTextColor({ 0.90f, 1.00f, 1.00f, 1.0f });
		titleButton_.SetOnClick([this]() {
			btnClickFlashTimer_ = 0.18f;
			clickedButtonIdx_ = 1;
			isUploading_ = true;
			uploadTimer_ = 0.0f;
			pseudoOS_.PlayWindowCloseAnimation(0.28f);
		});

		selectionManager_.AddButton(&replayButton_);
		selectionManager_.AddButton(&titleButton_);

		// アップロード用スプライト
		uploadSprite_ = std::make_unique<Sprite>();
		uploadSprite_->Initialize(spriteCommon, "assets/textures/white1x1.png");

		isUIInitialized_ = true;

#ifdef _DEBUG
		auto tEnd = std::chrono::high_resolution_clock::now();
		double prewarmMs = std::chrono::duration<double, std::milli>(tEnd - tStart).count();
		char buf[256];
		snprintf(buf, sizeof(buf), "  [ClearScene::PrewarmAssets] Assets prewarmed in %.2f ms\n", prewarmMs);
		OutputDebugStringA(buf);

		FILE* fp = nullptr;
		if (fopen_s(&fp, "scene_transition.log", "a") == 0 && fp) {
			fputs(buf, fp);
			fclose(fp);
		}
#endif
	}
}

void ClearScene::Initialize() {
#ifdef _DEBUG
	auto tStart = std::chrono::high_resolution_clock::now();
#endif
	sSceneId_ = SceneId::kClear;
	SetOSCursorVisible(false);
	Input::GetInstance()->UnlockCursor();
	selectionManager_.Clear();
	animTimer_ = 0.0f;
	fadeInAlpha_ = 0.0f;

	const GameResult& result = GameResult::GetInstance();

	PrewarmAssets();

	// ウィンドウ位置リセット＆展開アニメーション開始
	pseudoOS_.ResetWindowPositions();
	pseudoOS_.PlayWindowOpenAnimation(0.35f);
	pseudoOS_.BringWindowToFront(0);

	// 3D等高線マップ & プレイヤー飛行軌跡用カメラの初期化
	usePreviewTrajectories_ = false;
	previewPlayerTraj_.clear();
	previewUnitTrajs_.clear();

	trajCenter_ = { 0.0f, 0.0f, 0.0f };
	curPlayerPos_ = { 0.0f, 0.0f, 0.0f };
	curPlayerForward_ = { 0.0f, 0.0f, 1.0f };
	curPlayerUp_ = { 0.0f, 1.0f, 0.0f };
	curPlayerSegIdx_ = 0;
	hasActivePlayerSample_ = false;

	trajOrbitDist_ = 1850.0f;
	camPitch_ = 0.56f;
	camYawSpeed_ = 0.08f;
	trajStartTimeSec_ = 0.0f;
	trajDurationSec_ = 0.0f;
	replayTimer_ = 0.0f;
	curReplayTime_ = 0.0f;
	replayPlayDuration_ = 1.0f;

	UpdateReplayState(0.0f);
	tacticalCam_.SetFovY(0.55f);
	tacticalCam_.SetNearClip(20.0f);
	tacticalCam_.SetFarClip(80000.0f);
	UpdateTacticalCamera();

	auto* tcm = TerrainChunkManager::GetInstance();
	if (tcm) {
		if (!tcm->IsLoaded()) {
			tcm->Initialize(Object3dCommon::GetInstance(), &tacticalCam_, result.terrainPath);
		}
		if (!hasSavedTerrainDrawDistance_) {
			savedTerrainDrawDistance_ = tcm->GetDrawDistance();
			hasSavedTerrainDrawDistance_ = true;
		}
		tcm->SetCamera(&tacticalCam_);
		tcm->SetDrawDistance(32000.0f);
		tcm->Update(trajCenter_, &tacticalCam_);
	}

	// 最新リザルト値の反映
	char enemyBuf[32];
	snprintf(enemyBuf, sizeof(enemyBuf), "%d UNITS", result.enemiesDestroyed);
	enemiesDestroyedValue_.SetText(enemyBuf);

	int minutes = static_cast<int>(result.clearTimeSeconds) / 60;
	int seconds = static_cast<int>(result.clearTimeSeconds) % 60;
	char timeBuf[32];
	snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", minutes, seconds);
	clearTimeValue_.SetText(timeBuf);

	int hpPercent = 0;
	if (result.playerMaxHP > 0.0f) {
		hpPercent = static_cast<int>((result.playerHPRemaining / result.playerMaxHP) * 100.0f);
	}
	char hpBuf[32];
	snprintf(hpBuf, sizeof(hpBuf), "%d %%", hpPercent);
	hpRemainingValue_.SetText(hpBuf);
	if (hpPercent >= 70) {
		hpRemainingValue_.SetColor({ 0.3f, 1.0f, 0.5f, 1.0f });
	} else if (hpPercent >= 30) {
		hpRemainingValue_.SetColor({ 1.0f, 0.9f, 0.3f, 1.0f });
	} else {
		hpRemainingValue_.SetColor({ 1.0f, 0.3f, 0.3f, 1.0f });
	}

	selectionManager_.Clear();
	selectionManager_.AddButton(&replayButton_);
	selectionManager_.AddButton(&titleButton_);

	isUploading_ = false;
	uploadTimer_ = 0.0f;
	isRewinding_ = false;
	rewindTimer_ = 0.0f;
	btnClickFlashTimer_ = 0.0f;
	clickedButtonIdx_ = -1;
	isAutoDemoActive_ = result.isClearAutoDemo;
	autoDemoTimer_ = 0.0f;
	isDemoUploadPreview_ = false;

	if (auto* w0 = pseudoOS_.GetWindow(HalcyonClearDefaults::kDefaultMainWinId)) {
		w0->title = result.isHalcyonDaysTutorial
			? HalcyonClearDefaults::kTutorialMainWinTitle
			: HalcyonClearDefaults::kDefaultMainWinTitle;
	}
	missionCompleteText_.SetText(result.isHalcyonDaysTutorial
		? HalcyonClearDefaults::kTutorialMissionHeader
		: HalcyonClearDefaults::kDefaultMissionHeader);
	titleButton_.SetLabel(result.isHalcyonDaysTutorial
		? HalcyonClearDefaults::kTutorialReturnBtnLabel
		: HalcyonClearDefaults::kDefaultReturnBtnLabel);
	selectionManager_.SetSelectedIndex(result.isHalcyonDaysTutorial
		? HalcyonClearDefaults::kReturnButtonIndex
		: HalcyonClearDefaults::kReplayButtonIndex);

	UITextRegistry::GetInstance()->Register("Clear_MissionComplete", &missionCompleteText_);
	UITextRegistry::GetInstance()->Register("Clear_EnemiesLabel", &enemiesDestroyedLabel_);
	UITextRegistry::GetInstance()->Register("Clear_EnemiesValue", &enemiesDestroyedValue_);
	UITextRegistry::GetInstance()->Register("Clear_TimeLabel", &clearTimeLabel_);
	UITextRegistry::GetInstance()->Register("Clear_TimeValue", &clearTimeValue_);
	UITextRegistry::GetInstance()->Register("Clear_HPLabel", &hpRemainingLabel_);
	UITextRegistry::GetInstance()->Register("Clear_HPValue", &hpRemainingValue_);
	UITextRegistry::GetInstance()->Register("Clear_BtnReplay", replayButton_.GetLabelText());
	UITextRegistry::GetInstance()->Register("Clear_BtnTitle", titleButton_.GetLabelText());

#ifdef _DEBUG
	auto tEnd = std::chrono::high_resolution_clock::now();
	double totalMs = std::chrono::duration<double, std::milli>(tEnd - tStart).count();
	char buf[256];
	snprintf(buf, sizeof(buf), "  [ClearScene::Initialize] Initialized in %.2f ms (%.4f s)\n", totalMs, totalMs / 1000.0);
	OutputDebugStringA(buf);

	FILE* fp = nullptr;
	if (fopen_s(&fp, "scene_transition.log", "a") == 0 && fp) {
		fputs(buf, fp);
		fclose(fp);
	}
#endif
}

void ClearScene::Update() {
	SetOSCursorVisible(false);
	float dt = 1.0f / 60.0f;
	animTimer_ += dt;
	GameSound::GetInstance()->StartTitleBgm();

	if (fadeInAlpha_ < 1.0f) {
		fadeInAlpha_ += 1.5f * dt;
		if (fadeInAlpha_ > 1.0f) fadeInAlpha_ = 1.0f;
	}

	if (btnClickFlashTimer_ > 0.0f) {
		btnClickFlashTimer_ -= dt;
		if (btnClickFlashTimer_ < 0.0f) btnClickFlashTimer_ = 0.0f;
	}

	UpdateReplayState(dt);
	UpdateTacticalCamera();
	if (auto* tcm = TerrainChunkManager::GetInstance(); tcm && tcm->IsLoaded()) {
		tcm->SetCamera(&tacticalCam_);
		tcm->Update(trajCenter_, &tacticalCam_);
	}

	Input* input = Input::GetInstance();
	if (isAutoDemoActive_ && input) {
		if (input->TriggerMouse(0) ||
		    input->TriggerKey(DIK_SPACE) ||
		    input->TriggerKey(DIK_RETURN) ||
		    input->TriggerKey(DIK_ESCAPE)) {
			isAutoDemoActive_ = false;
			isDemoUploadPreview_ = false;
		}
	}

	// 疑似OSデスクトップ環境更新
	pseudoOS_.Update(dt);

	if (isAutoDemoActive_) {
		UpdateAutoDemo(dt);
		if (sSceneId_ != SceneId::kClear) {
			return;
		}
	}

	// VHS巻き戻し演出
	if (isRewinding_) {
		rewindTimer_ += dt;
		if (rewindTimer_ >= kRewindDuration) {
			GameResult::GetInstance().isRetry = true;
			sSceneId_ = SceneId::kStage;
			return;
		}
	}
	// アップロード＆タイトル復帰演出
	else if (isUploading_) {
		uploadTimer_ += dt;
		if (!isDemoUploadPreview_ && uploadTimer_ >= 1.40f) {
			GameResult::GetInstance().titleEntryReason = TitleEntryReason::ReturnFromClear;
			sSceneId_ = SceneId::kTitle;
			return;
		}
	} else if (!isAutoDemoActive_) {
		int prevIndex = selectionManager_.GetSelectedIndex();
		selectionManager_.Update();
		int currIndex = selectionManager_.GetSelectedIndex();

		// キーボード/ゲームパッド操作があった場合、またはメニュー選択時はメインウィンドウを最前面フォーカスに維持
		if (input->TriggerKey(DIK_UP) || input->TriggerKey(DIK_DOWN) ||
		    input->TriggerKey(DIK_LEFT) || input->TriggerKey(DIK_RIGHT) ||
		    input->TriggerKey(DIK_RETURN) || input->TriggerKey(DIK_SPACE) ||
		    currIndex != prevIndex) {
			pseudoOS_.BringWindowToFront(0);
		}
	}

	// 中央ウィンドウの現在位置にボタン座標を追従
	auto* w0 = pseudoOS_.GetWindow(0);
	if (w0) {
		float btnY = w0->pos.y + w0->size.y - 70.0f;
		float b1X = w0->pos.x + 24.0f;
		float b2X = w0->pos.x + w0->size.x - 260.0f;
		replayButton_.SetPosition({ b1X, btnY });
		replayButton_.Update();
		titleButton_.SetPosition({ b2X, btnY });
		titleButton_.Update();

		missionCompleteText_.SetPosition({ w0->pos.x + w0->size.x * 0.5f, w0->pos.y + 44.0f });
		missionCompleteText_.Update();
	}

#ifdef USE_IMGUI
	ImGui::Begin("CLEAR SCENE DEBUG");
	ImGui::Text("FadeIn: %.2f", fadeInAlpha_);
	ImGui::Text("Rewinding: %s (%.2f)", isRewinding_ ? "YES" : "NO", rewindTimer_);
	ImGui::Text("Uploading: %s (%.2f)", isUploading_ ? "YES" : "NO", uploadTimer_);
	const GameResult& result = GameResult::GetInstance();
	ImGui::Text("Enemies: %d", result.enemiesDestroyed);
	ImGui::Text("Time: %.1fs", result.clearTimeSeconds);
	ImGui::Text("HP: %.1f/%.1f", result.playerHPRemaining, result.playerMaxHP);

	ImGui::Separator();
	const auto& activePlayerTraj = GetActivePlayerTrajectory();
	const auto& activeUnits = GetActiveUnitTrajectories();
	int allyCount = 0;
	int enemyCount = 0;
	int unknownCount = 0;
	for (const auto& u : activeUnits) {
		switch (u.faction) {
		case TacticalFaction::Ally:    ++allyCount; break;
		case TacticalFaction::Unknown: ++unknownCount; break;
		case TacticalFaction::Enemy:   ++enemyCount; break;
		default: break;
		}
	}
	ImGui::Text("Tactical Units [P:%d / A:%d / E:%d / U:%d]",
		activePlayerTraj.empty() ? 0 : 1, allyCount, enemyCount, unknownCount);
	ImGui::Checkbox("Show Enemies (Red)", &showEnemies_);
	ImGui::Checkbox("Show Allies (Blue)", &showAllies_);
	ImGui::Checkbox("Show Unknowns (Yellow)", &showUnknowns_);
	ImGui::Checkbox("Loop Replay", &loopReplay_);
	ImGui::SliderFloat("Orbit Distance", &trajOrbitDist_, 600.0f, 6000.0f);
	ImGui::SliderFloat("Camera Pitch", &camPitch_, 0.20f, 1.35f);
	if (replayPlayDuration_ > 0.01f) {
		if (ImGui::SliderFloat("Replay Time", &replayTimer_, 0.0f, replayPlayDuration_)) {
			UpdateReplayState(0.0f);
			UpdateTacticalCamera();
		}
	}
	if (ImGui::Button("Restart Replay")) {
		replayTimer_ = 0.0f;
		UpdateReplayState(0.0f);
		UpdateTacticalCamera();
	}
	ImGui::SameLine();
	if (ImGui::Button("Load Sample Units (Enemy/Ally/Unknown)")) {
		BuildPreviewTrajectories();
	}
	ImGui::End();
#endif
}

Vector4 ClearScene::GetFactionColor(TacticalFaction faction) {
	switch (faction) {
	case TacticalFaction::Player:  return { 0.16f, 0.90f, 0.34f, 1.00f }; // 緑（自機）
	case TacticalFaction::Ally:    return { 0.22f, 0.58f, 1.00f, 1.00f }; // 青（味方機）
	case TacticalFaction::Enemy:   return { 1.00f, 0.24f, 0.22f, 1.00f }; // 赤（敵機）
	case TacticalFaction::Unknown: return { 1.00f, 0.86f, 0.22f, 1.00f }; // 黄（不明機）
	default:                       return { 1.00f, 0.24f, 0.22f, 1.00f };
	}
}

const std::vector<TrajectorySample>& ClearScene::GetActivePlayerTrajectory() const {
	return usePreviewTrajectories_ ? previewPlayerTraj_ : GameResult::GetInstance().flightTrajectory;
}

const std::vector<UnitTrajectory>& ClearScene::GetActiveUnitTrajectories() const {
	return usePreviewTrajectories_ ? previewUnitTrajs_ : GameResult::GetInstance().unitTrajectories;
}

bool ClearScene::SampleTrajectoryAtTime(
	const std::vector<TrajectorySample>& samples,
	float timeSec,
	Vector3& outPos,
	Vector3& outForward,
	Vector3& outUp,
	size_t& outActiveSegIdx) {
	if (samples.empty()) {
		return false;
	}

	auto safeNorm = [](const Vector3& v, const Vector3& fallback) -> Vector3 {
		float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
		if (len > 0.0001f) {
			return { v.x / len, v.y / len, v.z / len };
		}
		return fallback;
	};

	if (samples.size() == 1 || timeSec <= samples.front().timeSec) {
		outPos = samples.front().pos;
		outForward = safeNorm(samples.front().forward, { 0.0f, 0.0f, 1.0f });
		outUp = safeNorm(samples.front().up, { 0.0f, 1.0f, 0.0f });
		outActiveSegIdx = 0;
		return true;
	}

	if (timeSec >= samples.back().timeSec) {
		outPos = samples.back().pos;
		outForward = safeNorm(samples.back().forward, { 0.0f, 0.0f, 1.0f });
		outUp = safeNorm(samples.back().up, { 0.0f, 1.0f, 0.0f });
		outActiveSegIdx = samples.size() - 2;
		return true;
	}

	auto it = std::upper_bound(samples.begin(), samples.end(), timeSec,
		[](float t, const TrajectorySample& s) {
			return t < s.timeSec;
		});
	size_t nextIdx = static_cast<size_t>(std::distance(samples.begin(), it));
	if (nextIdx == 0) {
		nextIdx = 1;
	} else if (nextIdx >= samples.size()) {
		nextIdx = samples.size() - 1;
	}
	size_t idx = nextIdx - 1;
	outActiveSegIdx = idx;

	const TrajectorySample& s0 = samples[idx];
	const TrajectorySample& s1 = samples[idx + 1];
	const float segDt = (std::max)(0.0001f, s1.timeSec - s0.timeSec);
	const float localT = std::clamp((timeSec - s0.timeSec) / segDt, 0.0f, 1.0f);

	outPos = {
		s0.pos.x + (s1.pos.x - s0.pos.x) * localT,
		s0.pos.y + (s1.pos.y - s0.pos.y) * localT,
		s0.pos.z + (s1.pos.z - s0.pos.z) * localT
	};
	outForward = safeNorm({
		s0.forward.x + (s1.forward.x - s0.forward.x) * localT,
		s0.forward.y + (s1.forward.y - s0.forward.y) * localT,
		s0.forward.z + (s1.forward.z - s0.forward.z) * localT
	}, safeNorm(s0.forward, { 0.0f, 0.0f, 1.0f }));
	outUp = safeNorm({
		s0.up.x + (s1.up.x - s0.up.x) * localT,
		s0.up.y + (s1.up.y - s0.up.y) * localT,
		s0.up.z + (s1.up.z - s0.up.z) * localT
	}, safeNorm(s0.up, { 0.0f, 1.0f, 0.0f }));

	return true;
}

void ClearScene::UpdateReplayState(float dt) {
	const auto& traj = GetActivePlayerTrajectory();
	if (traj.empty()) {
		trajStartTimeSec_ = 0.0f;
		trajDurationSec_ = 0.0f;
		replayPlayDuration_ = 1.0f;
		curReplayTime_ = 0.0f;
		hasActivePlayerSample_ = false;
		return;
	}

	trajStartTimeSec_ = traj.front().timeSec;
	trajDurationSec_ = (std::max)(0.0f, traj.back().timeSec - trajStartTimeSec_);
	replayPlayDuration_ = (trajDurationSec_ > 0.1f) ? std::clamp(trajDurationSec_, 4.0f, 14.0f) : 1.0f;

	replayTimer_ += dt;
	if (loopReplay_ && replayPlayDuration_ > 0.01f) {
		const float cyclePeriod = replayPlayDuration_ + 2.0f;
		replayTimer_ = std::fmod(replayTimer_, cyclePeriod);
	} else {
		replayTimer_ = std::clamp(replayTimer_, 0.0f, replayPlayDuration_);
	}

	const float playFrac = std::clamp(replayTimer_ / replayPlayDuration_, 0.0f, 1.0f);
	curReplayTime_ = trajStartTimeSec_ + trajDurationSec_ * playFrac;

	if (SampleTrajectoryAtTime(traj, curReplayTime_, curPlayerPos_, curPlayerForward_, curPlayerUp_, curPlayerSegIdx_)) {
		hasActivePlayerSample_ = true;
		// ACシリーズ同様、リプレイ再生中も自機を常にカメラ中心（注視点）に捉え続ける
		trajCenter_ = curPlayerPos_;
	}
}

void ClearScene::UpdateTacticalCamera() {
	const float pitch = camPitch_;
	const float yaw = animTimer_ * camYawSpeed_ + 0.45f;
	Vector3 camPos = {
		trajCenter_.x - trajOrbitDist_ * std::cos(pitch) * std::sin(yaw),
		trajCenter_.y + trajOrbitDist_ * std::sin(pitch),
		trajCenter_.z - trajOrbitDist_ * std::cos(pitch) * std::cos(yaw)
	};
	tacticalCam_.SetRotate({ pitch, yaw, 0.0f });
	tacticalCam_.SetTranslate(camPos);
	tacticalCam_.Update();
	Object3dCommon::GetInstance()->SetCameraPosition(camPos);
}

void ClearScene::BuildPreviewTrajectories() {
	previewPlayerTraj_.clear();
	previewUnitTrajs_.clear();

	const Vector3 baseOrigin = hasActivePlayerSample_ ? curPlayerPos_ : Vector3{ 0.0f, 260.0f, 0.0f };
	constexpr float kTotalSec = 12.0f;
	constexpr float kStepSec = 0.10f;
	const int numSteps = static_cast<int>(kTotalSec / kStepSec);

	auto makeForward = [](const Vector3& p0, const Vector3& p1) -> Vector3 {
		Vector3 d = { p1.x - p0.x, p1.y - p0.y, p1.z - p0.z };
		float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
		if (len > 0.0001f) {
			return { d.x / len, d.y / len, d.z / len };
		}
		return { 0.0f, 0.0f, 1.0f };
	};

	auto playerPosAt = [&](float t) -> Vector3 {
		float a = t * 0.24f;
		return {
			baseOrigin.x + std::sin(a) * 950.0f,
			baseOrigin.y + std::sin(t * 0.45f) * 90.0f,
			baseOrigin.z + t * 220.0f
		};
	};

	UnitTrajectory ally;
	ally.faction = TacticalFaction::Ally;
	ally.callsign = "ALLY";

	UnitTrajectory enemy1;
	enemy1.faction = TacticalFaction::Enemy;
	enemy1.callsign = "HOSTILE";
	enemy1.isDestroyed = true;
	enemy1.destroyedTimeSec = 7.5f;

	UnitTrajectory enemy2;
	enemy2.faction = TacticalFaction::Enemy;
	enemy2.callsign = "HOSTILE";

	UnitTrajectory unknown;
	unknown.faction = TacticalFaction::Unknown;
	unknown.callsign = "UNKNOWN";

	for (int i = 0; i <= numSteps; ++i) {
		const float t = i * kStepSec;
		const float tNext = t + kStepSec;

		// Player
		{
			Vector3 p0 = playerPosAt(t);
			Vector3 p1 = playerPosAt(tNext);
			previewPlayerTraj_.push_back({ p0, makeForward(p0, p1), { 0.0f, 1.0f, 0.0f }, t });
		}

		// Ally Wingman (formation offset)
		{
			auto posAt = [&](float tt) -> Vector3 {
				Vector3 pp = playerPosAt(tt);
				return { pp.x - 160.0f, pp.y + 35.0f, pp.z - 120.0f };
			};
			Vector3 p0 = posAt(t);
			Vector3 p1 = posAt(tNext);
			ally.samples.push_back({ p0, makeForward(p0, p1), { 0.0f, 1.0f, 0.0f }, t });
		}

		// Enemy 1 (intercepted & downed at 7.5s)
		if (t <= 7.55f) {
			auto posAt = [&](float tt) -> Vector3 {
				Vector3 pp = playerPosAt(tt);
				float converge = (std::max)(0.0f, 1.0f - tt / 7.5f);
				return {
					pp.x + 580.0f * converge + std::cos(tt * 0.9f) * 180.0f * converge,
					pp.y + 110.0f * converge,
					pp.z + 650.0f * converge
				};
			};
			Vector3 p0 = posAt(t);
			Vector3 p1 = posAt(tNext);
			enemy1.samples.push_back({ p0, makeForward(p0, p1), { 0.0f, 1.0f, 0.0f }, t });
		}

		// Enemy 2 (evasive break)
		{
			auto posAt = [&](float tt) -> Vector3 {
				return {
					baseOrigin.x - 420.0f - std::cos(tt * 0.35f) * 620.0f,
					baseOrigin.y + 140.0f + std::cos(tt * 0.5f) * 70.0f,
					baseOrigin.z + 400.0f + tt * 195.0f
				};
			};
			Vector3 p0 = posAt(t);
			Vector3 p1 = posAt(tNext);
			enemy2.samples.push_back({ p0, makeForward(p0, p1), { 0.0f, 1.0f, 0.0f }, t });
		}

		// Unknown fighter (high-speed crossing pass)
		{
			auto posAt = [&](float tt) -> Vector3 {
				return {
					baseOrigin.x - 1400.0f + tt * 290.0f,
					baseOrigin.y + 220.0f + std::sin(tt * 0.6f) * 60.0f,
					baseOrigin.z + 1800.0f - tt * 65.0f
				};
			};
			Vector3 p0 = posAt(t);
			Vector3 p1 = posAt(tNext);
			unknown.samples.push_back({ p0, makeForward(p0, p1), { 0.0f, 1.0f, 0.0f }, t });
		}
	}

	previewUnitTrajs_.push_back(std::move(ally));
	previewUnitTrajs_.push_back(std::move(enemy1));
	previewUnitTrajs_.push_back(std::move(enemy2));
	previewUnitTrajs_.push_back(std::move(unknown));

	usePreviewTrajectories_ = true;
	replayTimer_ = 0.0f;
	UpdateReplayState(0.0f);
	UpdateTacticalCamera();
}

void ClearScene::DrawTacticalAircraftMarker(
	PrimitiveModel* prim,
	const Vector3& pos,
	const Vector3& forward,
	const Vector3& up,
	float groundY,
	const Vector4& color,
	TacticalFaction faction,
	float scale) {
	if (!prim) return;

	// 垂直ドロップライン
	prim->DrawLine3D(pos, { pos.x, groundY + 4.0f, pos.z }, { color.x, color.y, color.z, 0.75f }, &tacticalCam_);

	Vector3 dir = forward;
	float dLen = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
	if (dLen > 0.001f) {
		dir = { dir.x / dLen, dir.y / dLen, dir.z / dLen };
	} else {
		dir = { 0.0f, 0.0f, 1.0f };
	}

	Vector3 rightV = {
		up.y * dir.z - up.z * dir.y,
		up.z * dir.x - up.x * dir.z,
		up.x * dir.y - up.y * dir.x
	};
	float rLen = std::sqrt(rightV.x * rightV.x + rightV.y * rightV.y + rightV.z * rightV.z);
	if (rLen < 0.001f) {
		rightV = { 1.0f, 0.0f, 0.0f };
	} else {
		rightV = { rightV.x / rLen, rightV.y / rLen, rightV.z / rLen };
	}
	Vector3 upV = {
		dir.y * rightV.z - dir.z * rightV.y,
		dir.z * rightV.x - dir.x * rightV.z,
		dir.x * rightV.y - dir.y * rightV.x
	};

	auto makePt = [&](float fOff, float rOff, float uOff) -> Vector3 {
		return {
			pos.x + dir.x * fOff + rightV.x * rOff + upV.x * uOff,
			pos.y + dir.y * fOff + rightV.y * rOff + upV.y * uOff,
			pos.z + dir.z * fOff + rightV.z * rOff + upV.z * uOff
		};
	};

	// コンパクトで視認性の高いカーナビ風3Dシェブロン
	const float hThick = 6.5f * scale;
	const float fTip = 48.0f * scale;
	const float fTail = -34.0f * scale;
	const float fNotch = -16.0f * scale;
	const float rWing = 28.0f * scale;
	Vector3 topPts[4] = {
		makePt(fTip,   0.0f,   hThick),
		makePt(fTail, -rWing,  hThick),
		makePt(fNotch, 0.0f,   hThick),
		makePt(fTail,  rWing,  hThick)
	};
	Vector3 botPts[4] = {
		makePt(fTip,   0.0f,  -hThick),
		makePt(fTail, -rWing, -hThick),
		makePt(fNotch, 0.0f,  -hThick),
		makePt(fTail,  rWing, -hThick)
	};
	// 陣営カラーソリッド面
	prim->DrawTriangle3D(topPts[0], topPts[1], topPts[2], color, &tacticalCam_);
	prim->DrawTriangle3D(topPts[0], topPts[2], topPts[3], color, &tacticalCam_);
	prim->DrawTriangle3D(botPts[0], botPts[1], botPts[2], color, &tacticalCam_);
	prim->DrawTriangle3D(botPts[0], botPts[2], botPts[3], color, &tacticalCam_);
	for (int k = 0; k < 4; ++k) {
		int nk = (k + 1) % 4;
		prim->DrawTriangle3D(topPts[k], botPts[k], botPts[nk], color, &tacticalCam_);
		prim->DrawTriangle3D(topPts[k], botPts[nk], topPts[nk], color, &tacticalCam_);
	}

	// 枠線
	const float edgeExpand = 0.4f * scale;
	Vector3 edgeTopPts[4] = {
		makePt(fTip + edgeExpand,   0.0f,                 hThick + edgeExpand),
		makePt(fTail - edgeExpand, -rWing - edgeExpand,   hThick + edgeExpand),
		makePt(fNotch - edgeExpand, 0.0f,                 hThick + edgeExpand),
		makePt(fTail - edgeExpand,  rWing + edgeExpand,   hThick + edgeExpand)
	};
	Vector3 edgeBotPts[4] = {
		makePt(fTip + edgeExpand,   0.0f,                -hThick - edgeExpand),
		makePt(fTail - edgeExpand, -rWing - edgeExpand,  -hThick - edgeExpand),
		makePt(fNotch - edgeExpand, 0.0f,                -hThick - edgeExpand),
		makePt(fTail - edgeExpand,  rWing + edgeExpand,  -hThick - edgeExpand)
	};
	const Vector4 edgeCol = { color.x * 0.35f, color.y * 0.35f, color.z * 0.35f, 1.00f };
	for (int k = 0; k < 4; ++k) {
		int nk = (k + 1) % 4;
		prim->DrawLine3D(edgeTopPts[k], edgeTopPts[nk], edgeCol, &tacticalCam_);
		prim->DrawLine3D(edgeBotPts[k], edgeBotPts[nk], edgeCol, &tacticalCam_);
		prim->DrawLine3D(edgeTopPts[k], edgeBotPts[k], edgeCol, &tacticalCam_);
	}
	prim->DrawLine3D(edgeTopPts[0], edgeTopPts[2], edgeCol, &tacticalCam_);

	// 不明機（UNKNOWN）は視認識別用の菱形レティクルを追加描画
	if (faction == TacticalFaction::Unknown) {
		const float pulseDiam = (62.0f + 8.0f * std::sin(animTimer_ * 5.0f)) * scale;
		const Vector3 d0 = { pos.x + pulseDiam, pos.y, pos.z };
		const Vector3 d1 = { pos.x, pos.y, pos.z + pulseDiam };
		const Vector3 d2 = { pos.x - pulseDiam, pos.y, pos.z };
		const Vector3 d3 = { pos.x, pos.y, pos.z - pulseDiam };
		const Vector4 diamCol = { color.x, color.y, color.z, 0.92f };
		prim->DrawLine3D(d0, d1, diamCol, &tacticalCam_);
		prim->DrawLine3D(d1, d2, diamCol, &tacticalCam_);
		prim->DrawLine3D(d2, d3, diamCol, &tacticalCam_);
		prim->DrawLine3D(d3, d0, diamCol, &tacticalCam_);
	}

	// 地表の小さな着地点リング
	uint32_t ringTex = TextureManager::GetInstance()->GetTextureIndexByFilePath("assets/textures/circle2.png");
	float pulse = 1.0f + 0.18f * std::sin(animTimer_ * 4.5f);
	float ringRadius = 65.0f * scale * pulse;
	prim->DrawRing(
		{ ringRadius, ringRadius, 1.0f },
		{ 1.5707963f, 0.0f, animTimer_ * 0.9f },
		{ pos.x, groundY + 8.0f, pos.z },
		{ color.x, color.y, color.z, 0.75f },
		ringTex,
		&tacticalCam_,
		BlendMode::kAdd);
}

void ClearScene::DrawTacticalDestroyedMarker(
	PrimitiveModel* prim,
	const Vector3& pos,
	float groundY,
	const Vector4& color) {
	if (!prim) return;

	prim->DrawLine3D(pos, { pos.x, groundY + 4.0f, pos.z }, { color.x, color.y, color.z, 0.45f }, &tacticalCam_);

	const float arm = 34.0f;
	const Vector4 crossCol = { color.x, color.y, color.z, 0.95f };
	prim->DrawLine3D({ pos.x - arm, pos.y, pos.z - arm }, { pos.x + arm, pos.y, pos.z + arm }, crossCol, &tacticalCam_);
	prim->DrawLine3D({ pos.x - arm, pos.y, pos.z + arm }, { pos.x + arm, pos.y, pos.z - arm }, crossCol, &tacticalCam_);
	prim->DrawLine3D({ pos.x - arm, pos.y + 4.0f, pos.z - arm }, { pos.x + arm, pos.y + 4.0f, pos.z + arm }, crossCol, &tacticalCam_);
	prim->DrawLine3D({ pos.x - arm, pos.y + 4.0f, pos.z + arm }, { pos.x + arm, pos.y + 4.0f, pos.z - arm }, crossCol, &tacticalCam_);

	uint32_t ringTex = TextureManager::GetInstance()->GetTextureIndexByFilePath("assets/textures/circle2.png");
	prim->DrawRing(
		{ 46.0f, 46.0f, 1.0f },
		{ 1.5707963f, 0.0f, 0.0f },
		{ pos.x, groundY + 8.0f, pos.z },
		{ color.x, color.y, color.z, 0.40f },
		ringTex,
		&tacticalCam_,
		BlendMode::kAdd);
}

void ClearScene::Draw() {
	// 1. 3D等高線地形 + 航空機飛行軌跡の描画
	if (auto* tcm = TerrainChunkManager::GetInstance(); tcm && tcm->IsLoaded()) {
		tcm->DrawContourMap(&tacticalCam_);
	}

	const auto& traj = GetActivePlayerTrajectory();
	const auto& unitTrajs = GetActiveUnitTrajectories();
	if (PrimitiveModel* prim = PrimitiveModel::GetInstance(); prim) {
		auto* tcm = TerrainChunkManager::GetInstance();

		// 1a. 自機軌跡と自機マーカー
		if (!traj.empty()) {
			const Vector4 playerGreen = GetFactionColor(TacticalFaction::Player);
			const Vector4 trajCol = playerGreen;
			const Vector4 trajFutureCol = { playerGreen.x, playerGreen.y, playerGreen.z, 0.25f };
			const Vector4 trajGroundCol = { playerGreen.x, playerGreen.y, playerGreen.z, 0.40f };

			if (traj.size() >= 2 && trajDurationSec_ > 0.001f) {
				const size_t step = (std::max)(static_cast<size_t>(1), traj.size() / 400);
				size_t prevIdx = 0;
				for (size_t i = step; i < traj.size(); i += step) {
					if (i <= curPlayerSegIdx_) {
						const Vector3& a = traj[prevIdx].pos;
						const Vector3& b = traj[i].pos;
						prim->DrawLine3D(a, b, trajCol, &tacticalCam_);
						prim->DrawLine3D({ a.x, a.y + 4.0f, a.z }, { b.x, b.y + 4.0f, b.z }, trajCol, &tacticalCam_);
						if (tcm && tcm->IsLoaded()) {
							float ga = tcm->GetTerrainHeightAt(a.x, a.z, 0.0f) + 5.0f;
							float gb = tcm->GetTerrainHeightAt(b.x, b.z, 0.0f) + 5.0f;
							prim->DrawLine3D({ a.x, ga, a.z }, { b.x, gb, b.z }, trajGroundCol, &tacticalCam_);
						}
						prevIdx = i;
					} else {
						break;
					}
				}
				// 最後のステップ頂点から現在の補間済み自機座標まで接続
				{
					const Vector3& a = traj[prevIdx].pos;
					const Vector3& b = curPlayerPos_;
					prim->DrawLine3D(a, b, trajCol, &tacticalCam_);
					prim->DrawLine3D({ a.x, a.y + 4.0f, a.z }, { b.x, b.y + 4.0f, b.z }, trajCol, &tacticalCam_);
					if (tcm && tcm->IsLoaded()) {
						float ga = tcm->GetTerrainHeightAt(a.x, a.z, 0.0f) + 5.0f;
						float gb = tcm->GetTerrainHeightAt(b.x, b.z, 0.0f) + 5.0f;
						prim->DrawLine3D({ a.x, ga, a.z }, { b.x, gb, b.z }, trajGroundCol, &tacticalCam_);
					}
				}

				// 未到達の未来軌跡を薄く描画
				if (curReplayTime_ < traj.back().timeSec) {
					size_t nextFutureIdx = (std::min)(curPlayerSegIdx_ + step, traj.size() - 1);
					prim->DrawLine3D(curPlayerPos_, traj[nextFutureIdx].pos, trajFutureCol, &tacticalCam_);
					for (size_t i = nextFutureIdx; i + 1 < traj.size(); i += step) {
						size_t j = (std::min)(i + step, traj.size() - 1);
						prim->DrawLine3D(traj[i].pos, traj[j].pos, trajFutureCol, &tacticalCam_);
					}
				}
			}
		}

		// 1b. 敵機・味方機・不明機の軌跡とマーカー
		auto isFactionVisible = [this](TacticalFaction f) {
			switch (f) {
			case TacticalFaction::Ally:    return showAllies_;
			case TacticalFaction::Enemy:   return showEnemies_;
			case TacticalFaction::Unknown: return showUnknowns_;
			default:                       return true;
			}
		};

		size_t visibleUnitCount = 0;
		for (const auto& unit : unitTrajs) {
			if (!unit.samples.empty() && isFactionVisible(unit.faction)) {
				++visibleUnitCount;
			}
		}
		const size_t maxSegsPerUnit = std::clamp<size_t>(1600 / (std::max)(static_cast<size_t>(1), visibleUnitCount), 40, 180);

		for (const auto& unit : unitTrajs) {
			if (unit.samples.empty() || !isFactionVisible(unit.faction)) {
				continue;
			}
			const auto& samples = unit.samples;
			if (curReplayTime_ < samples.front().timeSec) {
				continue; // まだ出現していない機体
			}

			const Vector4 unitCol = GetFactionColor(unit.faction);
			const float unitEndTime = samples.back().timeSec;
			const bool isDownNow = unit.isDestroyed && (curReplayTime_ >= unitEndTime);
			const float sampleTime = (std::min)(curReplayTime_, unitEndTime);

			Vector3 uPos{};
			Vector3 uFwd{ 0.0f, 0.0f, 1.0f };
			Vector3 uUp{ 0.0f, 1.0f, 0.0f };
			size_t uSegIdx = 0;
			if (!SampleTrajectoryAtTime(samples, sampleTime, uPos, uFwd, uUp, uSegIdx)) {
				continue;
			}

			const float trailAlpha = isDownNow ? 0.45f : 0.85f;
			const Vector4 trailCol = { unitCol.x, unitCol.y, unitCol.z, trailAlpha };

			if (samples.size() >= 2) {
				const size_t step = (std::max)(static_cast<size_t>(1), samples.size() / maxSegsPerUnit);
				size_t prevIdx = 0;
				for (size_t i = step; i < samples.size(); i += step) {
					if (i <= uSegIdx) {
						prim->DrawLine3D(samples[prevIdx].pos, samples[i].pos, trailCol, &tacticalCam_);
						prevIdx = i;
					} else {
						break;
					}
				}
				prim->DrawLine3D(samples[prevIdx].pos, uPos, trailCol, &tacticalCam_);
			}

			const float groundY = (tcm && tcm->IsLoaded()) ? tcm->GetTerrainHeightAt(uPos.x, uPos.z, 0.0f) : 0.0f;
			if (isDownNow) {
				DrawTacticalDestroyedMarker(prim, uPos, groundY, unitCol);
			} else {
				const float markerScale = (unit.faction == TacticalFaction::Unknown) ? 0.88f : 0.85f;
				DrawTacticalAircraftMarker(prim, uPos, uFwd, uUp, groundY, unitCol, unit.faction, markerScale);
			}
		}

		// 1c. 自機マーカーを最後に描画（常に最前面・視認性確保）
		if (hasActivePlayerSample_) {
			const Vector4 playerGreen = GetFactionColor(TacticalFaction::Player);
			const float groundY = (tcm && tcm->IsLoaded()) ? tcm->GetTerrainHeightAt(curPlayerPos_.x, curPlayerPos_.z, 0.0f) : 0.0f;
			DrawTacticalAircraftMarker(prim, curPlayerPos_, curPlayerForward_, curPlayerUp_, groundY, playerGreen, TacticalFaction::Player, 1.0f);
		}
	}

	// CRTモニター感・走査線・ブルーム・微細色収差の適用
	PostEffect* postEffect = PostEffect::GetInstance();
	if (postEffect) {
		postEffect->ClearActiveEffects();

		if (isRewinding_) {
			// 本物のVHS巻き戻しシェーダー
			ActivePostEffect scanline;
			scanline.type = PostEffectType::kScanLine;
			scanline.intensity = 0.60f;
			scanline.dirX = 260.0f;
			scanline.dirY = -55.0f; // 超高速巻き戻しスクロール
			postEffect->AddActiveEffect(scanline);

			ActivePostEffect noise;
			noise.type = PostEffectType::kRandom;
			noise.intensity = 0.45f;
			postEffect->AddActiveEffect(noise);

			ActivePostEffect chromatic;
			chromatic.type = PostEffectType::kChromaticAberration;
			chromatic.intensity = 0.08f;
			postEffect->AddActiveEffect(chromatic);

			ActivePostEffect dist;
			dist.type = PostEffectType::kLensDistortion;
			dist.intensity = 0.10f;
			postEffect->AddActiveEffect(dist);
		} else {
			// 1. ネオン・シアン発光ブルーム
			ActivePostEffect bloom;
			bloom.type = PostEffectType::kBloom;
			bloom.intensity = 0.85f;
			bloom.dirX = 1.10f; // ブルーム強度
			bloom.dirY = 0.72f; // 輝度閾値
			postEffect->AddActiveEffect(bloom);

			// 2. CRTモニター走査線
			ActivePostEffect scanline;
			scanline.type = PostEffectType::kScanLine;
			scanline.intensity = 0.08f;
			scanline.dirX = 520.0f; // 走査線の細かさ
			scanline.dirY = 5.0f;   // 穏やかなスクロール
			postEffect->AddActiveEffect(scanline);

			// 3. 微細モニターノイズ
			ActivePostEffect noise;
			noise.type = PostEffectType::kRandom;
			noise.intensity = 0.12f;
			postEffect->AddActiveEffect(noise);

			// 4. 上品な色収差
			ActivePostEffect chromatic;
			chromatic.type = PostEffectType::kChromaticAberration;
			chromatic.intensity = 0.006f;
			postEffect->AddActiveEffect(chromatic);

			// 5. 四隅のCRTビネット
			ActivePostEffect vig;
			vig.type = PostEffectType::kVignette;
			vig.intensity = 0.28f;
			postEffect->AddActiveEffect(vig);
		}
	}
}

void ClearScene::DrawTacticalLegendUI() {
	TextRenderer* tr = TextRenderer::GetInstance();
	if (!tr) return;

	const auto& playerTraj = GetActivePlayerTrajectory();
	const auto& unitTrajs = GetActiveUnitTrajectories();

	int allyTotal = 0, enemyTotal = 0, unknownTotal = 0;
	for (const auto& u : unitTrajs) {
		if (u.samples.empty()) continue;
		switch (u.faction) {
		case TacticalFaction::Ally:    ++allyTotal; break;
		case TacticalFaction::Enemy:   ++enemyTotal; break;
		case TacticalFaction::Unknown: ++unknownTotal; break;
		default: break;
		}
	}

	const float boxX = 18.0f;
	const float boxY = 556.0f;
	const float boxW = 228.0f;
	const float boxH = 116.0f;

	pseudoOS_.DrawPanel({ boxX, boxY }, { boxW, boxH },
		{ 0.01f, 0.04f, 0.07f, 0.86f }, { 0.20f, 0.72f, 0.90f, 0.75f }, 1.0f);
	tr->Print("HackGen", "TACTICAL IFF LEGEND", boxX + 12.0f, boxY + 8.0f, 11.5f,
		{ 0.45f, 0.95f, 1.0f, 0.95f });

	struct LegendRow {
		TacticalFaction faction;
		const char* label;
		int count;
		bool visible;
	};
	const LegendRow rows[4] = {
		{ TacticalFaction::Player,  "PLAYER",  playerTraj.empty() ? 0 : 1, true },
		{ TacticalFaction::Ally,    "ALLY",    allyTotal,                  showAllies_ },
		{ TacticalFaction::Enemy,   "ENEMY",   enemyTotal,                 showEnemies_ },
		{ TacticalFaction::Unknown, "UNKNOWN", unknownTotal,               showUnknowns_ }
	};

	float rowY = boxY + 30.0f;
	for (const auto& row : rows) {
		Vector4 col = GetFactionColor(row.faction);
		if (!row.visible) {
			col.w = 0.30f;
		}
		pseudoOS_.DrawRect({ boxX + 14.0f, rowY + 3.0f }, { 10.0f, 10.0f }, col);
		char buf[48];
		snprintf(buf, sizeof(buf), "%-7s : %2d", row.label, row.count);
		tr->Print("HackGen", buf, boxX + 32.0f, rowY, 11.0f,
			{ 0.88f, 0.96f, 1.0f, row.visible ? 0.95f : 0.40f });
		rowY += 20.0f;
	}
}

void ClearScene::DrawUI() {
	auto DrawRectHelper = [this](const Vector2& pos, const Vector2& size, const Vector4& col, BlendMode blend = BlendMode::kNormal) {
		if (!uploadSprite_) return;
		uploadSprite_->SetBlendMode(blend);
		uploadSprite_->SetPosition(pos);
		uploadSprite_->SetAnchorPoint({ 0.0f, 0.0f });
		uploadSprite_->SetSize(size);
		uploadSprite_->SetRotation(0.0f);
		uploadSprite_->SetColor(col);
		uploadSprite_->Update();
		uploadSprite_->Draw();
	};

	// 1. 背景パネルは3D等高線マップを見せるため透過

	// 画面全体のゆっくり動くサイバースキャンビーム
	float beamY = std::fmod(animTimer_ * 80.0f, kScreenHeight - 32.0f);
	DrawRectHelper({ 0.0f, beamY }, { kScreenWidth, 2.0f }, { 0.25f, 0.85f, 1.0f, 0.18f }, BlendMode::kAdd);

	// IFF凡例HUD
	DrawTacticalLegendUI();

	// 2. 疑似OSデスクトップ環境
	pseudoOS_.Draw();

	if (isAutoDemoActive_) {
		const float bannerW = 480.0f;
		const float bannerH = 24.0f;
		const float bannerX = (kScreenWidth - bannerW) * 0.5f;
		const float bannerY = 10.0f;
		const float blink = (std::fmod(animTimer_, 1.0f) < 0.72f) ? 1.0f : 0.65f;
		pseudoOS_.DrawPanel({ bannerX, bannerY }, { bannerW, bannerH },
			{ 0.01f, 0.05f, 0.08f, 0.94f }, { 0.30f, 0.95f, 1.0f, 0.85f * blink }, 1.0f);
		TextRenderer::GetInstance()->Print(
			"HackGen",
			"[ AUTO DEMO PLAYBACK // CLICK OR PRESS SPACE FOR MANUAL ]",
			kScreenWidth * 0.5f,
			bannerY + 5.0f,
			11.5f,
			{ 0.45f, 1.0f, 0.85f, blink },
			{ 0.5f, 0.0f });
	}

	// ------------------------------------------------------------
	// ボタン決定フラッシュ＆波紋フィードバック
	// ------------------------------------------------------------
	if (btnClickFlashTimer_ > 0.0f && uploadSprite_) {
		float flashAlpha = btnClickFlashTimer_ / 0.18f;
		DrawRectHelper({ 0.0f, 0.0f }, { kScreenWidth, kScreenHeight }, { 0.85f, 1.0f, 0.95f, flashAlpha * 0.40f }, BlendMode::kAdd);
	}

	// ------------------------------------------------------------
	// VHSテープのリワインド演出
	// ------------------------------------------------------------
	DrawRewindEffectUI();

	// ------------------------------------------------------------
	// データアップロードと帰還システムログブリッジ演出
	// ------------------------------------------------------------
	DrawUploadSequenceUI();
}

void ClearScene::UpdateAutoDemo(float dt) {
	const float prevT = autoDemoTimer_;
	autoDemoTimer_ += dt;
	const float t = autoDemoTimer_;

	auto crossed = [&](float triggerT) {
		return prevT < triggerT && t >= triggerT;
	};

	if (crossed(1.2f)) {
		pseudoOS_.BringWindowToFront(1);
	}
	if (crossed(2.0f)) {
		pseudoOS_.BringWindowToFront(3);
	}
	if (crossed(2.8f)) {
		if (auto* w2 = pseudoOS_.GetWindow(2)) {
			w2->isMinimized = true;
		}
	}
	if (crossed(3.6f)) {
		if (auto* w2 = pseudoOS_.GetWindow(2)) {
			w2->isOpen = true;
			w2->isMinimized = false;
		}
		pseudoOS_.BringWindowToFront(2);
	}
	if (crossed(4.4f)) {
		pseudoOS_.BringWindowToFront(0);
		selectionManager_.SetSelectedIndex(HalcyonClearDefaults::kReturnButtonIndex);
	}
	if (crossed(4.9f)) {
		btnClickFlashTimer_ = 0.18f;
		clickedButtonIdx_ = 1;
		isUploading_ = true;
		isDemoUploadPreview_ = true;
		uploadTimer_ = 0.0f;
		pseudoOS_.PlayWindowCloseAnimation(0.28f);
	}
	if (crossed(6.2f)) {
		isUploading_ = false;
		isDemoUploadPreview_ = false;
		uploadTimer_ = 0.0f;
		pseudoOS_.PlayWindowOpenAnimation(0.35f);
		pseudoOS_.BringWindowToFront(0);
		selectionManager_.SetSelectedIndex(HalcyonClearDefaults::kReplayButtonIndex);
	}
	if (crossed(7.0f)) {
		isAutoDemoActive_ = false;
		isDemoUploadPreview_ = false;
		GameResult::GetInstance().isRetry = true;
		sSceneId_ = SceneId::kStage;
		return;
	}
}

void ClearScene::Finalize() {
	GameSound::GetInstance()->StopTitleBgm();
	if (auto* tcm = TerrainChunkManager::GetInstance(); tcm && tcm->IsLoaded()) {
		if (hasSavedTerrainDrawDistance_) {
			tcm->SetDrawDistance(savedTerrainDrawDistance_);
			hasSavedTerrainDrawDistance_ = false;
		}
		tcm->SetCamera(CameraManager::GetInstance()->GetActiveCamera());
	}
	PostEffect::GetInstance()->ClearActiveEffects();
	UITextRegistry::GetInstance()->Clear();
}
