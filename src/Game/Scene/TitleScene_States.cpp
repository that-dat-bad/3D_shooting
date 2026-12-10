#include "TitleSceneInternal.h"

using namespace TitleSceneInternal;
using namespace dawnEngine;

void TitleScene::ChangeState(std::unique_ptr<ITitleSceneState> nextState) {
	if (!nextState) {
		return;
	}
	if (isUpdatingState_) {
		pendingState_ = std::move(nextState);
		return;
	}
	ApplyStateChange(std::move(nextState));
}

void TitleScene::ApplyStateChange(std::unique_ptr<ITitleSceneState> nextState) {
	if (currentState_) {
		currentState_->OnExit(*this);
	}
	currentState_ = std::move(nextState);
	stateTimer_ = 0.0f;
	if (currentState_) {
		currentState_->OnEnter(*this);
	}
}

void TitleScene::InitializeEntryState() {
	isMissionSelectModalOpen_ = false;
	missionSelectModalAnim_ = 0.0f;
	isStartMenuOpen_ = false;
	TitleEntryReason entryReason = GameResult::GetInstance().titleEntryReason;
	if (entryReason == TitleEntryReason::RebootFromGameOver) {
		// ゲームオーバーからの復帰時、起動コンソール画面に繋がり、再びOSが立ち上がってタイトルメニューに戻る
		currentConsoleDuration_ = 0.85f; // 緊急リブート: 2.5倍速で切迫感のあるタイピング速度
		isRebootLog_ = true;
		previousSortieLog_ = "PREVIOUS SORTIE: KERNEL PANIC // EMERGENCY SYSTEM RECOVERY ACTIVE";
		previousSortieColor_ = { 1.0f, 0.40f, 0.35f, 0.90f };
		ChangeState(std::make_unique<TitleConsoleBootState>());
	} else if (entryReason == TitleEntryReason::ReturnFromClear) {
		// クリアからの復帰時、セッション終了・再認証セキュリティ演出
		isRebootLog_ = false;
		currentConsoleDuration_ = 1.40f;
		previousSortieLog_ = "PREVIOUS SORTIE: MISSION ACCOMPLISHED // FLIGHT LOG ARCHIVED";
		previousSortieColor_ = { 0.48f, 0.84f, 0.50f, 0.90f };
		ChangeState(std::make_unique<TitleReAuthenticationState>());
	} else {
		isRebootLog_ = false;
		currentConsoleDuration_ = 1.40f;
		previousSortieLog_ = "";
		ChangeState(std::make_unique<TitleDroneViewState>());
	}
	// エントリ理由をリセット
	GameResult::GetInstance().titleEntryReason = TitleEntryReason::InitialBoot;

	stateTimer_ = 0.0f;
	cutTimer_ = 0.0f;
	cameraTheta_ = 0.0f;
}

// ============================================================
// TitleDroneViewState
// ============================================================
void TitleDroneViewState::OnEnter(TitleScene& scene) {
	scene.SetCursorVisible(false);
}

void TitleDroneViewState::UpdatePre3D(TitleScene& scene, float dt) {
	scene.cutTimer_ += dt;
	// 一定時間ごとに次のロケーションへカット切替
	if (!scene.lockLocation_ && scene.cutTimer_ > TitleScene::kCutDuration) {
		scene.ChangeLocation((scene.currentLocationIndex_ + 1) % static_cast<int>(scene.locations_.size()));
	}
	scene.UpdateLocationCamera(scene.CurrentLocation(), dt, false);
}

