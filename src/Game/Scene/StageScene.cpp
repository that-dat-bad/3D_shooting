#include "StageSceneInternal.h"
#include "../Graphics/AeroVaporMeshRenderer.h"

using namespace MyMath;
using namespace StageSceneInternal;
using namespace dawnEngine;

void StageScene::Initialize() {
#ifdef _DEBUG
	auto tStart = std::chrono::high_resolution_clock::now();
	double assetsMs = 0.0;
	bool ranAssets = false;
#endif
	sSceneId_ = SceneId::kStage;

	if (!isAssetsInitialized_) {
#ifdef _DEBUG
		auto aStart = std::chrono::high_resolution_clock::now();
#endif
		InitializeAssets();
		isAssetsInitialized_ = true;
#ifdef _DEBUG
		auto aEnd = std::chrono::high_resolution_clock::now();
		assetsMs = std::chrono::duration<double, std::milli>(aEnd - aStart).count();
		ranAssets = true;
#endif
	}

#ifdef _DEBUG
	auto rStart = std::chrono::high_resolution_clock::now();
#endif
	ResetGameplayState();
#ifdef _DEBUG
	auto rEnd = std::chrono::high_resolution_clock::now();
	double resetMs = std::chrono::duration<double, std::milli>(rEnd - rStart).count();

	auto tEnd = std::chrono::high_resolution_clock::now();
	double totalMs = std::chrono::duration<double, std::milli>(tEnd - tStart).count();

	char buf[256];
	snprintf(buf, sizeof(buf), 
		"  [StageScene::Initialize] Total: %.2f ms (Assets: %.2f ms [%s], ResetGameplayState: %.2f ms)\n",
		totalMs, assetsMs, ranAssets ? "FRESH LOAD" : "PREWARMED", resetMs);
	OutputDebugStringA(buf);

	FILE* fp = nullptr;
	if (fopen_s(&fp, "scene_transition.log", "a") == 0 && fp) {
		fputs(buf, fp);
		fclose(fp);
	}
#endif
}

void StageScene::PrewarmAssets() {
	if (!isAssetsInitialized_) {
#ifdef _DEBUG
		auto aStart = std::chrono::high_resolution_clock::now();
#endif
		InitializeAssets();
		isAssetsInitialized_ = true;
#ifdef _DEBUG
		auto aEnd = std::chrono::high_resolution_clock::now();
		double assetsMs = std::chrono::duration<double, std::milli>(aEnd - aStart).count();

		char buf[256];
		snprintf(buf, sizeof(buf), "  [StageScene::PrewarmAssets] GPU & Assets prewarmed in %.2f ms\n", assetsMs);
		OutputDebugStringA(buf);

		FILE* fp = nullptr;
		if (fopen_s(&fp, "scene_transition.log", "a") == 0 && fp) {
			fputs(buf, fp);
			fclose(fp);
		}
#endif
	}
}

void StageScene::InitializeAssets() {
	// ============================
	// 機体設定のロード
	// ============================
	std::string aircraftCfgPath = AircraftConfig::GetActiveConfigPath();
	if (aircraftCfgPath.empty()) {
		aircraftCfgPath = "Resources/aircraft/mig21.cfg";
	}
	if (!AsyncPreloadManager::GetInstance()->ApplyPreloadedAircraftConfig(aircraftConfig_) ||
		aircraftConfig_.GetCurrentFilePath() != aircraftCfgPath) {
		auto t0 = std::chrono::high_resolution_clock::now();
		aircraftConfig_.LoadFromCfg(aircraftCfgPath);
		auto t1 = std::chrono::high_resolution_clock::now();
		double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
		char buf[256];
		sprintf_s(buf, "[Benchmark:StageScene] AircraftConfig SYNCHRONOUS LOAD -> Blocking time: %.2f ms", ms);
		Benchmark::Log(buf);
	}
	const auto& generalConfig = aircraftConfig_.GetGeneral();
	loadedVisualModelPath_ = generalConfig.modelPath;
	appliedAircraftConfigRevision_ = AircraftConfig::GetConfigRevision();

	// ============================
	// 描画オブジェクト・モデル・テクスチャの初期化
	// ============================
	TextureManager::GetInstance()->LoadTexture("assets/textures/uvChecker.png");
	TextureManager::GetInstance()->LoadTexture("assets/textures/circle2.png");
	TextureManager::GetInstance()->LoadTexture("assets/textures/white1x1.png");
	TextureManager::GetInstance()->LoadTexture("assets/textures/circle.png");
	groundTextureIndex_ = TextureManager::GetInstance()->GetTextureIndexByFilePath("assets/textures/white1x1.png");

	// 機体モデル
	ModelManager::GetInstance()->LoadModel(generalConfig.modelPath);
	aircraftObject_ = std::make_unique<Object3d>();
	aircraftObject_->Initialize(Object3dCommon::GetInstance());
	aircraftObject_->SetCamera(CameraManager::GetInstance()->GetActiveCamera());
	aircraftObject_->SetModel(generalConfig.modelPath);
	if (aircraftObject_->GetModel()) {
		aircraftObject_->GetModel()->SetEnvironmentCoefficient(generalConfig.environmentCoefficient);
		aircraftObject_->GetModel()->SetSpecularIntensity(generalConfig.specularIntensity);
		aircraftObject_->GetModel()->SetShininess(generalConfig.shininess);
	}

	// 部位破壊対応マルチパーツビジュアルモデル初期化
	aircraftVisualModel_.Initialize(Object3dCommon::GetInstance(), CameraManager::GetInstance()->GetActiveCamera());
	DebrisManager::GetInstance()->Initialize(Object3dCommon::GetInstance(), CameraManager::GetInstance()->GetActiveCamera());

	// 1つのモデルファイルからノード名に基づいて自動セットアップ
	aircraftVisualModel_.SetupFromSingleModel(generalConfig.modelPath);
	aircraftVisualModel_.SetMaterialProperties(48.0f, 1.15f, 0.45f);
	aircraftVisualModel_.SetupCanopyMaterial();

	if (!aircraftVisualModel_.IsPartVisible(DamagePart::Fuse)) {
		std::vector<DamagePart> parts = {
			DamagePart::Fuse, DamagePart::Engine1, DamagePart::Wing_L, DamagePart::Wing_R,
			DamagePart::Wing1_L, DamagePart::Wing1_R, DamagePart::Wing2_L, DamagePart::Wing2_R,
			DamagePart::Tail, DamagePart::Rudder, DamagePart::Elevator0, DamagePart::Elevator1
		};
		for (auto p : parts) {
			aircraftVisualModel_.SetModelForPart(p, "Resources/models/m21.gltf");
		}
	}

	// 自機アフターバーナーの初期化
	afterburner_ = std::make_unique<Afterburner>();
	afterburner_->Initialize();
	afterburner_->SetTwinEngine(false);
	afterburner_->SetSingleNozzleOffset({ 0.0f, 0.011f, 7.60f });
	afterburner_->SetFlameRadius(0.38f);
	afterburner_->SetFlameLength(6.2f);
	afterburner_->SetShockDiamondCount(5);
	afterburner_->SetFlameColor({ 0.28f, 0.65f, 1.0f });
	afterburner_->SetCoreColor({ 0.88f, 0.95f, 1.0f });
	afterburner_->SetIntensity(0.0f);
	{
		const std::string& abPath = generalConfig.afterburnerConfigPath.empty()
			? std::string("assets/configs/afterburner_m21.json")
			: generalConfig.afterburnerConfigPath;
		afterburner_->LoadConfig(abPath);
	}

	// スカイボックス
	TextureManager::GetInstance()->LoadTexture("assets/textures/qwantani_dusk_2_puresky_2k.dds");
	skybox_ = std::make_unique<Skybox>();
	skybox_->Initialize(SkyboxCommon::GetInstance());
	skybox_->SetCamera(CameraManager::GetInstance()->GetActiveCamera());
	uint32_t skyboxTexIndex = TextureManager::GetInstance()->GetTextureIndexByFilePath("assets/textures/qwantani_dusk_2_puresky_2k.dds");
	skybox_->SetTextureIndex(skyboxTexIndex);
	skybox_->SetColor({ 0.42f, 0.42f, 0.45f, 1.0f }); // FP16 HDRキューブマップ(最大輝度~9.8)の白飛び・過剰ブルームを抑制
	Object3dCommon::GetInstance()->SetDefaultEnvTextureIndex(skyboxTexIndex);

	// ライティング設定
	environmentManager_.Initialize();
	Object3dCommon::GetInstance()->SetLightType(1 | 2);
	Object3dCommon::GetInstance()->SetShadingModel(1);
	Object3dCommon::GetInstance()->SetSpecularModel(2);

	// 戦闘HUD・出撃イントロ・演出スプライト初期化
	SpriteCommon* spriteCommon = SpriteCommon::GetInstance();
	combatBootSequence_.Initialize(spriteCommon);
	hud_.Initialize(spriteCommon);
	radioCommunicator_.Initialize(spriteCommon);
	infoUI_.Initialize(spriteCommon);

	seqOverlaySprite_ = std::make_unique<Sprite>();
	seqOverlaySprite_->Initialize(spriteCommon, "assets/textures/white1x1.png");
	seqNoiseSprite_ = std::make_unique<Sprite>();
	seqNoiseSprite_->Initialize(spriteCommon, "assets/textures/white1x1.png");

	// ポーズメニュー用スプライトプールの初期化
	pauseSpritePool_.clear();
	for (int i = 0; i < 512; ++i) {
		auto sp = std::make_unique<Sprite>();
		sp->Initialize(spriteCommon, "assets/textures/white1x1.png");
		pauseSpritePool_.push_back(std::move(sp));
	}
	pauseSpritePoolIndex_ = 0;

	// パーティクルグループの登録
	ParticleManager::GetInstance()->CreateParticleGroup("HitSpark", "assets/textures/white1x1.png");
	ParticleManager::GetInstance()->CreateParticleGroup("Vortex", "assets/textures/circle2.png");
	ParticleManager::GetInstance()->CreateParticleGroup("Casing", "assets/textures/white1x1.png");
	ParticleManager::GetInstance()->CreateParticleGroup("ExplosionSpark", "assets/textures/circle.png");
	ParticleManager::GetInstance()->SetBlendMode("ExplosionSpark", BlendMode::kAdd);
	ParticleManager::GetInstance()->CreateParticleGroup("ExplosionFire", "assets/textures/flame_particle.png");
	ParticleManager::GetInstance()->SetBlendMode("ExplosionFire", BlendMode::kAdd);
	ParticleManager::GetInstance()->CreateParticleGroup("ExplosionSmoke", "assets/textures/smoke_particle.png");
	ParticleManager::GetInstance()->SetBlendMode("ExplosionSmoke", BlendMode::kNormal);

	GPUParticleManager::GetInstance()->SetTexture(TextureManager::GetInstance()->GetTextureIndexByFilePath("assets/textures/circle.png"));

	// 地形チャンクマネージャー初期化
	terrainChunkManager_ = TerrainChunkManager::GetInstance();
	terrainChunkManager_->Initialize(Object3dCommon::GetInstance(), CameraManager::GetInstance()->GetActiveCamera(), "Resources/terrains/demo2/chunks.terrain");
	airfieldManager_.Initialize(Object3dCommon::GetInstance(), CameraManager::GetInstance()->GetActiveCamera());

	// 初回のみテクスチャアップロードを確定
	DirectXCommon::GetInstance()->FlushTextureUploads();
}

