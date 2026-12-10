#include "Game.h"
#include <cassert>
#include "../../engine/Graphics/Model/PrimitiveModel.h"
#include "../Graphics/AeroVaporMeshRenderer.h"
#include "PostProcess/PostEffect.h"

#include "../../engine/Graphics/Particle/GPUParticleManager.h"
#include "../../engine/Graphics/Text/FontManager.h"
#include "../../engine/Graphics/Text/TextRenderer.h"
#include "../../engine/Graphics/Model/ModelManager.h"
#include "../Scene/SceneFactory.h"
#include "../Scene/TitleScene.h"
#include "HitchDetector.h"
#include "../Audio/GameSound.h"
using namespace dawnEngine;



void Game::Initialize() {
	// 1. 基盤システムの初期化
	winApp_ = std::make_unique<WinApp>();
	winApp_->Initialize(L"Dawn", L"1.0");
	DirectXCommon::GetInstance()->Initialize(winApp_.get());
	Input::GetInstance()->Initialize(GetModuleHandle(nullptr), winApp_->GetHwnd());
	// アプリ層からWinキー誤爆防止（DISCL_NOWINKEY）を有効にしたい場合は以下を呼ぶ
	// Input::GetInstance()->SetWinKeyDisabled(true);

	srvManager_ = std::make_unique<SrvManager>();
	srvManager_->Initialize(DirectXCommon::GetInstance());

	// 2. マネージャ類の初期化
	SpriteCommon::GetInstance()->Initialize(DirectXCommon::GetInstance());
	TextureManager::GetInstance()->Initialize(DirectXCommon::GetInstance(), srvManager_.get());
	ModelManager::GetInstance()->Initialize(DirectXCommon::GetInstance(), srvManager_.get());
	CameraManager::GetInstance()->Initialize();
	ParticleManager::GetInstance()->Initialize(DirectXCommon::GetInstance(), srvManager_.get());
	GPUParticleManager::GetInstance()->Initialize(DirectXCommon::GetInstance(), srvManager_.get());

	Object3dCommon::GetInstance()->Initialize(DirectXCommon::GetInstance());
	SkyboxCommon::GetInstance()->Initialize(DirectXCommon::GetInstance(), srvManager_.get());
	PrimitiveModel::GetInstance()->Initialize(DirectXCommon::GetInstance());
	AeroVaporMeshRenderer::GetInstance()->Initialize(DirectXCommon::GetInstance(), srvManager_.get());
	AudioManager::GetInstance()->Initialize();
	GameSound::GetInstance()->Initialize();

	FontManager::GetInstance()->Initialize();
	TextRenderer::GetInstance()->Initialize(SpriteCommon::GetInstance());
	// ゲーム全体で文字描画によるD3D12バッファ生成ヒッチを防ぐため3000個を一括プリウォーム
	TextRenderer::GetInstance()->PrewarmPool(3000);

	// 非同期処理による軽量化：全コアを使ったマルチスレッド並列フォントラスタライズ
	std::vector<FontLoadRequest> fontRequests = {
		{ "Roboto", "C:/Windows/Fonts/msgothic.ttc", 96.0f },
		{ "Consolas", "C:/Windows/Fonts/consolab.ttf", 64.0f },
		{ "TitleJp", "C:/Windows/Fonts/meiryob.ttc", 96.0f },
		{ "HackGen", "assets/fonts/HackGen-Bold.ttf", 48.0f },
		{ "HackGenRegular", "assets/fonts/HackGen-Regular.ttf", 36.0f },
		{ "HackGenConsole", "assets/fonts/HackGenConsole-Bold.ttf", 48.0f }
	};
	FontManager::GetInstance()->LoadFontsParallel(fontRequests);

	// マルチスレッド並列モデルロード：全CPUコアを活用してAssimpパースを同時並列実行
	std::vector<std::string> modelRequests = {
		"Resources/models/m21_wg.gltf",
		"Resources/models/m21.gltf",
		"Resources/models/m15.gltf",
		"Resources/models/m21_crashed.gltf",
		"Resources/models/title/Tunnel.obj",
		"Resources/models/title/Tunnel_road.obj",
		"Resources/models/title/Tunnel_guide.obj",
		"Resources/models/title/Tunnel_rotate.obj",
		"models/sphere.obj",
		"models/plane.gltf",
		"models/plane.obj",
		"models/terrain.obj"
	};
	ModelManager::GetInstance()->LoadModelsParallel(modelRequests);

	imguiManager_ = std::make_unique<ImGuiManager>();
	imguiManager_->Initialize(winApp_.get(), DirectXCommon::GetInstance(), srvManager_.get());

	// 4. ポストエフェクト初期化
	DirectXCommon::GetInstance()->SetupRenderTextureSRV(srvManager_.get());
	DirectXCommon::GetInstance()->SetupDepthTextureSRV(srvManager_.get());
	PostEffect::GetInstance()->Initialize(DirectXCommon::GetInstance(), srvManager_.get());

	// 5. シーンマネージャの生成
	sceneManager_ = std::make_unique<SceneManager>(std::make_unique<SceneFactory>()); // 内部で初期シーンの Initialize が走る

	// 全シーン事前ウォームアップ
	sceneManager_->PrewarmAllScenes();

#ifdef USE_IMGUI
	// 6. Win32 ネイティブ UIエディタ別ウィンドウの初期化
	UIEditorWindow::GetInstance()->Initialize(winApp_->GetHwnd());
#endif
}

