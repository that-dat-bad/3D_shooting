#pragma once

class StageScene;

// ゲームオーバー・クリア演出シーケンス識別子
enum class StageEndSequence {
	kNone,
	// ゲームオーバー演出
	kGameOverCritical,      // HUD赤反転、警告点滅
	kGameOverSignalLost,    // シグナルロスト演出
	kGameOverCrtShutdown,   // CRT電源切断演出
	// 時間切れ離脱演出
	kTimeOverAbort,         // 離脱指示
	kTimeOverWithdraw,      // 急上昇加速離脱
	// ステージクリア演出
	kClearHudShutdown,      // HUD順次消去
	kClearAutopilotReturn,  // オートパイロット離脱
	kClearTacticalMapZoom   // 戦術マップ演出
};

// ステージ終了シーケンス状態基底インターフェース (State Pattern)
class IStageEndSequenceState {
public:
	virtual ~IStageEndSequenceState() = default;

	virtual void OnEnter(StageScene& scene) { (void)scene; }
	virtual void OnExit(StageScene& scene) { (void)scene; }
	virtual void Update(StageScene& scene, float dt) = 0;
	virtual void DrawUI(StageScene& scene) = 0;
	virtual StageEndSequence GetSequenceId() const = 0;
};

// 通常状態 (終了シーケンス非アクティブ)
class StageEndNoneState : public IStageEndSequenceState {
public:
	void Update(StageScene& scene, float dt) override;
	void DrawUI(StageScene& scene) override;
	StageEndSequence GetSequenceId() const override { return StageEndSequence::kNone; }
};

// ゲームオーバー系共通基底クラス (墜落物理・炎上トレイル共有)
class StageGameOverBaseState : public IStageEndSequenceState {
protected:
	void UpdateCrashPhysicsAndEffects(StageScene& scene, float dt);
	void DrawSignalLostOverlay(StageScene& scene, float degradeT, int sigPct);
};

// ゲームオーバー Phase 1: 操縦不能・警告点滅
class StageGameOverCriticalState : public StageGameOverBaseState {
public:
	void Update(StageScene& scene, float dt) override;
	void DrawUI(StageScene& scene) override;
	StageEndSequence GetSequenceId() const override { return StageEndSequence::kGameOverCritical; }
};

// ゲームオーバー Phase 2: 通信減衰・途絶
class StageGameOverSignalLostState : public StageGameOverBaseState {
public:
	void Update(StageScene& scene, float dt) override;
	void DrawUI(StageScene& scene) override;
	StageEndSequence GetSequenceId() const override { return StageEndSequence::kGameOverSignalLost; }
};

// ゲームオーバー Phase 3: CRT電源切断
class StageGameOverCrtShutdownState : public StageGameOverBaseState {
public:
	void Update(StageScene& scene, float dt) override;
	void DrawUI(StageScene& scene) override;
	StageEndSequence GetSequenceId() const override { return StageEndSequence::kGameOverCrtShutdown; }
};

// 時間切れ離脱 Phase 1: 水平復帰・離脱指示
class StageTimeOverAbortState : public IStageEndSequenceState {
public:
	void Update(StageScene& scene, float dt) override;
	void DrawUI(StageScene& scene) override;
	StageEndSequence GetSequenceId() const override { return StageEndSequence::kTimeOverAbort; }
};

// 時間切れ離脱 Phase 2: 急上昇加速離脱
class StageTimeOverWithdrawState : public IStageEndSequenceState {
public:
	void Update(StageScene& scene, float dt) override;
	void DrawUI(StageScene& scene) override;
	StageEndSequence GetSequenceId() const override { return StageEndSequence::kTimeOverWithdraw; }
};

// ステージクリア Phase 1: HUD順次消去
class StageClearHudShutdownState : public IStageEndSequenceState {
public:
	void Update(StageScene& scene, float dt) override;
	void DrawUI(StageScene& scene) override;
	StageEndSequence GetSequenceId() const override { return StageEndSequence::kClearHudShutdown; }
};

// ステージクリア Phase 2: オートパイロット上昇離脱
class StageClearAutopilotReturnState : public IStageEndSequenceState {
public:
	void Update(StageScene& scene, float dt) override;
	void DrawUI(StageScene& scene) override;
	StageEndSequence GetSequenceId() const override { return StageEndSequence::kClearAutopilotReturn; }
};

// ステージクリア Phase 3: 戦術マップ移行
class StageClearTacticalMapZoomState : public IStageEndSequenceState {
public:
	void Update(StageScene& scene, float dt) override;
	void DrawUI(StageScene& scene) override;
	StageEndSequence GetSequenceId() const override { return StageEndSequence::kClearTacticalMapZoom; }
};