void StageScene::ResetGameplayState() {
	// マウスポインターを非表示
	HWND hwnd = Input::GetInstance() ? Input::GetInstance()->GetHwnd() : nullptr;
	if (hwnd && ::GetForegroundWindow() == hwnd) {
		while (::ShowCursor(FALSE) >= 0) {}
		::SetCursor(nullptr);
	}

	// 機体設定の最新反映
	const std::string activeCfgPath = AircraftConfig::GetActiveConfigPath();
	const uint64_t latestRevision = AircraftConfig::GetConfigRevision();
	const bool configNeedsReload = (latestRevision != appliedAircraftConfigRevision_) ||
		(!activeCfgPath.empty() && activeCfgPath != aircraftConfig_.GetCurrentFilePath());

	if (configNeedsReload) {
		const std::string loadCfgPath = activeCfgPath.empty() ? std::string("Resources/aircraft/mig21.cfg") : activeCfgPath;
		aircraftConfig_.LoadFromCfg(loadCfgPath);
		appliedAircraftConfigRevision_ = latestRevision;

		const auto& general = aircraftConfig_.GetGeneral();
		if (!general.modelPath.empty() && general.modelPath != loadedVisualModelPath_) {
			aircraftVisualModel_.Clear();
			ModelManager::GetInstance()->LoadModel(general.modelPath);
			aircraftVisualModel_.SetupFromSingleModel(general.modelPath);
			if (!aircraftVisualModel_.IsPartVisible(DamagePart::Fuse)) {
				aircraftVisualModel_.SetModelForPart(DamagePart::Fuse, general.modelPath);
			}
			loadedVisualModelPath_ = general.modelPath;
		}
		aircraftVisualModel_.SetMaterialProperties(
			general.shininess,
			general.specularIntensity,
			general.environmentCoefficient);
		aircraftVisualModel_.SetupCanopyMaterial();

		if (afterburner_ && !general.afterburnerConfigPath.empty()) {
			afterburner_->LoadConfig(general.afterburnerConfigPath);
		}
	} else {
		std::string aircraftCfgPath = aircraftConfig_.GetCurrentFilePath();
		if (aircraftCfgPath.empty()) {
			aircraftCfgPath = "Resources/aircraft/mig21.cfg";
		}
		if (!AsyncPreloadManager::GetInstance()->ApplyPreloadedAircraftConfig(aircraftConfig_)) {
			aircraftConfig_.LoadFromCfg(aircraftCfgPath);
		}
	}

	const auto& airframeData = aircraftConfig_.GetAirframe();
	const auto& engineData = aircraftConfig_.GetEngine();
	const auto& gunpodData = aircraftConfig_.GetGunpod();

	flightModel_.Initialize(airframeData, engineData);
	if (Model* playerModel = ModelManager::GetInstance()->FindModel(loadedVisualModelPath_)) {
		flightModel_.BuildMeshCollider(playerModel, aircraftVisualModel_.GetBaseRotation());
		AeroVaporMeshRenderer::GetInstance()->RebuildWingMeshFromModel(playerModel, aircraftVisualModel_.GetBaseRotation());
	}
	flightModel_.SetPosition({ 0.0f, 100.0f, 0.0f });

	float initialSpeed = 250.0f / 3.6f;
	flightModel_.SetVelocity(Multiply(initialSpeed, flightModel_.GetForwardDirection()));

	// 自機パーツをすべて可視状態に復元
	aircraftVisualModel_.ResetAllPartsVisible();

	// Blender MCP リアルタイム同期の初期化＆自動開始
	TerrainSyncManager::GetInstance()->Initialize("localhost", 8765);
	TerrainSyncManager::GetInstance()->StartSync();

	// カメラ初期位置
	Vector3 initPos = flightModel_.GetPosition();
	Vector3 initForward = flightModel_.GetForwardDirection();
	playerCamera_.Initialize(initPos, initForward);
	CameraManager::GetInstance()->Update();

	// プレイヤー初期化: 入力・マウスエイム・武装・カウンターメジャー
	Input::GetInstance()->UnlockCursor();
	bulletManager_.Initialize(512);
	player_.Initialize(&flightModel_, gunpodData, 60);
	player_.ResetForSortie(0.6f, initForward);

	missileManager_.Initialize(16);
	missileManager_.Clear();
	missileManager_.ResetSeeker();

	// ミッションデータのロード
	auto& missionManager = MissionManager::GetInstance();
	std::string loadPath = missionManager.GetCurrentFilePath();
	if (loadPath.empty()) {
		loadPath = "Resources/missions/mission_clear_demo.json";
	}
	if (!AsyncPreloadManager::GetInstance()->ApplyPreloadedMission(missionManager, loadPath)) {
		auto t0 = std::chrono::high_resolution_clock::now();
		missionManager.Load(loadPath);
		auto t1 = std::chrono::high_resolution_clock::now();
		double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
		char buf[256];
		sprintf_s(buf, "[Benchmark:StageScene] MissionData SYNCHRONOUS LOAD -> Blocking time: %.2f ms", ms);
		Benchmark::Log(buf);
	}

	const auto& mission = missionManager.GetCurrentMission();
	isFreeFlightMode_ =
		(loadPath.find("free_flight") != std::string::npos) ||
		(mission.name == "Free Flight");
	SyncAirfieldsAndTerrain(mission);

	if (isFreeFlightMode_ && !mission.playerStartOnGround) {
		initialSpeed = 400.0f / 3.6f;
		player_.ApplyThrottleImmediate(0.8f);
	}
	if (!isFreeFlightMode_ && loadPath.find("mission_clear_demo") == std::string::npos) {
		MissionSyncManager::GetInstance()->Initialize();
		MissionSyncManager::GetInstance()->SetActiveMissionFilePath(loadPath);
		MissionSyncManager::GetInstance()->StartSync();
	}
	playerMaxHP_ = mission.playerHP;
	playerHP_ = mission.playerHP;
	Vector3 spawnPos = mission.playerPosition;
	bool groundStartActive = false;
	if (isFreeFlightMode_) {
		flightModel_.SetGroundElevation(0.0f);
		flightModel_.SetWaterSurface(false, 0.0f, 0.0f);
		if (mission.playerStartOnGround) {
			groundStartActive = true;
			spawnPos.y = flightModel_.GetAirframe().GetGearHeight();
			flightModel_.ForceGearExtended();
			initialSpeed = 0.0f;
		} else if (spawnPos.y < 120.0f) {
			spawnPos.y = 150.0f;
		}
	} else {
		TerrainChunkManager::SurfaceHit surf{};
		surf.type = TerrainChunkManager::SurfaceType::Land;
		surf.landY = -485.0f;
		if (terrainChunkManager_ && terrainChunkManager_->IsLoaded()) {
			surf = terrainChunkManager_->QuerySurfaceAt(spawnPos.x, spawnPos.z, -485.0f);
		}
		float deckY = 0.0f;
		const bool onDeck = airfieldManager_.QueryDeckHeightAt(spawnPos.x, spawnPos.z, deckY);
		const float effectiveLandY = onDeck ? (std::max)(surf.landY, deckY) : surf.landY;

		if (mission.playerStartOnGround) {
			groundStartActive = true;
			spawnPos.y = effectiveLandY + flightModel_.GetAirframe().GetGearHeight();
			flightModel_.SetGroundElevation(effectiveLandY);
			flightModel_.SetWaterSurface(false, 0.0f, 0.0f);
			flightModel_.ForceGearExtended();
			initialSpeed = 0.0f;
		} else {
			const float surfaceY = (surf.type == TerrainChunkManager::SurfaceType::Water)
				? (std::max)(effectiveLandY, surf.waterY)
				: effectiveLandY;
			if (spawnPos.y < surfaceY + 120.0f) {
				spawnPos.y = surfaceY + 250.0f;
			}
			flightModel_.SetGroundElevation(effectiveLandY);
			flightModel_.SetWaterSurface(
				surf.type == TerrainChunkManager::SurfaceType::Water,
				surf.waterY,
				surf.waterDepth);
		}
	}
	flightModel_.SetPosition(spawnPos);
	{
		const float yawRad = mission.playerYawDeg * StageRadioDefaults::kDegToRad;
		const float halfYaw = yawRad * StageRadioDefaults::kHalfAngleFactor;
		flightModel_.SetOrientation({
			StageRadioDefaults::kZeroTimeLimit,
			std::sin(halfYaw),
			StageRadioDefaults::kZeroTimeLimit,
			std::cos(halfYaw)
		});
		flightModel_.SetVelocity(Multiply(initialSpeed, flightModel_.GetForwardDirection()));
		if (groundStartActive) {
			player_.ResetForSortie(0.0f, flightModel_.GetForwardDirection(), true);
		}
		player_.ResetMouseAimToForward();
	}

	// FlightModel・DebrisManager・PlayerCamera 用 統合地表クエリコールバック登録
	auto querySurfaceSample = [this](float x, float z) -> GroundSurfaceSample {
		GroundSurfaceSample sample{};
		if (isFreeFlightMode_) {
			sample.heightY = 0.0f;
			sample.normal = { 0.0f, 1.0f, 0.0f };
			sample.material = SurfaceMaterial::PavedRunway;
			sample.roughness = 0.04f;
			return sample;
		}
		if (terrainChunkManager_ && terrainChunkManager_->IsLoaded()) {
			sample = terrainChunkManager_->QuerySurfaceSample(x, z, -485.0f);
		} else {
			sample.heightY = -485.0f;
			sample.normal = { 0.0f, 1.0f, 0.0f };
			sample.material = SurfaceMaterial::DirtGrass;
			sample.roughness = 0.35f;
		}
		GroundSurfaceSample deckSample{};
		if (airfieldManager_.QuerySurfaceSample(x, z, deckSample)) {
			if (deckSample.heightY >= sample.heightY - 0.05f) {
				sample.heightY = deckSample.heightY;
				sample.normal = deckSample.normal;
				sample.material = deckSample.material;
				sample.roughness = deckSample.roughness;
			}
		}
		return sample;
	};
	flightModel_.SetGroundQueryCallback(querySurfaceSample);
	if (groundStartActive) {
		flightModel_.Update(1.0f / 60.0f);
		flightModel_.SetVelocity({ 0.0f, 0.0f, 0.0f });
		spawnPos = flightModel_.GetPosition();
	}
	playerCamera_.SetGroundHeightQuery([querySurfaceSample](float x, float z) {
		const GroundSurfaceSample s = querySurfaceSample(x, z);
		return (s.hasWater && s.waterY > s.heightY) ? s.waterY : s.heightY;
	});

	playerCamera_.Initialize(spawnPos, flightModel_.GetForwardDirection());
	GameResult::GetInstance().isHalcyonDaysTutorial = mission.isTutorialDebrief;
	GameResult::GetInstance().isClearAutoDemo = mission.isClearAutoDemo;

	static const std::vector<EnemySpawnData> kEmptyAirEnemies = {};
	static const std::vector<GroundEnemySpawnData> kEmptyGroundEnemies = {};
	enemyManager_.SetWaypointPaths(mission.waypointPaths);
	enemyManager_.SetTerrainChunkManager(isFreeFlightMode_ ? nullptr : terrainChunkManager_);

	enemyManager_.Initialize(
		enableEnemies_ ? mission.enemies : kEmptyAirEnemies,
		airframeData,
		engineData,
		gunpodData,
		&flightModel_,
		&bulletManager_,
		enableEnemies_ ? mission.groundEnemies : kEmptyGroundEnemies
	);

	// エフェクトマネージャー初期化＆残存破片・CPU/GPUパーティクルのリセット
	EffectManager::GetInstance()->Initialize();
	DebrisManager::GetInstance()->Clear();
	if (ParticleManager* pm = ParticleManager::GetInstance()) {
		pm->ClearAllParticles();
	}
	if (GPUParticleManager* gpu = GPUParticleManager::GetInstance(); gpu && gpu->IsInitialized()) {
		gpu->ClearAllParticles();
		gpu->ClearWakeFields();
		gpu->SetDefaultFloorY(0.0f);
	}
	aeroVapor_.Reset();
	afterburnerParticles_.Reset();
	ambientWeather_.Reset(AmbientWeatherSystem::WeatherPreset::IceDust);

	auto querySurfaceFloorY = [this](const Vector3& pos) -> float {
		if (!isFreeFlightMode_) {
			const GroundSurfaceSample s = flightModel_.QueryGroundAt(pos.x, pos.z);
			return (s.hasWater && s.waterY > s.heightY) ? s.waterY : s.heightY;
		}
		return 0.0f;
	};
	DebrisManager::GetInstance()->SetGroundHeightQuery([querySurfaceFloorY](float x, float z) {
		return querySurfaceFloorY({ x, 0.0f, z });
	});

	// 地形標高連動のGPU多段階爆発・着弾跳弾スパークフックを登録
	EffectManager::GetInstance()->SetDestroyEffectHook([querySurfaceFloorY](const Vector3& pos) {
		GpuExplosionEmitter::EmitMultiStage(pos, querySurfaceFloorY(pos), 1.0f, GpuExplosionEmitter::ScalePreset::Tactical);
	});
	EffectManager::GetInstance()->SetHitEffectHook([querySurfaceFloorY](const Vector3& pos) {
		GunCombatEffectEmitter::EmitBulletRicochet(pos, querySurfaceFloorY(pos));
	});

	// ゲーム状態リセット
	if (PointLight* pLight = Object3dCommon::GetInstance()->GetPointLightData()) {
		pLight->intensity = 0.0f;
	}
	isMissionCleared_ = false;
	isMissionFailed_ = false;
	isGameOver_ = false;
	GameResult::GetInstance().gameOverReason = GameOverReason::Destroyed;
	gameOverTimer_ = 0.0f;
	timeScale_ = 1.0f;
	isBailout_ = false;
	gameOverBurnTimer_ = 0.0f;
	gameOverVelocity_ = { 0.0f, 0.0f, 0.0f };
	gameOverTumbleRate_ = { 0.0f, 0.0f, 0.0f };
	player_.ResetMuzzleFlash();
	breakSiteTrails_.clear();
	damageFlashTimer_ = 0.0f;
	damageFlashDuration_ = 0.25f;
	damageFlashStrength_ = 1.0f;
	totalTime_ = 0.0f;
	missionElapsedTime_ = 0.0f;
	isPaused_ = false;
	isPauseAborting_ = false;
	flightModel_.SetInvulnerable(false);
	flightModel_.SetGEffectsEnabled(true);
	flightModel_.ResetGEffects();
	flightModel_.SetAutopilot(false);
	pauseAbortTimer_ = 0.0f;
	pauseMenuIndex_ = 0;
	pauseAnimTimer_ = 0.0f;
	pauseWinPos_ = { (static_cast<float>(WinApp::kClientWidth) - 500.0f) * 0.5f,
	                 (static_cast<float>(WinApp::kClientHeight) - 430.0f) * 0.5f };
	pauseIsDragging_ = false;

	playerBody_.scene_ = this;

	// 制限時間の初期化
	remainingTime_ = mission.timeLimit;
	int initMin = static_cast<int>(remainingTime_) / 60;
	int initSec = static_cast<int>(remainingTime_) % 60;
	char initTimeStr[32];
	snprintf(initTimeStr, sizeof(initTimeStr), "TIME %02d:%02d", initMin, initSec);
	timeText_.Initialize("HackGen", initTimeStr, 32.0f);
	timeText_.SetAnchorPoint({ 0.5f, 0.0f });
	timeText_.SetPosition({ WinApp::kClientWidth * 0.5f, 20.0f });
	timeText_.SetColor({ 1.0f, 1.0f, 1.0f, 1.0f });
	timeText_.SetCondition("Warning", [this]() {
		return MissionManager::GetInstance().GetCurrentMission().timeLimit > StageRadioDefaults::kZeroTimeLimit &&
		       remainingTime_ <= StageRadioDefaults::kTimeWarningThresholdSeconds;
	});
	UITextRegistry::GetInstance()->Register("Stage_Time", &timeText_);

	// 出撃イントロ
	if (mission.isClearAutoDemo) {
		combatBootSequence_.SetQuickMode(false);
		combatBootSequence_.SetAutoAdvanceDelay(1.8f);
		GameResult::GetInstance().isRetry = false;
	} else if (GameResult::GetInstance().isRetry) {
		combatBootSequence_.SetQuickMode(true);
		combatBootSequence_.SetAutoAdvanceDelay(0.0f);
		GameResult::GetInstance().isRetry = false;
	} else {
		combatBootSequence_.SetQuickMode(false);
		combatBootSequence_.SetAutoAdvanceDelay(0.0f);
	}
	combatBootSequence_.Start();
	sortieIntroDuration_ = combatBootSequence_.GetCurrentDuration();
	sortieIntroTimer_ = 0.0f;
	wasInSortieIntro_ = (sortieIntroDuration_ > 0.0f);
	flightModel_.SetInvulnerable(wasInSortieIntro_);
	if (combatBootSequence_.IsWaitingForSpace()) {
		Input::GetInstance()->UnlockCursor();
		const float screenW = static_cast<float>(WinApp::kClientWidth);
		const float screenH = static_cast<float>(WinApp::kClientHeight);
		customCursorPos_ = Input::GetInstance()->GetVirtualMousePosition(screenW, screenH);
		combatBootSequence_.SetCursorPos(customCursorPos_);
		cursorRippleTimer_ = 0.0f;
	} else {
		Input::GetInstance()->LockCursor();
	}

	// HUDリセット
	StageHUDData emptyHudData{};
	emptyHudData.mouseAimEnabled = false;
	emptyHudData.showReticles = false;
	hud_.Update(0.0f, emptyHudData);
	hud_.SetWarningColorMode(false);
	hud_.ResetShutdown();
	hud_.ResetDeploy();
	radioCommunicator_.Clear();
	hasSentSortieRadio_ = false;
	hasSentDamageWarningRadio_ = false;
	lastRadioKillCount_ = StageRadioDefaults::kInitialKillCount;
	clearFadeOutActive_ = false;
	clearFadeOutTimer_ = 0.0f;
	hitMarkerTimer_ = 0.0f;
	hasPrevAimDir_ = false;
	prevAimDir_ = {};
	frameActionTelemetry_ = {};
	controlGuideMode_ = StageHUDControlGuideMode::Full;

	ChangeEndSequenceState(std::make_unique<StageEndNoneState>());
	endSeqTimer_ = 0.0f;

	GameResult::GetInstance().flightTrajectory.clear();
	GameResult::GetInstance().unitTrajectories.clear();
	if (terrainChunkManager_) {
		GameResult::GetInstance().terrainPath = terrainChunkManager_->GetActiveTerrainPath();
	}

	missionManager.BindEnemyManager(&enemyManager_);
	missionManager.ResetRuntimeState();
}