void TitleDroneViewState::Update(TitleScene& scene, float dt) {
	(void)dt;
	scene.SetCursorVisible(false); // ドローン画面中はマウスカーソル非表示

	// スペースキー、Enterキー、またはマウスクリックでOSウィンドウ最小化演出を経てコンソールへ
	Input* input = Input::GetInstance();
	bool clickTriggered = input->TriggerMouse(0) || ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 && !scene.wasLButtonDown_);
	bool enterTriggered = input->TriggerKey(DIK_SPACE) || input->TriggerKey(DIK_RETURN)
		|| ((::GetAsyncKeyState(VK_SPACE) & 0x8000) != 0) || ((::GetAsyncKeyState(VK_RETURN) & 0x8000) != 0);
	scene.wasLButtonDown_ = ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) || input->PushMouse(0);

	if (enterTriggered || clickTriggered) {
		GameSound::GetInstance()->PlayUIClick();
		if (scene.CurrentLocation().id == TitleScene::TitleLocation::CrashedForest) {
			scene.ChangeLocation(0); // 通信途絶現場からメニュー移行時は基地メイン回線に接続復帰
		}
		// ローディング中にバックグラウンドで並行準備できるようプリロードを開始
		AsyncPreloadManager::GetInstance()->StartStagePreloadAsync();
		scene.ChangeState(std::make_unique<TitleWindowCloseState>());
	}

	// ポストエフェクト
	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	TitleScene::LocationData& loc = scene.CurrentLocation();

	// ブルーム
	ActivePostEffect bloom;
	bloom.type = PostEffectType::kBloom;
	bloom.intensity = (loc.id == TitleScene::TitleLocation::Tunnel) ? 2.6f : 2.8f; // ブラー半径
	bloom.dirX = (loc.id == TitleScene::TitleLocation::Tunnel) ? 1.05f : 1.15f;    // ブルーム強度
	bloom.dirY = (loc.id == TitleScene::TitleLocation::Tunnel) ? 0.78f : 0.74f;    // 輝度閾値
	postEffect->AddActiveEffect(bloom);

	// 墜落現場専用：適度で落ち着いた砂嵐モニター演出
	if (loc.id == TitleScene::TitleLocation::CrashedForest) {
		// 控えめなグリッチスパイク
		float glitchSpike = (rand() % 100 < 8) ? (0.08f + static_cast<float>(rand() % 100) / 100.0f * 0.12f) : 0.0f;

		// 1. 落ち着いた砂嵐ノイズ
		ActivePostEffect noise;
		noise.type = PostEffectType::kRandom;
		noise.intensity = 0.22f + glitchSpike;
		postEffect->AddActiveEffect(noise);

		// 2. 繊細なCRT走査線
		ActivePostEffect scanline;
		scanline.type = PostEffectType::kScanLine;
		scanline.intensity = 0.12f + glitchSpike * 0.2f;
		scanline.dirX = 520.0f; // 走査線の細かさ
		scanline.dirY = 6.0f;   // 穏やかなスクロール
		postEffect->AddActiveEffect(scanline);

		// 3. 控えめで上品な色収差
		ActivePostEffect chromatic;
		chromatic.type = PostEffectType::kChromaticAberration;
		chromatic.intensity = 0.012f + glitchSpike * 0.015f;
		postEffect->AddActiveEffect(chromatic);

		// 4. 控えめなレンズ歪み
		ActivePostEffect lens;
		lens.type = PostEffectType::kLensDistortion;
		lens.intensity = 0.010f;
		postEffect->AddActiveEffect(lens);
	} else {
		// 通常ロケーションのカメラ切替演出
		if (scene.transitionTimer_ > 0.0f) {
			float t = scene.transitionTimer_ / TitleScene::kTransitionDuration;
			ActivePostEffect noise;
			noise.type = PostEffectType::kRandom;
			noise.intensity = 0.35f * t;
			postEffect->AddActiveEffect(noise);

			ActivePostEffect glitchScan;
			glitchScan.type = PostEffectType::kScanLine;
			glitchScan.intensity = 0.18f * t;
			postEffect->AddActiveEffect(glitchScan);
		} else {
			// 通常時の繊細な走査線
			ActivePostEffect scanline;
			scanline.type = PostEffectType::kScanLine;
			scanline.intensity = 0.045f;
			postEffect->AddActiveEffect(scanline);
		}

		// 控えめで上品な色収差
		ActivePostEffect chromatic;
		chromatic.type = PostEffectType::kChromaticAberration;
		chromatic.intensity = 0.006f;
		postEffect->AddActiveEffect(chromatic);

		// 控えめなレンズ歪み
		ActivePostEffect lens;
		lens.type = PostEffectType::kLensDistortion;
		lens.intensity = 0.008f;
		postEffect->AddActiveEffect(lens);
	}

	// ロケーション固有の色味
	if (loc.grade.vignette > 0.0f || loc.grade.tintIntensity > 0.0f) {
		ActivePostEffect vignette;
		vignette.type = PostEffectType::kVignette;
		vignette.intensity = loc.grade.vignette;
		vignette.dirX = loc.grade.tintIntensity;
		vignette.colorR = loc.grade.tint.x;
		vignette.colorG = loc.grade.tint.y;
		vignette.colorB = loc.grade.tint.z;
		postEffect->AddActiveEffect(vignette);
	}

	if (scene.pressSpaceBannerBg_) {
		scene.pressSpaceBannerBg_->Update();
	}
	for (auto& sp : scene.pressSpaceBorders_) {
		sp->Update();
	}
	scene.pressSpaceText_.Update();
}