void Game::Update() {
	// システムの更新
	Input::GetInstance()->Update();
	FontManager::GetInstance()->Update();
	imguiManager_->Begin();

	sceneManager_->Update();
	// カメラ更新
	CameraManager::GetInstance()->Update();



	ParticleManager::GetInstance()->Update();
	AudioManager::GetInstance()->Update();
	GameSound::GetInstance()->Update(1.0f / 60.0f);


#ifdef USE_IMGUI

	ImGui::Begin("Camera Controls");

	// アクティブなカメラを取得
	Camera* camera = CameraManager::GetInstance()->GetActiveCamera();
	if (camera) {
		// 現在の値を取得
		Vector3 rotate = camera->GetRotate();
		Vector3 translate = camera->GetTranslate();

		// 第3引数は感度です
		ImGui::DragFloat3("Rotate", &rotate.x, 0.01f);
		ImGui::DragFloat3("Translate", &translate.x, 0.1f);

		// 変更した値をカメラにセットし直す
		camera->SetRotate(rotate);
		camera->SetTranslate(translate);
	}
	ImGui::Separator();
	if (PostEffect* postEffect = PostEffect::GetInstance()) {
		bool toneMap = postEffect->IsToneMappingEnabled();
		if (ImGui::Checkbox("Tone Mapping (ACES)", &toneMap)) {
			postEffect->SetToneMappingEnabled(toneMap);
		}
		float exposure = postEffect->GetExposure();
		if (ImGui::SliderFloat("Exposure", &exposure, 0.10f, 3.00f, "%.2f")) {
			postEffect->SetExposure(exposure);
		}
	}
	ImGui::End();
#endif // USE_IMGUI

	// ヒッチ＆フレームタイム監視パネル
	HitchDetector::GetInstance()->DrawImGui();

#ifdef USE_IMGUI
	// Win32 ネイティブ UIエディタの更新
	UIEditorWindow::GetInstance()->Update();

	// F1キーでエディタウィンドウの表示/非表示切り替え
	if (Input::GetInstance()->TriggerKey(DIK_F1)) {
		UIEditorWindow::GetInstance()->Toggle();
	}
#endif

	// Escキーによる強制終了は無効化
	// if (Input::GetInstance()->TriggerKey(DIK_ESCAPE)) {
	// 	endRequest_ = true;
	// }
}

void Game::Draw() {
	// 描画前処理
	DirectXCommon::GetInstance()->PreDraw();
	srvManager_->PreDraw();
	PrimitiveModel::GetInstance()->Reset(); // プリミティブの描画カウントをリセット
	AeroVaporMeshRenderer::GetInstance()->Reset();
	// 3Dオブジェクト・パーティクル描画
	Object3dCommon::GetInstance()->SetupCommonState();
	sceneManager_->Draw();
	ParticleManager::GetInstance()->Draw();

	// 描画後処理
	DirectXCommon::GetInstance()->PostDraw();

	// 2D UI・テキスト描画
	SpriteCommon::GetInstance()->SetupCommonState();
	sceneManager_->DrawUI();
	TextRenderer::GetInstance()->Draw();

	imguiManager_->End();

	// フレーム終了処理
	DirectXCommon::GetInstance()->EndFrame();


}

void Game::Run() {
	// メインループ
	while (true) {
		if (winApp_->ProcessMessage()) {
			break;
		}

		// ヒッチ監視
		HitchDetector::GetInstance()->OnBeginFrame();

		// ゲーム更新
		Update();

		// 終了リクエストが来たら抜ける
		if (IsEndRequest()) {
			break;
		}

		// 描画
		Draw();
	}
}

void Game::Finalize() {
	// 1. GPUの完了を待機
	DirectXCommon::GetInstance()->FlushTextureUploads();
	DirectXCommon::GetInstance()->WaitForGPU();

	// 2. シーンを先に解放し、タイトル静的リソースキャッシュもグラフィックス基盤破棄前にクリーンアップ
	sceneManager_.reset();
	TitleScene::ClearStaticCache();

	// 3. ImGuiの終了処理と解放
	if (imguiManager_) {
		imguiManager_->Finalize();
		imguiManager_.reset();
	}

	// 4. マネージャ・シングルトン類の終了処理
	GameSound::GetInstance()->Finalize();
	AudioManager::GetInstance()->Finalize();
	ModelManager::GetInstance()->Finalize();
	TextureManager::GetInstance()->Finalize();  // テクスチャクリア
	CameraManager::GetInstance()->Finalize();
	ParticleManager::GetInstance()->Finalize();
	GPUParticleManager::GetInstance()->Finalize();

	TextRenderer::GetInstance()->Finalize();
	FontManager::GetInstance()->Finalize();

	AeroVaporMeshRenderer::GetInstance()->Finalize();
	PrimitiveModel::GetInstance()->Finalize();
	SkyboxCommon::GetInstance()->Finalize();
	Object3dCommon::GetInstance()->Finalize();
	SpriteCommon::GetInstance()->Finalize();
	PostEffect::GetInstance()->Finalize();

	// 5. SRVマネージャの終了処理
	srvManager_->Finalize();
	srvManager_.reset();

	// 6. 基盤システムの終了処理
	DirectXCommon::GetInstance()->Finalize();

#ifdef USE_IMGUI
	// 7. UIエディタウィンドウの終了
	UIEditorWindow::GetInstance()->Finalize();
#endif

	// 8. ウィンドウの終了処理
	if (winApp_) {
		winApp_->Finalize();
		winApp_.reset();
	}
}