void StageScene::Update() {
	ApplyMissionLiveSyncUpdate();
	// ----------------------------------------------------
	// ポーズメニュー制御
	// ----------------------------------------------------
	Input* input = Input::GetInstance();
	if (isPaused_) {
		GameSound::StageFlightAudioParams audioParams{};
		audioParams.isPaused = true;
		GameSound::GetInstance()->UpdateStageFlightAudio(audioParams, kDeltaTime);
		UpdatePauseMenu();
		return;
	}

	// ブリーフィング中のマウス座標・波紋・アンロック更新
	if (combatBootSequence_.IsWaitingForSpace()) {
		if (input) {
			input->UnlockCursor();
			const float screenW = static_cast<float>(WinApp::kClientWidth);
			const float screenH = static_cast<float>(WinApp::kClientHeight);
			customCursorPos_ = input->GetVirtualMousePosition(screenW, screenH);
			combatBootSequence_.SetCursorPos(customCursorPos_);
			if (cursorRippleTimer_ > 0.0f) {
				cursorRippleTimer_ -= kDeltaTime;
			}
			if (input->TriggerMouse(0)) {
				cursorRippleTimer_ = 0.30f;
				cursorRipplePos_ = customCursorPos_;
			}
		}
	}

	// ゲームプレイ中のみポーズ可能
	if (IsGameplayActive()) {
		if (input && MissionManager::GetInstance().GetCurrentMission().showControlGuide &&
		    input->TriggerKey(DIK_TAB)) {
			switch (controlGuideMode_) {
			case StageHUDControlGuideMode::Full:
				controlGuideMode_ = StageHUDControlGuideMode::Compact;
				break;
			case StageHUDControlGuideMode::Compact:
				controlGuideMode_ = StageHUDControlGuideMode::Hidden;
				break;
			case StageHUDControlGuideMode::Hidden:
			default:
				controlGuideMode_ = StageHUDControlGuideMode::Full;
				break;
			}
		}
		if (input && (input->TriggerKey(DIK_ESCAPE) || input->TriggerKey(DIK_P))) {
			SetPaused(true);
			return;
		}
		// ベイルアウト入力
		if (input && input->TriggerKey(DIK_J)) {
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
	}

	// ミッション制限時間の更新
	if (IsGameplayActive()) {
		missionElapsedTime_ += kDeltaTime;
		const bool hasMissionTimeLimit =
			(MissionManager::GetInstance().GetCurrentMission().timeLimit > StageRadioDefaults::kZeroTimeLimit);
		if (hasMissionTimeLimit) {
			remainingTime_ -= kDeltaTime;
		}
		if (hasMissionTimeLimit && remainingTime_ <= StageRadioDefaults::kZeroTimeLimit) {
			remainingTime_ = 0.0f;
			// 制限時間切れ時は爆発させず作戦離脱シーケンスを開始
			TriggerTimeOver();
		}

		const float displayClockSeconds = hasMissionTimeLimit ? remainingTime_ : missionElapsedTime_;
		constexpr int kSecondsPerMinute = 60;
		int minutes = static_cast<int>(displayClockSeconds) / kSecondsPerMinute;
		int seconds = static_cast<int>(displayClockSeconds) % kSecondsPerMinute;
		char timeStr[32];
		snprintf(timeStr, sizeof(timeStr), "TIME %02d:%02d", minutes, seconds);
		timeText_.SetText(timeStr);
	}
	timeText_.Update();

	// デバッグ用キー (LCtrl+V/B に限定し Bキーのホイールブレーキ誤爆を防ぐ)
	Input* inputDebug = Input::GetInstance();
	if (inputDebug && inputDebug->PushKey(DIK_LCONTROL)) {
		if (inputDebug->TriggerKey(DIK_V)) {
			TriggerGameOver();
		}
		if (inputDebug->TriggerKey(DIK_B)) {
			TriggerGameClear();
		}
	}

	// ゲームオーバー / クリア演出シーケンスの更新
	UpdateEndSequence(kDeltaTime);

	float gameDeltaTime = kDeltaTime * timeScale_;
	totalTime_ += gameDeltaTime;

	currentPlayerCmd_ = {};
	frameActionTelemetry_ = {};

	// 各責務コンポーネント更新
	UpdateFlightControls(gameDeltaTime);
	UpdateCombatFiring(gameDeltaTime);
	UpdateFlightAndEffects(gameDeltaTime);
	UpdateCombatAndMission(gameDeltaTime);
	EffectManager::GetInstance()->Update(gameDeltaTime);
	UpdateCamera(gameDeltaTime);
	UpdateDebugAndStatusUI(gameDeltaTime);
	UpdatePostEffects(gameDeltaTime);

	// 地形チャンクの更新
	if (!isFreeFlightMode_ && terrainChunkManager_) {
		terrainChunkManager_->Update(flightModel_.GetPosition());
	}

	// 飛行・エンジン・シーカー・地上音・警告オーディオ更新
	if (!isGameOver_ && !isMissionCleared_ && GetEndSequence() == StageEndSequence::kNone) {
		const bool engineAlive =
			!flightModel_.GetAirframe().GetDamageModel().IsPartDestroyed(DamagePart::Engine1) &&
			flightModel_.GetAirframe().GetCurrentInternalFuel() > 0.0f;
		GameSound::StageFlightAudioParams audioParams{};
		audioParams.isPaused = isPaused_;
		audioParams.isActiveFlight = (sortieIntroTimer_ >= sortieIntroDuration_) && !combatBootSequence_.IsWaitingForSpace();
		audioParams.engineRunning = engineAlive;
		audioParams.throttle = flightModel_.GetCurrentThrottle();
		audioParams.afterburnerIntensity = flightModel_.GetAfterburnerIntensity();
		audioParams.speedMps = flightModel_.GetSpeed();
		audioParams.isMissileSelected = player_.IsMissileSelected();
		const auto& seeker = missileManager_.GetSeekerStatus();
		audioParams.seekerState = static_cast<int>(seeker.state);
		audioParams.seekerLockProgress = seeker.lockProgress;
		audioParams.isStalling = flightModel_.IsStalling();
		audioParams.isLowHp = (playerMaxHP_ > 0.0f) && (playerHP_ / playerMaxHP_ <= StageRadioDefaults::kCriticalHpRatioThreshold);
		audioParams.isOnGround = flightModel_.IsOnGround();
		audioParams.isBellyOnGround = flightModel_.IsBellyOnGround();
		audioParams.groundRollSpeed = flightModel_.GetFrameRollSpeed();
		audioParams.groundRoughness = flightModel_.GetFrameRollRoughness();
		audioParams.bellyScrapeIntensity = flightModel_.GetFrameScrapeIntensity();
		const float gearPos = flightModel_.GetGearPosition();
		const bool gearWant = flightModel_.IsGearDesired();
		audioParams.isGearMoving = !flightModel_.IsGearDamaged() &&
			((gearWant && gearPos < 0.99f) || (!gearWant && gearPos > 0.01f));
		GameSound::GetInstance()->UpdateStageFlightAudio(audioParams, gameDeltaTime);
	}

	if (clearFadeOutActive_) {
		clearFadeOutTimer_ += gameDeltaTime;
		if (clearFadeOutTimer_ >= 1.65f) {
			if (PostEffect* postEffect = PostEffect::GetInstance()) {
				postEffect->ClearActiveEffects();
			}
			auto& res = GameResult::GetInstance();
			res.missionCleared = true;
			res.isHalcyonDaysTutorial = MissionManager::GetInstance().GetCurrentMission().isTutorialDebrief;
			res.isClearAutoDemo = MissionManager::GetInstance().GetCurrentMission().isClearAutoDemo;
			res.enemiesDestroyed = enemyManager_.GetDestroyedCount();
			res.clearTimeSeconds = missionElapsedTime_;
			res.playerHPRemaining = playerHP_;
			res.playerMaxHP = playerMaxHP_;
			sSceneId_ = SceneId::kClear;
			return;
		}
	}
}

void StageScene::Draw() {
	Camera* cam = CameraManager::GetInstance()->GetActiveCamera();

	// ============================================================
	// 1. 背景パス（無限遠: スカイボックス・太陽）
	// ============================================================
	if (skybox_) {
		SkyboxCommon::GetInstance()->SetupCommonState();
		skybox_->Draw();
	}

	// 太陽の見た目を無限遠に描画
	environmentManager_.Draw(cam);

	// ============================================================
	// 2. 不透明ジオメトリパス（深度バッファ書き込み: 地形・機体・破片・搭載ミサイル・敵）
	// ============================================================
	Object3dCommon::GetInstance()->SetupCommonState();
	Object3dCommon::GetInstance()->SetLightType(1 | 2); // 平行光源＋動的PointLightを有効化

	// 地形・地面描画（アフターバーナー等の加算/半透明エフェクトより先に深度を書き込む）
	if (!isFreeFlightMode_ && terrainChunkManager_ && terrainChunkManager_->IsLoaded()) {
		// 自機の地面投影シャドウ情報を SpotLight 経由で地形シェーダーへ渡す
		SpotLight* shadowLight = Object3dCommon::GetInstance()->GetSpotLightData();
		if (shadowLight) {
			if (!isGameOver_) {
				shadowLight->color = { 1.0f, 4.2f, 7.5f, 1200.0f }; // active, wingspan, length, maxAlt
				shadowLight->position = flightModel_.GetPosition();
				shadowLight->intensity = 0.88f;
				shadowLight->direction = flightModel_.GetForwardDirection();
				Vector3 right = flightModel_.GetRightDirection();
				shadowLight->distance = right.x;
				shadowLight->decay = right.y;
				shadowLight->cosAngle = right.z;
			} else {
				shadowLight->color.x = 0.0f; // 撃墜・爆発後はシャドウ非表示
			}
		}

		terrainChunkManager_->Draw();

		// 地形描画後は SpotLight 定数バッファを安全なデフォルト値へ即時リセット
		if (shadowLight) {
			shadowLight->color = { 0.0f, 0.0f, 0.0f, 0.0f };
			shadowLight->distance = 100.0f;
			shadowLight->decay = 1.0f;
			shadowLight->intensity = 0.0f;
			shadowLight->direction = { 0.0f, -1.0f, 0.0f };
			shadowLight->cosAngle = 0.0f;
			shadowLight->cosFalloffStart = 0.0f;
		}
		Object3dCommon::GetInstance()->SetLightType(1 | 2);
	} else {
		DrawGround();
	}

	if (!isFreeFlightMode_ && airfieldManager_.HasAirfields()) {
		Object3dCommon::GetInstance()->SetupCommonState();
		Object3dCommon::GetInstance()->SetLightType(1 | 2);
		airfieldManager_.Update(cam);
		airfieldManager_.Draw();

		// 滑走路・エプロンデッキ上の自機シャドウ投影
		if (!isGameOver_) {
			const Vector3 acPos = flightModel_.GetPosition();
			float deckY = 0.0f;
			if (airfieldManager_.QueryDeckHeightAt(acPos.x, acPos.z, deckY)) {
				const float altOverDeck = acPos.y - deckY;
				if (altOverDeck > -2.0f && altOverDeck < 600.0f) {
					const float clampedAlt = (std::max)(0.0f, altOverDeck);
					const float altFade = std::clamp(1.0f - clampedAlt / 600.0f, 0.0f, 1.0f);
					const float shadowScale = 14.0f + clampedAlt * 0.02f;
					const uint32_t softShadowTex = TextureManager::GetInstance()->GetTextureIndexByFilePath("assets/textures/circle2.png");
					const Vector3 aircraftRot = PlayerCamera::QuaternionToEuler(flightModel_.GetOrientation());
					PrimitiveModel::GetInstance()->DrawPlane(
						{ shadowScale * 0.65f, 1.0f, shadowScale },
						{ 0.0f, aircraftRot.y, 0.0f },
						{ acPos.x, deckY + 0.03f, acPos.z },
						{ 0.0f, 0.0f, 0.0f, 0.58f * altFade },
						softShadowTex, cam
					);
				}
			}
		}
	}

	Object3dCommon::GetInstance()->SetupCommonState();
	Object3dCommon::GetInstance()->SetLightType(1 | 2);

	// 部位破壊対応ビジュアルモデルの描画
	if (!combatBootSequence_.IsFinished() && !combatBootSequence_.IsQuickMode()) {
		float timer = combatBootSequence_.GetTimer();

		if (timer < 2.00f) {
			// 1. 【作戦ブリーフィングフェーズ】起動開始前は待機
		} else if (timer < 4.50f) {
			// 2. スキャン波形マテリアライズフェーズ
			float scanProg = std::clamp((timer - 2.00f) / 2.50f, 0.0f, 1.0f);

			combatBootSequence_.BeginAircraftScanDraw(aircraftVisualModel_, scanProg);
			aircraftVisualModel_.Draw();
			combatBootSequence_.EndAircraftScanDraw(aircraftVisualModel_);
		} else {
			// 3. 【起動完了・完全実体装甲フェーズ】
			aircraftVisualModel_.Draw();
		}
	} else {
		// 通常戦闘時およびクイックリトライ時
		aircraftVisualModel_.Draw();
	}

	DebrisManager::GetInstance()->Draw();

	// 翼下パイロン搭載ミサイルの描画（不透明メッシュ）
	const MissileLauncher* missileLauncher = player_.GetMissileLauncher();
	if (missileLauncher && !isGameOver_ && (combatBootSequence_.IsFinished() || sortieIntroTimer_ >= 4.50f)) {
		const Vector3 acPos = flightModel_.GetPosition();
		const Vector3 acRight = flightModel_.GetRightDirection();
		const Vector3 acUp = flightModel_.GetUpDirection();
		const Vector3 acFwd = flightModel_.GetForwardDirection();
		const int pylonCount = missileLauncher->GetPylonCount();
		for (int i = 0; i < pylonCount; ++i) {
			if (!missileLauncher->IsPylonLoaded(i)) {
				continue;
			}
			const Vector3 offset = missileLauncher->GetPylonLocalOffset(i);
			if (offset.x < -0.1f && !aircraftVisualModel_.IsPartVisible(DamagePart::Wing_L)) {
				continue;
			}
			if (offset.x > 0.1f && !aircraftVisualModel_.IsPartVisible(DamagePart::Wing_R)) {
				continue;
			}
			const Vector3 pylonWorldPos = Add(
				acPos,
				Add(Add(Multiply(offset.x, acRight), Multiply(offset.y, acUp)), Multiply(offset.z, acFwd))
			);
			missileManager_.DrawMountedMissile(pylonWorldPos, acRight, acUp, acFwd, cam);
		}
	}

	// MiG-21 ドラッグシュート 3D 描画（機体尾部後方に展開）
	if (!isGameOver_ && flightModel_.GetAirframe().GetDragChuteDeployRatio() > 0.02f) {
		const float deployRatio = flightModel_.GetAirframe().GetDragChuteDeployRatio();
		const Vector3 acPos = flightModel_.GetPosition();
		const Vector3 acFwd = flightModel_.GetForwardDirection();
		const Vector3 acUp = flightModel_.GetUpDirection();
		const Vector3 acRight = flightModel_.GetRightDirection();
		const Vector3 acVel = flightModel_.GetVelocity();
		const float speed = Length(acVel);

		// 曳航方向: 低速時はわずかに下垂＋後流ゆらぎ
		Vector3 trailDir = (speed > 2.0f)
			? Multiply(-1.0f / speed, acVel)
			: Multiply(-1.0f, acFwd);
		const float flutterX = std::sin(totalTime_ * 9.5f) * 0.03f;
		const float flutterY = std::cos(totalTime_ * 7.2f) * 0.02f - (1.0f - std::clamp(speed / 40.0f, 0.0f, 1.0f)) * 0.15f;
		trailDir = Normalize(Add(trailDir, Add(Multiply(flutterX, acRight), Multiply(flutterY, acUp))));

		const Vector3 anchorPos = Add(acPos, Multiply(-6.5f, acFwd));
		const float tetherLen = 9.0f * deployRatio;
		const Vector3 chuteCenter = Add(anchorPos, Multiply(tetherLen, trailDir));
		const float canopyRadius = 2.15f * std::clamp(deployRatio * 1.15f, 0.25f, 1.0f);
		const float canopyHalfLen = 1.15f * std::clamp(deployRatio, 0.35f, 1.0f);

		// テール方向 (+Y軸) を機体側 (-trailDir) に向ける回転クォータニオンを構築
		const Vector3 coneAxisY = Normalize(Multiply(-1.0f, trailDir));
		Vector3 refVec = (std::fabs(coneAxisY.y) < 0.9f) ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 1.0f, 0.0f, 0.0f };
		const Vector3 coneAxisX = Normalize(Cross(refVec, coneAxisY));
		const Vector3 coneAxisZ = Cross(coneAxisX, coneAxisY);
		Matrix4x4 rotMat = Identity4x4();
		rotMat.m[0][0] = coneAxisX.x; rotMat.m[0][1] = coneAxisX.y; rotMat.m[0][2] = coneAxisX.z;
		rotMat.m[1][0] = coneAxisY.x; rotMat.m[1][1] = coneAxisY.y; rotMat.m[1][2] = coneAxisY.z;
		rotMat.m[2][0] = coneAxisZ.x; rotMat.m[2][1] = coneAxisZ.y; rotMat.m[2][2] = coneAxisZ.z;

		PrimitiveModel* prim = PrimitiveModel::GetInstance();
		const uint32_t whiteTex = TextureManager::GetInstance()->GetTextureIndexByFilePath("assets/textures/white1x1.png");
		if (prim) {
			// キャノピー外側（MiG-21 十字風オレンジ＆ホワイト配色）・内側反転コーンの両面描画
			Matrix4x4 outerMat = Multiply(MakeScaleMatrix({ canopyRadius, canopyHalfLen, canopyRadius }), rotMat);
			outerMat.m[3][0] = chuteCenter.x; outerMat.m[3][1] = chuteCenter.y; outerMat.m[3][2] = chuteCenter.z;
			prim->DrawCone(outerMat, { 0.94f, 0.42f, 0.16f, 0.96f }, whiteTex, cam, BlendMode::kNormal);

			Matrix4x4 innerMat = Multiply(MakeScaleMatrix({ -canopyRadius * 0.98f, canopyHalfLen, canopyRadius * 0.98f }), rotMat);
			innerMat.m[3][0] = chuteCenter.x; innerMat.m[3][1] = chuteCenter.y; innerMat.m[3][2] = chuteCenter.z;
			prim->DrawCone(innerMat, { 0.92f, 0.92f, 0.92f, 0.92f }, whiteTex, cam, BlendMode::kNormal);

			// 4本のシュラウドライン（開傘口縁へ接続）
			const Vector3 mouthCenter = Add(chuteCenter, Multiply(-canopyHalfLen, coneAxisY));
			const float rimOffset = canopyRadius * 0.85f;
			const Vector3 rimDirs[4] = {
				Add(Multiply(rimOffset, coneAxisX), Multiply(rimOffset, coneAxisZ)),
				Add(Multiply(-rimOffset, coneAxisX), Multiply(rimOffset, coneAxisZ)),
				Add(Multiply(-rimOffset, coneAxisX), Multiply(-rimOffset, coneAxisZ)),
				Add(Multiply(rimOffset, coneAxisX), Multiply(-rimOffset, coneAxisZ))
			};
			for (int s = 0; s < 4; ++s) {
				prim->DrawLine3D(anchorPos, Add(mouthCenter, rimDirs[s]), { 0.85f, 0.85f, 0.85f, 0.85f }, cam);
			}
		}
	}

	// 敵機・地上目標の不透明描画
	Object3dCommon::GetInstance()->SetupCommonState();
	Object3dCommon::GetInstance()->SetLightType(1 | 2);
	enemyManager_.Draw(cam);

	// ============================================================
	// 3. 半透明・加算エフェクトパス（DepthTest=ON, DepthWrite=OFF）
	// ============================================================
	// 自機アフターバーナーの描画
	if (afterburner_ && !isGameOver_ && (combatBootSequence_.IsFinished() || sortieIntroTimer_ >= 4.50f)) {
		Matrix4x4 baseRotate = MakeAffineMatrix(Vector3{ 1.0f, 1.0f, 1.0f }, Vector3{ 0.0f, 3.14159265f, 0.0f }, Vector3{ 0.0f, 0.0f, 0.0f });
		Matrix4x4 visualWorld = Multiply(baseRotate, flightModel_.GetWorldMatrix());
		afterburner_->Draw(visualWorld, cam);
	}

	// 僚機アフターバーナー・ドローンリング・監視塔ビーコン等の加算エフェクト描画
	enemyManager_.DrawEffects(cam);

	// 目標リング・弾丸・ミサイル描画
	DrawMissionReachAreaRings(cam);
	bulletManager_.Draw(cam);
	missileManager_.Draw(cam);

	// 3D多層空力ベイパーシェル描画（不透明機体・地形の後、後縁千切れGPUパーティクルの直前）
	if (!isGameOver_ && (combatBootSequence_.IsFinished() || sortieIntroTimer_ >= 4.50f)) {
		aeroVapor_.Draw(cam);
	}

	// エフェクト描画（CPU＋GPUパーティクル統合）
	EffectManager::GetInstance()->SetGpuUpdatePaused(isPaused_);
	EffectManager::GetInstance()->Draw(cam);

	// 追従マズルフラッシュ描画
	DrawMuzzleFlashEffect(cam);
}