void TitleDroneViewState::DrawUI(TitleScene& scene) {
	scene.DrawOSD();
	// 操作案内テキストの半透明ダーク帯を描画
	if (scene.pressSpaceBannerBg_) {
		scene.pressSpaceBannerBg_->Draw();
	}
	for (auto& sp : scene.pressSpaceBorders_) {
		sp->Draw();
	}
	scene.pressSpaceText_.Draw();
	scene.DrawTransitionGlitch();
}

// ============================================================
// TitleWindowCloseState
// ============================================================
void TitleWindowCloseState::OnEnter(TitleScene& scene) {
	scene.windowCloseTimer_ = 0.0f;
	scene.SetCursorVisible(false);
}

void TitleWindowCloseState::UpdatePre3D(TitleScene& scene, float dt) {
	scene.UpdateLocationCamera(scene.CurrentLocation(), dt, false);
}

void TitleWindowCloseState::Update(TitleScene& scene, float dt) {
	scene.SetCursorVisible(false); // ウィンドウ縮小中もOSカーソル非表示
	scene.windowCloseTimer_ += dt;

	Input* input = Input::GetInstance();
	bool clickTriggered = input->TriggerMouse(0) || ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 && !scene.wasLButtonDown_);
	scene.wasLButtonDown_ = ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) || input->PushMouse(0);
	bool enterTriggered = input->TriggerKey(DIK_SPACE) || input->TriggerKey(DIK_RETURN)
		|| ((::GetAsyncKeyState(VK_SPACE) & 0x8000) != 0) || ((::GetAsyncKeyState(VK_RETURN) & 0x8000) != 0);

	// クリックやSpaceで即時スキップ、または時間経過で即コンソールへ
	if (enterTriggered || clickTriggered || scene.windowCloseTimer_ >= TitleScene::kWindowCloseDuration) {
		scene.ChangeState(std::make_unique<TitleConsoleBootState>());
	}

	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	float normT = std::clamp(scene.windowCloseTimer_ / TitleScene::kWindowCloseDuration, 0.0f, 1.0f);
	ActivePostEffect scanline;
	scanline.type = PostEffectType::kScanLine;
	scanline.intensity = 0.10f + 0.15f * normT;
	postEffect->AddActiveEffect(scanline);
}

void TitleWindowCloseState::DrawUI(TitleScene& scene) {
	scene.DrawWindowClose();
}

// ============================================================
// TitleConsoleBootState
// ============================================================
void TitleConsoleBootState::OnEnter(TitleScene& scene) {
	scene.consoleBootTimer_ = 0.0f;
	scene.consoleExitTimer_ = 0.0f;
	scene.loadingProgress_ = 0.0f;
	scene.isLoadingComplete_ = false;
	scene.completeHoldTimer_ = 0.0f;
	scene.prewarmPhase_ = 0;
	scene.isTitleCamerasPrewarmed_ = false;
	scene.loadingPhaseText_ = "INITIALIZING OPTICAL CAMERAS...";
	scene.SetCursorVisible(false);
}

void TitleConsoleBootState::UpdatePre3D(TitleScene& scene, float dt) {
	scene.UpdateLocationCamera(scene.CurrentLocation(), dt, false);
}

