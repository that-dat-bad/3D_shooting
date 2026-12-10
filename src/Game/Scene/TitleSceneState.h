#pragma once

class TitleScene;

// タイトルシーン状態基底インターフェース (State Pattern)
class ITitleSceneState {
public:
	virtual ~ITitleSceneState() = default;

	virtual const char* GetName() const = 0;
	virtual void OnEnter(TitleScene& scene) { (void)scene; }
	virtual void OnExit(TitleScene& scene) { (void)scene; }
	virtual void UpdatePre3D(TitleScene& scene, float dt) { (void)scene; (void)dt; }
	virtual void Update(TitleScene& scene, float dt) = 0;
	virtual void DrawUI(TitleScene& scene) = 0;

	virtual bool ShouldPlayTitleBgm() const { return true; }
	virtual bool ShouldSkip3DDraw() const { return false; }
	virtual bool UsesCrashedNoiseSkyOnly() const { return false; }
	virtual bool IsSortieSequence() const { return false; }
};

// ドローン監視視点状態
class TitleDroneViewState : public ITitleSceneState {
public:
	const char* GetName() const override { return "DroneView"; }
	void OnEnter(TitleScene& scene) override;
	void UpdatePre3D(TitleScene& scene, float dt) override;
	void Update(TitleScene& scene, float dt) override;
	void DrawUI(TitleScene& scene) override;
	bool UsesCrashedNoiseSkyOnly() const override { return true; }
};

// ウィンドウ最小化・閉じる演出状態
class TitleWindowCloseState : public ITitleSceneState {
public:
	const char* GetName() const override { return "WindowClose"; }
	void OnEnter(TitleScene& scene) override;
	void UpdatePre3D(TitleScene& scene, float dt) override;
	void Update(TitleScene& scene, float dt) override;
	void DrawUI(TitleScene& scene) override;
};

// コンソールブート・プリロード状態
class TitleConsoleBootState : public ITitleSceneState {
public:
	const char* GetName() const override { return "ConsoleBoot"; }
	void OnEnter(TitleScene& scene) override;
	void UpdatePre3D(TitleScene& scene, float dt) override;
	void Update(TitleScene& scene, float dt) override;
	void DrawUI(TitleScene& scene) override;
	bool ShouldSkip3DDraw() const override { return true; }
};

// クリア復帰時の再認証演出状態
class TitleReAuthenticationState : public ITitleSceneState {
public:
	const char* GetName() const override { return "ReAuthentication"; }
	void OnEnter(TitleScene& scene) override;
	void Update(TitleScene& scene, float dt) override;
	void DrawUI(TitleScene& scene) override;
};

// OSデスクトップ・メインメニュー状態
class TitleMenuState : public ITitleSceneState {
public:
	const char* GetName() const override { return "Menu"; }
	void OnEnter(TitleScene& scene) override;
	void UpdatePre3D(TitleScene& scene, float dt) override;
	void Update(TitleScene& scene, float dt) override;
	void DrawUI(TitleScene& scene) override;
};

// 出撃シーケンス状態
class TitleSortieSequenceState : public ITitleSceneState {
public:
	const char* GetName() const override { return "SortieSequence"; }
	void OnEnter(TitleScene& scene) override;
	void Update(TitleScene& scene, float dt) override;
	void DrawUI(TitleScene& scene) override;
	bool ShouldPlayTitleBgm() const override { return false; }
	bool IsSortieSequence() const override { return true; }
};