void StageScene::DrawUI() {
	// 1. 出撃イントロ用黒フェード背景描画
	combatBootSequence_.DrawBackgroundFade();

	// 2. 戦闘HUD描画
	float hudThreshold = combatBootSequence_.IsQuickMode() ? sortieIntroDuration_ : 4.00f;
	if (sortieIntroTimer_ >= hudThreshold) {
		if (GetEndSequence() == StageEndSequence::kNone && !isMissionCleared_ && !isMissionFailed_ && !isGameOver_) {
			hud_.Draw();
			infoUI_.Draw();
			const float screenW = static_cast<float>(WinApp::kClientWidth);
			const float screenH = static_cast<float>(WinApp::kClientHeight);
			radioCommunicator_.Draw(screenW, screenH);
			DrawMissionObjectivesHUD();
			DrawMissionMessages();
		}
		hud_.DrawFadeOverlay();
	}

	// 3. AC6スタイル「メインシステム、戦闘モード起動...」ブートUI描画
	if (sortieIntroTimer_ < sortieIntroDuration_) {
		combatBootSequence_.DrawBootUI();
	}

	// 3.5. ブリーフィング中のカスタムサイバーカーソル描画
	if (combatBootSequence_.IsWaitingForSpace() && !isPaused_) {
		ResetPauseSpritePool();
		DrawPauseCustomCursor();
	}

	// 4. ゲームオーバー / ステージクリア演出UI描画
	DrawEndSequenceUI();

	// 5. ポーズメニューUI描画
	if (isPaused_) {
		TextRenderer::GetInstance()->Flush();
		DrawPauseMenuUI();
	}
}