void TitleConsoleBootState::Update(TitleScene& scene, float dt) {
	scene.SetCursorVisible(false); // コマンド・ローディング演出中もマウスカーソル非表示
	scene.consoleBootTimer_ += dt;

	// コマンドタイピング時間経過後にローディングバーを開始
	float loadTime = scene.consoleBootTimer_ - TitleScene::kCommandTypingDuration;
	if (loadTime < 0.0f) {
		scene.loadingProgress_ = 0.0f;
	} else {
		if (!scene.isTitleCamerasPrewarmed_) {
			scene.PrewarmAllTitleCamerasAndLocations(dt);
		}

		// バックグラウンドでのプリロード完了判定
		bool isStageReady = AsyncPreloadManager::GetInstance()->IsStagePreloadReady();

		// フェーズ進行度に基づく最低進捗率
		float phaseProgress = 0.25f * static_cast<float>(scene.prewarmPhase_);
		float timeProgress = loadTime / 0.85f;
		float targetProgress = (std::min)(0.95f, (std::max)(phaseProgress * 0.95f, timeProgress));

		// 全カメラ・ロケーションのウォームアップ完了 & ステージプリロード完了 & 最低バー演出時間経過で 100% へ
		if (scene.isTitleCamerasPrewarmed_ && isStageReady && loadTime >= 0.70f) {
			targetProgress = 1.0f;
		}

		// 滑らかにプログレスを追従
		scene.loadingProgress_ += (targetProgress - scene.loadingProgress_) * (std::min)(1.0f, dt * 8.0f);
		if (targetProgress >= 1.0f && (1.0f - scene.loadingProgress_) < 0.008f) {
			scene.loadingProgress_ = 1.0f;
		}

		// 100% 達成で complete 状態に突入
		if (scene.loadingProgress_ >= 1.0f && !scene.isLoadingComplete_) {
			scene.isLoadingComplete_ = true;
			scene.completeHoldTimer_ = 0.0f;
		}

		if (scene.isLoadingComplete_) {
			scene.completeHoldTimer_ += dt;

			Input* input = Input::GetInstance();
			bool skipKey = input->TriggerKey(DIK_SPACE) || input->TriggerKey(DIK_RETURN)
				|| ((::GetAsyncKeyState(VK_SPACE) & 0x8000) != 0) || ((::GetAsyncKeyState(VK_RETURN) & 0x8000) != 0);
			bool skipClick = input->TriggerMouse(0) || ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 && !scene.wasLButtonDown_);
			scene.wasLButtonDown_ = ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) || input->PushMouse(0);

			if (skipKey || skipClick) {
				if (scene.completeHoldTimer_ < TitleScene::kCompleteHoldDuration) {
					scene.completeHoldTimer_ = TitleScene::kCompleteHoldDuration;
				} else if (scene.consoleExitTimer_ < TitleScene::kConsoleExitDuration) {
					scene.consoleExitTimer_ = TitleScene::kConsoleExitDuration;
				}
			}

			// complete 表示が少しキープされたらメニューへスムーズに遷移
			if (scene.completeHoldTimer_ >= TitleScene::kCompleteHoldDuration) {
				scene.consoleExitTimer_ += dt;
				if (scene.consoleExitTimer_ >= TitleScene::kConsoleExitDuration) {
					scene.consoleExitTimer_ = 0.0f;
					scene.ChangeState(std::make_unique<TitleMenuState>());
				}
			}
		}
	}

	if (scene.consoleBgSprite_) {
		scene.consoleBgSprite_->Update();
	}

	// 背景を完全な黒にして格納庫の透けを完全排除
	scene.backgroundPanel_.SetBackgroundColor({ 0.0f, 0.0f, 0.0f, 1.0f });
	scene.backgroundPanel_.Update();

	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	// 切り替えフェードアウト時の短いCRT走査線グリッチ演出
	if (scene.consoleExitTimer_ > 0.0f) {
		float exitRatio = scene.consoleExitTimer_ / TitleScene::kConsoleExitDuration;
		ActivePostEffect scanline;
		scanline.type = PostEffectType::kScanLine;
		scanline.intensity = 0.28f * (1.0f - exitRatio * 0.4f);
		postEffect->AddActiveEffect(scanline);

		ActivePostEffect noise;
		noise.type = PostEffectType::kRandom;
		noise.intensity = 0.16f * (1.0f - exitRatio * 0.4f);
		postEffect->AddActiveEffect(noise);
	}
}

void TitleConsoleBootState::DrawUI(TitleScene& scene) {
	scene.DrawConsoleBoot();
}

// ============================================================
// TitleReAuthenticationState
// ============================================================
void TitleReAuthenticationState::OnEnter(TitleScene& scene) {
	scene.reauthTimer_ = 0.0f;
	scene.SetCursorVisible(false);
}