void StageScene::SyncAirfieldsAndTerrain(const MissionData& mission) {
	if (isFreeFlightMode_) {
		airfieldManager_.BuildAirfields({});
		return;
	}

	std::vector<AirfieldDefinition> merged = mission.airfields;
	if (terrainChunkManager_) {
		for (const auto& tAf : terrainChunkManager_->GetTerrainAirfields()) {
			const bool exists = std::any_of(merged.begin(), merged.end(), [&](const AirfieldDefinition& mAf) {
				return mAf.name == tAf.name;
			});
			if (!exists) {
				merged.push_back(tAf);
			}
		}
		if (terrainChunkManager_->IsLoaded()) {
			terrainChunkManager_->ApplyAirfieldGrading(merged);
		}
	}
	airfieldManager_.BuildAirfields(merged);
}

void StageScene::Finalize() {
	airfieldManager_.Clear();
	GameSound::GetInstance()->StopAllLoops();
	EffectManager::GetInstance()->SetDestroyEffectHook(nullptr);
	if (ParticleManager* pm = ParticleManager::GetInstance()) {
		pm->ClearAllParticles();
	}
	if (GPUParticleManager* gpu = GPUParticleManager::GetInstance(); gpu && gpu->IsInitialized()) {
		gpu->ClearAllParticles();
		gpu->ClearWakeFields();
		GpuAmbientVolume offVol{};
		offVol.active = 0u;
		gpu->SetAmbientVolume(offVol);
	}
	MissionSyncManager::GetInstance()->Finalize();
	MissionManager::GetInstance().BindEnemyManager(nullptr);
#ifdef _DEBUG
	TerrainSyncManager::GetInstance()->Finalize();
#endif
	
	// シーン終了時にカーソルを復帰
	Input::GetInstance()->UnlockCursor();
	PostEffect::GetInstance()->ClearActiveEffects();
	isPaused_ = false;
	isPauseAborting_ = false;
	pauseAbortTimer_ = 0.0f;
}

void StageScene::Restart() {
	GameSound::GetInstance()->StopStageLoops();
	ResetGameplayState();
	// リスタート直後の初フレームからカメラを正規追従位置に向ける
	playerCamera_.Update(0.001f, &flightModel_, &player_.GetMouseAimController(), player_.IsMouseAimEnabled());
}

// ============================================================
// ポーズメニュー実装
// ============================================================