void TitleReAuthenticationState::Update(TitleScene& scene, float dt) {
	// セッション終了・再認証セキュリティ演出の更新
	scene.SetCursorVisible(false);
	scene.reauthTimer_ += dt;

	Input* input = Input::GetInstance();
	bool clickTriggered = input->TriggerMouse(0) || ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 && !scene.wasLButtonDown_);
	scene.wasLButtonDown_ = ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) || input->PushMouse(0);
	bool skipTriggered = (input->TriggerKey(DIK_SPACE) || input->TriggerKey(DIK_RETURN) || clickTriggered);

	if (skipTriggered || scene.reauthTimer_ >= TitleScene::kReauthDuration) {
		scene.ChangeState(std::make_unique<TitleMenuState>());
	}

	if (scene.consoleBgSprite_) {
		scene.consoleBgSprite_->Update();
	}
	scene.backgroundPanel_.SetBackgroundColor({ 0.0f, 0.0f, 0.0f, 1.0f });
	scene.backgroundPanel_.Update();
}

void TitleReAuthenticationState::DrawUI(TitleScene& scene) {
	scene.DrawReAuthentication();
}

// ============================================================
// TitleMenuState
// ============================================================
void TitleMenuState::OnEnter(TitleScene& scene) {
	scene.menuEnterTimer_ = TitleScene::kMenuEnterDuration;
	scene.SetCursorVisible(true);
	if (scene.CurrentLocation().id == TitleScene::TitleLocation::CrashedForest) {
		scene.ChangeLocation(0);
	}
	// メインカメラを TitleCamera に確実に同期
	CameraManager::GetInstance()->SetActiveCamera("TitleCamera");
	scene.UpdateLocationCamera(scene.CurrentLocation(), 0.0f, true);
}

void TitleMenuState::UpdatePre3D(TitleScene& scene, float dt) {
	scene.UpdateLocationCamera(scene.CurrentLocation(), dt, true);
}