bool StageScene::IsGameplayActive() const {
	return (sortieIntroTimer_ >= sortieIntroDuration_ &&
	        !isGameOver_ &&
	        !isMissionFailed_ &&
	        !isMissionCleared_ &&
	        GetEndSequence() == StageEndSequence::kNone &&
	        sSceneId_ == SceneId::kStage);
}

void StageScene::SetPaused(bool paused) {
	isPaused_ = paused;
	HWND hwnd = Input::GetInstance() ? Input::GetInstance()->GetHwnd() : nullptr;
	if (isPaused_) {
		pauseMenuIndex_ = 0;
		pauseAnimTimer_ = 0.0f;
		const float screenW = static_cast<float>(WinApp::kClientWidth);
		const float screenH = static_cast<float>(WinApp::kClientHeight);
		pauseWinPos_ = { (screenW - 500.0f) * 0.5f, (screenH - 430.0f) * 0.5f };
		pauseIsDragging_ = false;
		Input::GetInstance()->UnlockCursor();
		// OSカーソルは非表示にし、自前のカスタムサイバーカーソルを使用
		if (hwnd && ::GetForegroundWindow() == hwnd) {
			while (::ShowCursor(FALSE) >= 0) {}
			::SetCursor(nullptr);
		}
		customCursorPos_ = Input::GetInstance()->GetVirtualMousePosition(screenW, screenH);
		cursorRippleTimer_ = 0.0f;
	} else {
		Input::GetInstance()->LockCursor();
		if (hwnd && ::GetForegroundWindow() == hwnd) {
			while (::ShowCursor(FALSE) >= 0) {}
			::SetCursor(nullptr);
		}
	}
}

void StageScene::UpdatePauseMenu() {
	Input* input = Input::GetInstance();
	if (!input) return;

	// カーソルはカスタムスプライトで描画するためOSカーソルは非表示を維持
	HWND hwnd = input->GetHwnd();
	if (hwnd && ::GetForegroundWindow() == hwnd) {
		while (::ShowCursor(FALSE) >= 0) {}
		::SetCursor(nullptr);
	}

	// ポーズからタイトル復帰時のCRTシャットダウン演出
	if (isPauseAborting_) {
		pauseAbortTimer_ += kDeltaTime;

		PostEffect* postEffect = PostEffect::GetInstance();
		postEffect->ClearActiveEffects();

		// ブラウン管曲面ガラス歪み
		ActivePostEffect dist;
		dist.type = PostEffectType::kLensDistortion;
		dist.intensity = 0.40f;
		postEffect->AddActiveEffect(dist);

		// 背景走査線
		ActivePostEffect scan;
		scan.type = PostEffectType::kScanLine;
		scan.intensity = 0.45f;
		scan.dirX = 720.0f;
		scan.dirY = 6.0f;
		postEffect->AddActiveEffect(scan);

		// アナログCRT特有の微細ランダム粒子ノイズ
		ActivePostEffect noise;
		noise.type = PostEffectType::kRandom;
		noise.intensity = 0.12f;
		postEffect->AddActiveEffect(noise);

		if (pauseAbortTimer_ >= kPauseAbortDuration) {
			postEffect->ClearActiveEffects();
			isPaused_ = false;
			isPauseAborting_ = false;
			pauseAbortTimer_ = 0.0f;

			Input::GetInstance()->UnlockCursor();
			while (::ShowCursor(TRUE) < 0) {}
			::SetCursor(::LoadCursor(nullptr, IDC_ARROW));

			GameResult::GetInstance().titleEntryReason = TitleEntryReason::InitialBoot;
			sSceneId_ = SceneId::kTitle;
		}
		return;
	}

	pauseAnimTimer_ += kDeltaTime;

	// マウス位置取得
	customCursorPos_ = input->GetVirtualMousePosition(
		static_cast<float>(WinApp::kClientWidth),
		static_cast<float>(WinApp::kClientHeight)
	);

	bool isLTrig = input->TriggerMouse(0);
	bool isLDown = input->PushMouse(0);

	if (cursorRippleTimer_ > 0.0f) {
		cursorRippleTimer_ -= kDeltaTime;
	}
	if (isLTrig) {
		cursorRippleTimer_ = 0.30f;
		cursorRipplePos_ = customCursorPos_;
	}

	// ESCキー または Pキーで再開
	if (input->TriggerKey(DIK_ESCAPE) || input->TriggerKey(DIK_P)) {
		SetPaused(false);
		return;
	}

	// キーボードナビゲーション
	if (input->TriggerKey(DIK_UP) || input->TriggerKey(DIK_W)) {
		pauseMenuIndex_ = (pauseMenuIndex_ + 3) % 4;
	}
	if (input->TriggerKey(DIK_DOWN) || input->TriggerKey(DIK_S)) {
		pauseMenuIndex_ = (pauseMenuIndex_ + 1) % 4;
	}

	// 数字キー直接選択
	if (input->TriggerKey(DIK_1)) { ExecutePauseAction(0); return; }
	if (input->TriggerKey(DIK_2)) { ExecutePauseAction(1); return; }
	if (input->TriggerKey(DIK_3)) { ExecutePauseAction(2); return; }
	if (input->TriggerKey(DIK_4)) { ExecutePauseAction(3); return; }

	// 決定キー
	if (input->TriggerKey(DIK_RETURN) || input->TriggerKey(DIK_SPACE) || input->TriggerKey(DIK_NUMPADENTER)) {
		ExecutePauseAction(pauseMenuIndex_);
		return;
	}

	const float winW = 500.0f;
	const float winH = 430.0f;

	const float closeW = 24.0f;
	const float closeH = 22.0f;
	const float closeX = pauseWinPos_.x + winW - 32.0f;
	const float closeY = pauseWinPos_.y + 6.0f;

	// 右上 [X] ボタンクリックで再開
	if (isLTrig &&
	    customCursorPos_.x >= closeX && customCursorPos_.x <= closeX + closeW &&
	    customCursorPos_.y >= closeY && customCursorPos_.y <= closeY + closeH) {
		cursorRippleTimer_ = 0.30f;
		cursorRipplePos_ = customCursorPos_;
		SetPaused(false);
		return;
	}

	// ウィンドウドラッグ処理
	if (isLDown) {
		if (!pauseIsDragging_ && isLTrig) {
			if (customCursorPos_.x >= pauseWinPos_.x && customCursorPos_.x <= pauseWinPos_.x + winW &&
			    customCursorPos_.y >= pauseWinPos_.y && customCursorPos_.y <= pauseWinPos_.y + 34.0f &&
			    !(customCursorPos_.x >= closeX && customCursorPos_.y >= closeY && customCursorPos_.y <= closeY + closeH)) {
				pauseIsDragging_ = true;
				pauseDragOffset_ = { customCursorPos_.x - pauseWinPos_.x, customCursorPos_.y - pauseWinPos_.y };
			}
		}
		if (pauseIsDragging_) {
			pauseWinPos_ = { customCursorPos_.x - pauseDragOffset_.x, customCursorPos_.y - pauseDragOffset_.y };
		}
	} else {
		pauseIsDragging_ = false;
	}

	// メニューボタンのホバー＆クリック判定
	const float buttonWidth = 380.0f;
	const float buttonHeight = 44.0f;
	const float buttonX = pauseWinPos_.x + (winW - buttonWidth) * 0.5f;
	const float buttonStartY = pauseWinPos_.y + 96.0f;
	const float buttonSpacing = 54.0f;

	for (int i = 0; i < 4; ++i) {
		float btnY = buttonStartY + static_cast<float>(i) * buttonSpacing;
		if (customCursorPos_.x >= buttonX && customCursorPos_.x <= buttonX + buttonWidth &&
		    customCursorPos_.y >= btnY && customCursorPos_.y <= btnY + buttonHeight) {
			pauseMenuIndex_ = i;
			if (isLTrig) {
				ExecutePauseAction(i);
				return;
			}
		}
	}
}

void StageScene::ExecutePauseAction(int actionIndex) {
	switch (actionIndex) {
	case 0: // RESUME
		SetPaused(false);
		break;
	case 1: // RESTART
		SetPaused(false);
		GameResult::GetInstance().isRetry = true;
		Restart();
		break;
	case 2: // TITLE
		isPauseAborting_ = true;
		pauseAbortTimer_ = 0.0f;
		pauseIsDragging_ = false;
		break;
	case 3: // QUIT
		::PostQuitMessage(0);
		break;
	default:
		break;
	}
}

Sprite* StageScene::GetPauseSprite() {
	if (pauseSpritePoolIndex_ >= pauseSpritePool_.size()) {
		auto sp = std::make_unique<Sprite>();
		sp->Initialize(SpriteCommon::GetInstance(), "assets/textures/white1x1.png");
		pauseSpritePool_.push_back(std::move(sp));
	}
	return pauseSpritePool_[pauseSpritePoolIndex_++].get();
}

void StageScene::DrawPauseSolidRect(const Vector2& pos, const Vector2& size, const Vector4& color, BlendMode blend) {
	Sprite* sp = GetPauseSprite();
	if (!sp) return;
	sp->SetBlendMode(blend);
	sp->SetPosition(pos);
	sp->SetAnchorPoint({ 0.0f, 0.0f });
	sp->SetSize(size);
	sp->SetRotation(0.0f);
	sp->SetColor(color);
	sp->Update();
	sp->Draw();
}

void StageScene::DrawPauseLine(const Vector2& p1, const Vector2& p2, float thickness, const MyMath::Vector4& color, BlendMode blend) {
	Sprite* sp = GetPauseSprite();
	if (!sp) return;
	float dx = p2.x - p1.x;
	float dy = p2.y - p1.y;
	float length = std::sqrt(dx * dx + dy * dy);
	if (length < 0.001f) return;

	float angle = std::atan2(dy, dx);
	sp->SetBlendMode(blend);
	sp->SetPosition(p1);
	sp->SetAnchorPoint({ 0.0f, 0.5f });
	sp->SetSize({ length, thickness });
	sp->SetRotation(angle);
	sp->SetColor(color);
	sp->Update();
	sp->Draw();
}

Sprite* StageScene::GetPauseCircleSprite() {
	if (pauseCircleSpritePoolIndex_ >= pauseCircleSpritePool_.size()) {
		auto sp = std::make_unique<Sprite>();
		sp->Initialize(SpriteCommon::GetInstance(), "assets/textures/circle2.png");
		pauseCircleSpritePool_.push_back(std::move(sp));
	}
	return pauseCircleSpritePool_[pauseCircleSpritePoolIndex_++].get();
}

void StageScene::DrawPauseGlowOval(const Vector2& center, const Vector2& size, const Vector4& color, BlendMode blend) {
	Sprite* sp = GetPauseCircleSprite();
	if (!sp) return;
	sp->SetBlendMode(blend);
	sp->SetPosition(center);
	sp->SetAnchorPoint({ 0.5f, 0.5f });
	sp->SetSize(size);
	sp->SetRotation(0.0f);
	sp->SetColor(color);
	sp->Update();
	sp->Draw();
}

void StageScene::DrawPauseBorder(const Vector2& pos, const Vector2& size, const Vector4& color, float thickness) {
	DrawPauseSolidRect(pos, { size.x, thickness }, color);
	DrawPauseSolidRect({ pos.x, pos.y + size.y - thickness }, { size.x, thickness }, color);
	DrawPauseSolidRect(pos, { thickness, size.y }, color);
	DrawPauseSolidRect({ pos.x + size.x - thickness, pos.y }, { thickness, size.y }, color);
}

void StageScene::DrawPausePanel(const Vector2& pos, const Vector2& size, const Vector4& bgCol, const Vector4& borderCol, float thickness) {
	DrawPauseSolidRect(pos, size, bgCol);
	DrawPauseBorder(pos, size, borderCol, thickness);
}

void StageScene::DrawPauseCornerBrackets(const Vector2& pos, const Vector2& size, float bracketLen, float thickness, const Vector4& color) {
	// Top-left
	DrawPauseSolidRect(pos, { bracketLen, thickness }, color);
	DrawPauseSolidRect(pos, { thickness, bracketLen }, color);
	// Top-right
	DrawPauseSolidRect({ pos.x + size.x - bracketLen, pos.y }, { bracketLen, thickness }, color);
	DrawPauseSolidRect({ pos.x + size.x - thickness, pos.y }, { thickness, bracketLen }, color);
	// Bottom-left
	DrawPauseSolidRect({ pos.x, pos.y + size.y - thickness }, { bracketLen, thickness }, color);
	DrawPauseSolidRect({ pos.x, pos.y + size.y - bracketLen }, { thickness, bracketLen }, color);
	// Bottom-right
	DrawPauseSolidRect({ pos.x + size.x - bracketLen, pos.y + size.y - thickness }, { bracketLen, thickness }, color);
	DrawPauseSolidRect({ pos.x + size.x - thickness, pos.y + size.y - bracketLen }, { thickness, bracketLen }, color);
}

void StageScene::DrawPauseCustomCursor() {
	float mx = customCursorPos_.x;
	float my = customCursorPos_.y;

	// 1. クリック波紋エフェクト
	if (cursorRippleTimer_ > 0.0f) {
		float rp = 1.0f - (cursorRippleTimer_ / 0.30f);
		float rRad = 4.0f + 24.0f * rp;
		float rAlpha = (1.0f - rp) * 0.90f;
		Vector4 ringCol = { 0.0f, 1.0f, 0.12f, rAlpha };
		DrawPauseSolidRect({ cursorRipplePos_.x - rRad, cursorRipplePos_.y - rRad }, { rRad * 2.0f, 1.5f }, ringCol);
		DrawPauseSolidRect({ cursorRipplePos_.x - rRad, cursorRipplePos_.y + rRad - 1.5f }, { rRad * 2.0f, 1.5f }, ringCol);
		DrawPauseSolidRect({ cursorRipplePos_.x - rRad, cursorRipplePos_.y - rRad }, { 1.5f, rRad * 2.0f }, ringCol);
		DrawPauseSolidRect({ cursorRipplePos_.x + rRad - 1.5f, cursorRipplePos_.y - rRad }, { 1.5f, rRad * 2.0f }, ringCol);
	}

	// 三角形カスタムカーソル
	const Vector4 kBlackEdge = { 0.0f, 0.0f, 0.0f, 0.95f };
	const Vector4 kGreenBody = { 0.0f, 0.65f, 0.08f, 0.98f };
	const Vector4 kGreenEdge = { 0.0f, 1.0f, 0.12f, 1.00f };
	const Vector4 kGreenCore = { 0.50f, 1.0f, 0.55f, 1.00f };

	// 2.1 外側黒アウトライン
	DrawPauseLine({ mx - 0.5f, my - 0.5f }, { mx + 22.5f, my + 6.5f }, 3.5f, kBlackEdge);
	DrawPauseLine({ mx - 0.5f, my - 0.5f }, { mx + 6.5f, my + 22.5f }, 3.5f, kBlackEdge);
	DrawPauseLine({ mx + 6.5f, my + 22.5f }, { mx + 22.5f, my + 6.5f }, 3.5f, kBlackEdge);

	// 2.2 ソリッド塗りつぶし
	for (int y = 0; y <= 22; ++y) {
		float fy = static_cast<float>(y);
		float x1 = fy * (7.0f / 22.0f);
		float x2 = (fy <= 7.0f) ? (fy * (22.0f / 7.0f)) : (22.0f - (fy - 7.0f) * (15.0f / 15.0f));
		float w = (std::max)(1.0f, x2 - x1);
		DrawPauseSolidRect({ mx + x1, my + fy }, { w, 1.2f }, kGreenBody);
	}

	// 2.3 内側エッジライン
	DrawPauseLine({ mx, my }, { mx + 22.0f, my + 7.0f }, 1.5f, kGreenEdge);
	DrawPauseLine({ mx, my }, { mx + 7.0f, my + 22.0f }, 1.5f, kGreenEdge);
	DrawPauseLine({ mx + 7.0f, my + 22.0f }, { mx + 22.0f, my + 7.0f }, 1.5f, kGreenEdge);

	// 2.4 先端コア
	DrawPauseSolidRect({ mx, my }, { 2.5f, 2.5f }, kGreenCore);
}

void StageScene::DrawPauseMenuUI() {
	ResetPauseSpritePool();
	TextRenderer* tr = TextRenderer::GetInstance();

	const float screenW = static_cast<float>(WinApp::kClientWidth);
	const float screenH = static_cast<float>(WinApp::kClientHeight);

	// 0. 全画面半透明ダークバックドロップ
	DrawPauseSolidRect({ 0.0f, 0.0f }, { screenW, screenH }, { 0.0f, 0.0f, 0.0f, 0.65f });

	// =========================================================================
	// ポーズウィンドウ本体
	// =========================================================================
	const float winW = 500.0f;
	const float winH = 430.0f;
	Vector2 curPos = pauseWinPos_;
	Vector2 curSize = { winW, winH };

	const Vector4 borderCol   = { 1.0f, 1.0f, 1.0f, 0.85f }; // ウィンドウの淵は白
	const Vector4 titleBarBg  = { 0.0f, 0.0f, 0.0f, 1.0f };  // 純黒ブラック背景色
	const Vector4 cornerColor = { 1.0f, 1.0f, 1.0f, 1.00f }; // コーナーブラケット白

	// 1. ドロップシャドウ
	DrawPauseSolidRect({ curPos.x + 8.0f, curPos.y + 10.0f }, curSize, { 0.0f, 0.0f, 0.0f, 0.70f });
	DrawPauseSolidRect({ curPos.x - 6.0f, curPos.y - 4.0f }, { curSize.x + 12.0f, curSize.y + 10.0f }, { 0.0f, 0.0f, 0.0f, 0.35f });

	// 2. ウィンドウ本体背景
	DrawPauseSolidRect(curPos, curSize, { 0.0f, 0.0f, 0.0f, 1.0f });

	// 3. タイトルバー背景
	DrawPauseSolidRect(curPos, { curSize.x, 34.0f }, titleBarBg);

	// 4. ウィンドウ外周境界線
	DrawPauseBorder(curPos, curSize, borderCol, 2.0f);

	// タイトルバー境界線
	DrawPauseSolidRect(curPos, { curSize.x, 2.0f }, { 1.0f, 1.0f, 1.0f, 0.95f }); // 上端白アクセントライン
	DrawPauseSolidRect({ curPos.x, curPos.y + 32.0f }, { curSize.x, 2.0f }, { 1.0f, 1.0f, 1.0f, 0.65f }); // 下部区切り線

	// タイトルバー左側要素
	DrawPauseSolidRect({ curPos.x + 14.0f, curPos.y + 13.0f }, { 8.0f, 8.0f }, { 0.0f, 1.0f, 0.12f, 1.0f }); // 高輝度LED
	tr->Print("HackGen", "[PAUSE] TERMINAL : SOVI_OS [v4.12]", curPos.x + 28.0f, curPos.y + 9.0f, 13.0f, { 0.0f, 1.0f, 0.12f, 1.0f });

	// タイトルバー右側のステータスバッジ
	const float badgeX = curPos.x + curSize.x - 145.0f;
	const float badgeY = curPos.y + 8.0f;
	bool secBlink = (std::fmod(pauseAnimTimer_, 1.2f) < 0.6f);
	Vector4 ledColor = secBlink ? Vector4{ 0.0f, 1.0f, 0.12f, 1.0f } : Vector4{ 0.0f, 0.45f, 0.05f, 0.75f };
	DrawPauseSolidRect({ badgeX + 7.0f, badgeY + 5.0f }, { 6.0f, 6.0f }, ledColor);
	tr->Print("HackGen", "SEC:LV5 [OK]", badgeX + 18.0f, badgeY + 2.0f, 10.5f, { 0.0f, 1.0f, 0.12f, 0.95f });

	// 右上の [X] 戻る/閉じるボタン
	const float closeX = curPos.x + curSize.x - 32.0f;
	const float closeY = curPos.y + 6.0f;
	const float closeW = 24.0f;
	const float closeH = 22.0f;
	bool isCloseHover = (customCursorPos_.x >= closeX && customCursorPos_.x <= closeX + closeW &&
	                     customCursorPos_.y >= closeY && customCursorPos_.y <= closeY + closeH);
	if (isCloseHover) {
		DrawPauseSolidRect({ closeX, closeY }, { closeW, closeH }, { 0.88f, 0.15f, 0.18f, 0.95f });
	} else {
		DrawPausePanel({ closeX, closeY }, { closeW, closeH }, { 0.0f, 0.0f, 0.0f, 0.80f }, { 1.0f, 1.0f, 1.0f, 0.60f }, 1.0f);
	}
	tr->Print("HackGen", "X", closeX + closeW * 0.5f, closeY + 4.0f, 12.0f, isCloseHover ? Vector4{ 1.0f, 1.0f, 1.0f, 1.0f } : Vector4{ 0.0f, 1.0f, 0.12f, 0.95f }, { 0.5f, 0.0f });

	// 5. 四隅のコーナーブラケット
	DrawPauseCornerBrackets(curPos, curSize, 22.0f, 2.5f, cornerColor);

	// 5. サブヘッダー
	tr->Print("HackGenRegular", "/// MISSION PAUSED : PILOT DIRECTIVE ///", curPos.x + curSize.x * 0.5f, curPos.y + 44.0f, 11.5f, { 0.0f, 1.0f, 0.12f, 0.90f }, { 0.5f, 0.0f });

	// 認証ステータス行
	const float authY = curPos.y + 68.0f;
	DrawPauseSolidRect({ curPos.x + 24.0f, authY }, { curSize.x - 48.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 0.40f });
	DrawPauseSolidRect({ curPos.x + curSize.x * 0.5f - 160.0f, authY - 8.0f }, { 320.0f, 16.0f }, { 0.0f, 0.0f, 0.0f, 1.0f });
	tr->Print("HackGenRegular", "AUTH LEVEL 5 GRANTED // READY FOR COMMAND", curPos.x + curSize.x * 0.5f, authY - 6.0f, 11.0f, { 0.0f, 1.0f, 0.12f, 0.90f }, { 0.5f, 0.0f });

	// 6. メニューボタン
	const float buttonWidth = 380.0f;
	const float buttonHeight = 44.0f;
	const float buttonX = curPos.x + (curSize.x - buttonWidth) * 0.5f;
	const float buttonStartY = curPos.y + 96.0f;
	const float buttonSpacing = 54.0f;

	static const char* kLabels[4] = {
		"[01] RESUME FLIGHT",
		"[02] RESTART MISSION",
		"[03] ABORT TO TITLE",
		"[04] QUIT APPLICATION"
	};

	for (int i = 0; i < 4; ++i) {
		float btnY = buttonStartY + static_cast<float>(i) * buttonSpacing;
		bool isSelected = (pauseMenuIndex_ == i);

		if (isSelected) {
			// 選択中ハイライト
			DrawPauseSolidRect({ buttonX, btnY }, { buttonWidth, buttonHeight }, { 0.0f, 0.15f, 0.02f, 0.85f });
			DrawPauseSolidRect({ buttonX, btnY }, { 4.0f, buttonHeight }, { 0.0f, 1.0f, 0.12f, 1.0f });
			DrawPauseBorder({ buttonX, btnY }, { buttonWidth, buttonHeight }, { 1.0f, 1.0f, 1.0f, 0.95f }, 1.5f);
			DrawPauseCornerBrackets({ buttonX, btnY }, { buttonWidth, buttonHeight }, 8.0f, 1.5f, { 1.0f, 1.0f, 1.0f, 1.0f });

			std::string selText = ">> " + std::string(kLabels[i]);
			tr->Print("HackGen", selText, buttonX + 24.0f, btnY + 11.0f, 20.0f, { 0.0f, 1.0f, 0.12f, 1.00f });
		} else {
			// 非選択
			DrawPauseSolidRect({ buttonX, btnY }, { buttonWidth, buttonHeight }, { 0.0f, 0.0f, 0.0f, 1.0f });
			DrawPauseBorder({ buttonX, btnY }, { buttonWidth, buttonHeight }, { 1.0f, 1.0f, 1.0f, 0.35f }, 1.0f);
			DrawPauseCornerBrackets({ buttonX, btnY }, { buttonWidth, buttonHeight }, 8.0f, 1.5f, { 1.0f, 1.0f, 1.0f, 0.50f });
			tr->Print("HackGen", kLabels[i], buttonX + 24.0f, btnY + 11.0f, 20.0f, { 0.0f, 0.85f, 0.10f, 0.90f });
		}
	}

	// 7. 操作ガイド枠
	const float guideY = curPos.y + 322.0f;
	const float guideH = 34.0f;
	DrawPausePanel({ curPos.x + 24.0f, guideY }, { curSize.x - 48.0f, guideH }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f, 0.40f }, 1.0f);
	DrawPauseCornerBrackets({ curPos.x + 24.0f, guideY }, { curSize.x - 48.0f, guideH }, 10.0f, 1.5f, { 1.0f, 1.0f, 1.0f, 0.50f });
	tr->Print("HackGen", "[ UP / DOWN ] SELECT     [ ENTER / CLICK ] EXECUTE     [ ESC ] RESUME", curPos.x + curSize.x * 0.5f, guideY + 9.0f, 11.5f, { 0.0f, 1.0f, 0.12f, 0.90f }, { 0.5f, 0.0f });

	// 8. ウィンドウ最下部ステータスバー
	const float sbH = 22.0f;
	const float sbFootY = curPos.y + curSize.y - sbH;
	DrawPauseSolidRect({ curPos.x, sbFootY }, { curSize.x, 1.0f }, { 1.0f, 1.0f, 1.0f, 0.45f }); // 白仕切り線
	DrawPauseSolidRect({ curPos.x, sbFootY + 1.0f }, { curSize.x, sbH - 1.0f }, { 0.0f, 0.02f, 0.005f, 0.95f });
	DrawPauseSolidRect({ curPos.x + 10.0f, sbFootY + 8.0f }, { 6.0f, 6.0f }, { 0.0f, 1.0f, 0.12f, 1.0f });
	tr->Print("HackGenRegular", "ROOT@TACTICAL_OS: ONLINE", curPos.x + 22.0f, sbFootY + sbH * 0.5f, 11.0f, { 0.0f, 1.0f, 0.12f, 0.95f }, { 0.0f, 0.5f });
	tr->Print("HackGenRegular", "PORT: 115200 BAUD // UTF-8", curPos.x + curSize.x - 16.0f, sbFootY + sbH * 0.5f, 11.0f, { 0.0f, 0.85f, 0.10f, 0.90f }, { 1.0f, 0.5f });

	// ウィンドウテキストを描画フラッシュ
	tr->Flush();

	// 9. カスタムサイバーマウスカーソル
	if (!isPauseAborting_) {
		DrawPauseCustomCursor();
	}

	// 10. ポーズからタイトル復帰時のCRTシャットダウン演出
	if (isPauseAborting_) {
		DrawPauseCRTShutdown(pauseAbortTimer_ / kPauseAbortDuration);
	}
}