void TitleMenuState::Update(TitleScene& scene, float dt) {
	scene.SetCursorVisible(false); // OS標準白カーソルを非表示にし、サイバーグリーンの専用タクティカルポインターを表示
	if (scene.menuEnterTimer_ > 0.0f) {
		scene.menuEnterTimer_ -= dt;
	}

	Input* input = Input::GetInstance();
	Vector2 mouseScaled = input->GetVirtualMousePosition(kScreenWidth, kScreenHeight);
	float mx = mouseScaled.x;
	float my = mouseScaled.y;
	scene.customCursorPos_ = { mx, my };

	// マウスボタン押下判定
	bool isLButtonDown = input->PushMouse(0) || ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
	bool isLButtonTrigger = input->TriggerMouse(0) || (isLButtonDown && !scene.wasLButtonDown_);
	scene.wasLButtonDown_ = isLButtonDown;

	if (scene.lockedAlertTimer_ > 0.0f) {
		scene.lockedAlertTimer_ -= dt;
	}

	if (scene.isMissionSelectModalOpen_) {
		// メインターミナル内ミッション選択の更新
		scene.UpdateMissionSelectModal(dt, { mx, my }, isLButtonDown, isLButtonTrigger);
	} else {
		// フルOSデスクトップ環境の更新
		scene.UpdateOSDesktop(dt, { mx, my }, isLButtonDown, isLButtonTrigger);

		// メインターミナルがフォーカスされており、非最小化・表示中かつ非ドラッグ時のみメニュー操作を更新
		bool isTermActive = (scene.activeWindowId_ == 0 && scene.osWindows_.size() > 0 && scene.osWindows_[0].isOpen && !scene.osWindows_[0].isMinimized);
		if (isTermActive && !scene.osWindows_[0].isDragging && scene.osWindows_[0].animScale >= 0.85f) {
			scene.selectionManager_.Update();

			// マウスクリックでのダイレクトボタン判定
			if (isLButtonTrigger) {
				const float btnX = scene.osWindows_[0].pos.x + 65.0f;
				const float btnW = 390.0f;
				const float btnH = 46.0f;
				const float btnStartY = scene.osWindows_[0].pos.y + 196.0f;
				const float btnSpacing = 56.0f;
				if (mx >= btnX && mx <= btnX + btnW) {
					if (my >= btnStartY && my <= btnStartY + btnH) {
						scene.startButton_.Click();
					} else if (my >= btnStartY + btnSpacing && my <= btnStartY + btnSpacing + btnH) {
						scene.editorButton_.Click();
					} else if (my >= btnStartY + btnSpacing * 2.0f && my <= btnStartY + btnSpacing * 2.0f + btnH) {
						scene.settingsButton_.Click();
					} else if (my >= btnStartY + btnSpacing * 3.0f && my <= btnStartY + btnSpacing * 3.0f + btnH) {
						scene.exitButton_.Click();
					}
				}
			}
		}
	}

	// メニュー選択連動サブウィンドウの切替検知
	int curSelIdx = scene.selectionManager_.GetSelectedIndex();
	if (curSelIdx != scene.lastMenuSelIdx_) {
		scene.lastMenuSelIdx_ = curSelIdx;
		scene.subWindowSwitchTimer_ = TitleScene::kSubWindowSwitchDuration;
	}
	if (scene.subWindowSwitchTimer_ > 0.0f) {
		scene.subWindowSwitchTimer_ -= dt;
		if (scene.subWindowSwitchTimer_ < 0.0f) {
			scene.subWindowSwitchTimer_ = 0.0f;
		}
	}

	if (scene.isEngineTesting_) {
		scene.engineTestTimer_ -= dt;
		if (scene.engineTestTimer_ <= 0.0f) {
			scene.isEngineTesting_ = false;
			scene.engineTestTimer_ = 0.0f;
		}
	}

	scene.UpdateMenuConsoleVisuals();

	// 現在のロケーションをゆっくりOrbitする
	scene.UpdateLocationCamera(scene.CurrentLocation(), dt, true);

	// 背景オーバーレイ
	float bgAlpha = (std::min)(scene.stateTimer_ * 2.5f, 0.85f);
	scene.backgroundPanel_.SetBackgroundColor({ 0.0f, 0.0f, 0.0f, bgAlpha });
	scene.backgroundPanel_.Update();

	// メニュー用ポストエフェクト
	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	// 背景の被写界深度- 手前UI視認性向上のため滑らかな被写界深度ブラーを適用
	ActivePostEffect bgBlur;
	bgBlur.type = PostEffectType::kKawaseBlur;
	bgBlur.intensity = 2.8f;
	bgBlur.kernelSize = 2;
	postEffect->AddActiveEffect(bgBlur);

	// 高輝度部を光らせるブルーム
	ActivePostEffect bloom;
	bloom.type = PostEffectType::kBloom;
	bloom.intensity = 2.0f;
	bloom.dirX = 1.1f;
	bloom.dirY = 0.72f;
	postEffect->AddActiveEffect(bloom);

	// 繊細な走査線
	ActivePostEffect scanline;
	scanline.type = PostEffectType::kScanLine;
	scanline.intensity = 0.030f;
	postEffect->AddActiveEffect(scanline);

	// ビネット
	ActivePostEffect vignette;
	vignette.type = PostEffectType::kVignette;
	vignette.intensity = 0.65f;
	postEffect->AddActiveEffect(vignette);

	// スタートメニュー操作時の暗転・ノイズクッション演出
	if (scene.startMenuTransitionTimer_ > 0.0f) {
		float smRatio = scene.startMenuTransitionTimer_ / TitleScene::kStartMenuTransitionDuration;
		ActivePostEffect smNoise;
		smNoise.type = PostEffectType::kRandom;
		smNoise.intensity = 0.22f * smRatio;
		postEffect->AddActiveEffect(smNoise);

		ActivePostEffect smScan;
		smScan.type = PostEffectType::kScanLine;
		smScan.intensity = 0.18f * smRatio;
		postEffect->AddActiveEffect(smScan);
	}

	scene.menuCardPanel_.Update();
	scene.menuHeaderPanel_.Update();
	if (scene.titleLogoSprite_) {
		scene.titleLogoSprite_->Update();
	}
	scene.titleText_.Update();
	scene.subtitleText_.Update();
}

void TitleMenuState::DrawUI(TitleScene& scene) {
	// 背景オーバーレイ
	scene.backgroundPanel_.Draw();

	// メニュー移行トランジション
	if (scene.menuEnterTimer_ > 0.0f) {
		scene.DrawTransitionGlitch();
	}

	// フルOSデスクトップ環境
	scene.DrawOSDesktop();
}