void StageScene::DrawPauseCRTShutdown(float progress) {
	float screenW = static_cast<float>(WinApp::kClientWidth);
	float screenH = static_cast<float>(WinApp::kClientHeight);
	float crtT = std::clamp(progress, 0.0f, 1.0f);
	float centerY = screenH * 0.5f;
	float centerX = screenW * 0.5f;

	if (crtT < 0.55f) {
		// ==========================================================
		// Phase 1: 画面垂直収束 ＆ 中央丸型楕円ブルーム発光
		// ==========================================================
		float p = crtT / 0.55f;
		float collapse = 1.0f - std::pow(1.0f - p, 3.0f);
		float halfH = (screenH * 0.5f) * (1.0f - collapse);
		if (halfH < 2.0f) halfH = 2.0f;

		// 上下の黒マスク
		DrawPauseSolidRect({ 0.0f, 0.0f }, { screenW, centerY - halfH }, { 0.0f, 0.0f, 0.0f, 1.0f });
		DrawPauseSolidRect({ 0.0f, centerY + halfH }, { screenW, screenH - (centerY + halfH) }, { 0.0f, 0.0f, 0.0f, 1.0f });

		float bloomIntensity = (std::min)(1.0f, p / 0.12f);

		// 1. 中央の大きく膨らむ楕円形蛍光体グロー
		DrawPauseGlowOval({ centerX, centerY }, { 600.0f, 230.0f }, { 0.85f, 0.82f, 0.65f, 0.40f * bloomIntensity }, BlendMode::kAdd);
		DrawPauseGlowOval({ centerX, centerY }, { 460.0f, 160.0f }, { 0.95f, 0.95f, 0.85f, 0.60f * bloomIntensity }, BlendMode::kAdd);
		DrawPauseGlowOval({ centerX, centerY }, { 320.0f, 100.0f }, { 1.00f, 1.00f, 0.95f, 0.85f * bloomIntensity }, BlendMode::kAdd);
		DrawPauseGlowOval({ centerX, centerY }, { 200.0f, 50.0f },  { 1.00f, 1.00f, 1.00f, 1.00f * bloomIntensity }, BlendMode::kAdd);

		// 2. 画面端まで走る水平ビーム
		DrawPauseSolidRect({ 0.0f, centerY - 6.0f }, { screenW, 12.0f }, { 0.70f, 0.85f, 0.95f, 0.35f * bloomIntensity }, BlendMode::kAdd);
		DrawPauseSolidRect({ 0.0f, centerY - 2.5f }, { screenW, 5.0f },  { 0.90f, 0.95f, 1.00f, 0.70f * bloomIntensity }, BlendMode::kAdd);
		DrawPauseSolidRect({ 0.0f, centerY - 1.0f }, { screenW, 2.0f },  { 1.00f, 1.00f, 1.00f, 1.00f * bloomIntensity }, BlendMode::kAdd);

		// 3. 発光部を横切るCRT特有の黒い走査線スリット
		for (float y = centerY - 110.0f; y <= centerY + 110.0f; y += 14.0f) {
			if (std::abs(y - centerY) > 2.0f) {
				DrawPauseSolidRect({ 0.0f, y - 2.0f }, { screenW, 4.0f }, { 0.0f, 0.0f, 0.0f, 0.75f * bloomIntensity });
			}
		}
	} else if (crtT < 0.85f) {
		// ==========================================================
		// Phase 2: 水平ビームと楕円が左右から中央へ収束
		// ==========================================================
		float p = (crtT - 0.55f) / 0.30f;
		float shrink = 1.0f - p;
		float beamW = screenW * shrink;
		float beamX = (screenW - beamW) * 0.5f;

		// 画面全体ブラックアウト
		DrawPauseSolidRect({ 0.0f, 0.0f }, { screenW, screenH }, { 0.0f, 0.0f, 0.0f, 1.0f });

		// 収束する中央楕円グロー
		float ovalW = 600.0f * (1.0f - p * 0.85f);
		float ovalH = 230.0f * (1.0f - p * 0.70f);
		DrawPauseGlowOval({ centerX, centerY }, { ovalW, ovalH }, { 0.85f, 0.82f, 0.65f, 0.40f * shrink }, BlendMode::kAdd);
		DrawPauseGlowOval({ centerX, centerY }, { ovalW * 0.75f, ovalH * 0.70f }, { 0.95f, 0.95f, 0.85f, 0.60f * shrink }, BlendMode::kAdd);
		DrawPauseGlowOval({ centerX, centerY }, { ovalW * 0.50f, ovalH * 0.45f }, { 1.00f, 1.00f, 1.00f, 1.00f * shrink }, BlendMode::kAdd);

		// 収束する水平ビーム
		DrawPauseSolidRect({ beamX, centerY - 5.0f }, { beamW, 10.0f }, { 0.70f, 0.85f, 0.95f, 0.35f * shrink }, BlendMode::kAdd);
		DrawPauseSolidRect({ beamX, centerY - 1.5f }, { beamW, 3.0f },  { 1.00f, 1.00f, 1.00f, 1.00f * shrink }, BlendMode::kAdd);

		// 走査線スリット
		for (float y = centerY - ovalH * 0.45f; y <= centerY + ovalH * 0.45f; y += 12.0f) {
			if (std::abs(y - centerY) > 2.0f) {
				DrawPauseSolidRect({ beamX, y - 1.5f }, { beamW, 3.0f }, { 0.0f, 0.0f, 0.0f, 0.70f * shrink });
			}
		}
	} else {
		// ==========================================================
		// Phase 3: 中央の極小蛍光体光点が「プツッ」と閃光して消滅
		// ==========================================================
		float p = (crtT - 0.85f) / 0.15f;
		DrawPauseSolidRect({ 0.0f, 0.0f }, { screenW, screenH }, { 0.0f, 0.0f, 0.0f, 1.0f });

		if (p < 0.50f) {
			float popAlpha = 1.0f - (p / 0.50f);
			DrawPauseGlowOval({ centerX, centerY }, { 40.0f, 30.0f }, { 0.85f, 0.85f, 0.70f, 0.60f * popAlpha }, BlendMode::kAdd);
			DrawPauseGlowOval({ centerX, centerY }, { 16.0f, 10.0f }, { 1.00f, 1.00f, 1.00f, 1.00f * popAlpha }, BlendMode::kAdd);
		}
	}
}