// ============================================================
// TitleSortieSequenceState
// ============================================================
void TitleSortieSequenceState::OnEnter(TitleScene& scene) {
	scene.sortieTimer_ = 0.0f;
	scene.SetCursorVisible(false); // 出撃開始と同時にOSカーソルを消去
}

void TitleSortieSequenceState::Update(TitleScene& scene, float dt) {
	scene.SetCursorVisible(false); // OSカーソル非表示を徹底
	scene.sortieTimer_ += dt;
	if (scene.sortieTimer_ >= TitleScene::kSortieDuration) {
		scene.sSceneId_ = SceneId::kStage; // 出撃演出完了後にステージへシームレス移行
	}

	// 出撃シーケンス中もマウスカーソルの自由な移動を維持
	Input* input = Input::GetInstance();
	if (input) {
		Vector2 mouseScaled = input->GetVirtualMousePosition(kScreenWidth, kScreenHeight);
		scene.customCursorPos_ = mouseScaled;
		if (scene.cursorRippleTimer_ > 0.0f) {
			scene.cursorRippleTimer_ -= dt;
		}
		if (input->TriggerMouse(0)) {
			scene.cursorRippleTimer_ = 0.30f;
			scene.cursorRipplePos_ = mouseScaled;
		}
	}

	// 背景カメラをゆっくり進める
	scene.UpdateLocationCamera(scene.CurrentLocation(), dt, true);

	// 出撃シーケンスのポストエフェクト
	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->ClearActiveEffects();

	float normT = std::clamp(scene.sortieTimer_ / TitleScene::kSortieDuration, 0.0f, 1.0f);

	if (scene.sortieTimer_ < 0.35f) {
		// クリック直後の一瞬の強烈な波紋グリッチ
		float shock = 1.0f - (scene.sortieTimer_ / 0.35f);
		ActivePostEffect noise;
		noise.type = PostEffectType::kRandom;
		noise.intensity = 0.38f * shock;
		postEffect->AddActiveEffect(noise);

		ActivePostEffect ab;
		ab.type = PostEffectType::kChromaticAberration;
		ab.intensity = 0.025f * shock;
		postEffect->AddActiveEffect(ab);

		ActivePostEffect scanline;
		scanline.type = PostEffectType::kScanLine;
		scanline.intensity = 0.18f * shock;
		postEffect->AddActiveEffect(scanline);
	} else {
		// 黒フェードアウト進行に伴う減光処理
		float fadeProgress = 0.0f;
		if (scene.sortieTimer_ > 1.65f) {
			fadeProgress = std::clamp((scene.sortieTimer_ - 1.65f) / (TitleScene::kSortieDuration - 1.65f), 0.0f, 1.0f);
		}
		float fadeMult = 1.0f - fadeProgress * 0.75f;

		ActivePostEffect bloom;
		bloom.type = PostEffectType::kBloom;
		bloom.intensity = (1.8f + 1.8f * normT) * fadeMult;
		bloom.dirX = 1.3f;
		bloom.dirY = 0.70f;
		postEffect->AddActiveEffect(bloom);

		ActivePostEffect ab;
		ab.type = PostEffectType::kChromaticAberration;
		ab.intensity = (0.008f + 0.018f * normT) * fadeMult;
		postEffect->AddActiveEffect(ab);

		ActivePostEffect scanline;
		scanline.type = PostEffectType::kScanLine;
		scanline.intensity = 0.04f * fadeMult;
		postEffect->AddActiveEffect(scanline);
	}
}

void TitleSortieSequenceState::DrawUI(TitleScene& scene) {
	scene.DrawSortieSequence();
}

void TitleScene::StartSortieSequence() {
	GameSound::GetInstance()->StopTitleBgm();
	GameSound::GetInstance()->PlayBootActivate();
	isMissionSelectModalOpen_ = false;
	missionSelectModalAnim_ = 0.0f;
	isStartMenuOpen_ = false;
	isEngineTesting_ = true;
	engineTestTimer_ = kSortieDuration;
	ChangeState(std::make_unique<TitleSortieSequenceState>());
	std::string currentPath = MissionManager::GetInstance().GetCurrentFilePath();
	if (currentPath.empty()) {
		currentPath = "Resources/missions/mission00.json";
	}
	AsyncPreloadManager::GetInstance()->StartStagePreloadAsync(currentPath);
}
