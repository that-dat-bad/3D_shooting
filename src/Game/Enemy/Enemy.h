#pragma once
#include <memory>
#include <string>
#include "BehaviorTree/BehaviorTree.h"
#include "../../engine/base/Math/MyMath.h"
#include "../../engine/Graphics/Model/Object3d.h"
#include "../../engine/Physics/ICollisionBody.h"
#include "../../engine/Physics/CollisionConfig.h"
#include "../FlightModel/FlightModel.h"
#include "../FlightModel/Payload/Gunpod.h"
#include "../Bullet/BulletManager.h"
#include "../FlightModel/MouseAimController.h"
#include "../Graphics/AircraftVisualModel.h"
#include "../Graphics/Afterburner.h"
#include "../System/Waypoint.h"
#include "../System/GameResult.h"

class Bullet;
namespace dawnEngine { class EffectHandle; }
class TerrainChunkManager;

namespace EnemyWaypointDefaults {
	inline constexpr size_t kInitialWaypointIndex = 0;
	inline constexpr size_t kWaypointStep = 1;
	inline constexpr int kMuzzleFlashSkipModulo = 2;
	inline constexpr int kEvenRemainder = 0;
	inline constexpr float kZero = 0.0f;
	inline constexpr float kUnit = 1.0f;
	inline constexpr float kKmhPerMeterPerSec = 3.6f;
	inline constexpr float kWaypointCaptureRadiusMeters = 85.0f;
	inline constexpr float kMinTargetDirectionLength = 0.001f;
	inline constexpr float kMinThrottle = 0.25f;
	inline constexpr float kMaxThrottle = 1.00f;
	inline constexpr float kBaseCruiseThrottle = 0.72f;
	inline constexpr float kThrottleSpeedErrorGain = 0.025f;
	inline constexpr float kDefaultWaypointSpeedKmh = 280.0f;
	inline constexpr float kOpportunisticFireRangeMeters = 850.0f;
	inline constexpr float kOpportunisticFireDotThreshold = 0.980f;
	inline constexpr float kMuzzleForwardOffset = 8.0f;
	inline constexpr float kBulletMuzzleSpeed = 500.0f;
	inline constexpr float kBulletDamage = 10.0f;
	inline constexpr float kMuzzleFlashDuration = 0.08f;
}

namespace dawnEngine { class Object3dCommon; }
namespace dawnEngine { class Camera; }

namespace AI {
	class BehaviorTree;
}

enum class AIType {
	ChaseAttack,
	CruiseEvade,
	FollowWaypoint,
	AllyWingman,
	CanyonDrone,
	CanyonWesternFighter,
	BarrageBalloon
};

enum class TypeBState {
	Cruising,
	Evading
};

// 空中ターゲット
class Enemy : public dawnEngine::ICollisionBody3D {
public:
	Enemy();
	~Enemy();

	// 初期化
	// position: 配置座標
	// modelPath: モデルファイルパス
	// maxHealth: 最大HP
	// airframeData: 機体パラメータ
	// engineData: エンジンパラメータ
	// gunpodData: ガンポッドパラメータ
	// playerFlightModel: 自機のフライトモデル
	// bulletManager: 弾丸マネージャー
	// aiType: AI挙動タイプ
	// behaviorTreeJson: ビヘイビアツリーJSON
	void Initialize(
		const MyMath::Vector3& position, 
		const std::string& modelPath, 
		float maxHealth,
		const AirframeData& airframeData,
		const EngineData& engineData,
		const GunPodData& gunpodData,
		FlightModel* playerFlightModel,
		BulletManager* bulletManager,
		AIType aiType = AIType::ChaseAttack,
		const std::string& behaviorTreeJson = "",
		const std::string& colliderModelPath = ""
	);

	// 更新
	void Update(float deltaTime);

	// 描画
	void Draw();
	void DrawEffects(dawnEngine::Camera* camera = nullptr);

	// ダメージ処理
	// damage: ダメージ量
	void TakeDamage(float damage);

	// ミサイル直撃・爆風ダメージ処理
	void ApplyMissileDamage(float damage, const MyMath::Vector3& hitPos);

	// ウェイポイントパス設定
	void SetWaypointPath(const WaypointPath& path);

	// 地形・僚機ターゲット参照設定
	void SetTerrainChunkManager(TerrainChunkManager* terrain) { terrain_ = terrain; }
	void SetTargetEnemy(Enemy* target) { targetEnemy_ = target; }

	// 峡谷中心X評価
	static float EvaluateCanyonCenterX(float worldZ);

	// === アクセッサ ===
	bool IsAlive() const { return isAlive_; }
	bool IsAlly() const { return aiType_ == AIType::AllyWingman; }
	void SetTacticalFaction(TacticalFaction faction) { hasFactionOverride_ = true; factionOverride_ = faction; }
	TacticalFaction GetTacticalFaction() const {
		if (hasFactionOverride_) {
			return factionOverride_;
		}
		if (aiType_ == AIType::AllyWingman) {
			return TacticalFaction::Ally;
		}
		if (aiType_ == AIType::CanyonWesternFighter) {
			return TacticalFaction::Unknown;
		}
		return TacticalFaction::Enemy;
	}
	bool IsAircraftForDebrief() const { return aiType_ != AIType::BarrageBalloon; }
	MyMath::Vector3 GetTrajectoryForward() const { return useVisualOrientation_ ? visualForward_ : flightModel_.GetForwardDirection(); }
	MyMath::Vector3 GetTrajectoryUp() const { return useVisualOrientation_ ? visualUp_ : flightModel_.GetUpDirection(); }
	bool IsRenderActive() const { return isAlive_ || (isDownedSpiral_ && !isCrashedFloor_); }
	bool IsInDivePass() const { return isInDivePass_; }
	bool IsDownedSpiral() const { return isDownedSpiral_; }
	float GetPortWingHpRatio() const { return portWingMaxHp_ > 0.0f ? (portWingHp_ / portWingMaxHp_) : 0.0f; }
	float GetStbdWingHpRatio() const { return stbdWingMaxHp_ > 0.0f ? (stbdWingHp_ / stbdWingMaxHp_) : 0.0f; }
	float GetEngineHpRatio() const { return engineCoreMaxHp_ > 0.0f ? (engineCoreHp_ / engineCoreMaxHp_) : 0.0f; }
	int GetBrokenPartIndex() const { return brokenPart_; }
	bool ConsumeHitMarkerTriggered() {
		bool triggered = hitMarkerTriggered_;
		hitMarkerTriggered_ = false;
		return triggered;
	}
	std::string ConsumeBrokenPartLog() {
		std::string log = std::move(pendingBrokenPartLog_);
		pendingBrokenPartLog_.clear();
		return log;
	}
	MyMath::Vector3 GetPosition() const { return flightModel_.GetPosition(); }
	float GetCollisionRadius() const { return collisionRadius_; }
	float GetHealth() const { return health_; }
	float GetMaxHealth() const { return maxHealth_; }
	FlightModel& GetFlightModel() { return flightModel_; }
	const FlightModel& GetFlightModel() const { return flightModel_; }
	AIType GetAIType() const { return aiType_; }
	TypeBState GetTypeBState() const { return typeBState_; }
	const char* GetTypeBStateString() const {
		return typeBState_ == TypeBState::Cruising ? "Cruising" : "Evading";
	}

	// === ビヘイビアツリー連携・状況取得ヘルパー ===
	float GetHealthRatio() const { return (maxHealth_ > 0.0f) ? (health_ / maxHealth_) : 0.0f; }
	bool IsPlayerValid() const { return playerFlightModel_ != nullptr; }
	MyMath::Vector3 GetPlayerPosition() const;
	MyMath::Vector3 GetPlayerVelocity() const;
	float GetDistanceToPlayer() const;
	MyMath::Vector3 GetDirectionToPlayer() const;
	MyMath::Vector3 GetVelocity() const { return flightModel_.GetVelocity(); }
	MyMath::Vector3 GetForward() const { return flightModel_.GetForwardDirection(); }
	float GetSpeed() const { return flightModel_.GetSpeed(); }

	// === ビヘイビアツリー操縦・射撃インターフェース ===
	void SetAimTargetDirection(const MyMath::Vector3& targetDir, float deltaTime);
	void SetThrottleInput(float throttle) { flightModel_.SetThrottleInput(throttle); }
	bool TryFireGunpod(const MyMath::Vector3& targetLeadDir, float maxDistance = 1000.0f);

	// === ウェイポイント・巡航関連 ===
	const std::vector<Waypoint>& GetWaypointPoints() const { return waypointPoints_; }
	bool GetWaypointIsLoop() const { return waypointIsLoop_; }
	size_t GetCurrentWaypointIndex() const { return currentWaypointIndex_; }
	void SetCurrentWaypointIndex(size_t index) { currentWaypointIndex_ = index; }
	void AdvanceWaypoint();
	const MyMath::Vector3& GetCruiseDirection() const { return cruiseDirection_; }
	void SetCruiseDirection(const MyMath::Vector3& dir) { cruiseDirection_ = dir; }

	// === 実行中ビヘイビア名 ===
	const char* GetActiveBehaviorName() const { return activeBehaviorName_; }
	void SetActiveBehaviorName(const char* name) { activeBehaviorName_ = name; }
	AI::BehaviorTree* GetBehaviorTree() { return behaviorTree_.get(); }
	const std::string& GetBehaviorTreeJson() const { return behaviorTreeJson_; }
	void SetBehaviorTreeJson(const std::string& json);
	void RebuildBehaviorTree();

	// === ICollisionBody3D 実装 ===
	dawnEngine::SphereCollider GetSphereCollider() const override {
		return { flightModel_.GetPosition(), collisionRadius_ };
	}
	uint32_t GetCollisionAttribute() const override { return dawnEngine::CollisionAttribute::kEnemy; }
	uint32_t GetCollisionMask() const override { return dawnEngine::CollisionMask::kEnemy; }
	bool RefineCollision(const dawnEngine::ICollisionBody3D* other) const override;
	void OnCollision(dawnEngine::ICollisionBody3D* other) override;
	bool IsCollisionActive() const override { return isAlive_ && !IsAlly() && !isInDivePass_; }

private:
	bool TestCanyonWesternBulletMeshHit(
		const Bullet* bullet,
		MeshHitResult* outLocalHit = nullptr,
		MyMath::Vector3* outWorldHitPos = nullptr
	) const;
	// AI更新
	void UpdateAI(float deltaTime);
	void UpdateAllyWingman(float deltaTime);
	void UpdateCanyonDrone(float deltaTime);
	void UpdateCanyonWesternFighter(float deltaTime);
	void UpdateDownedSpiral(float deltaTime);
	void TriggerWesternStructuralBreak(int partIndex);
	float QueryTerrainY(float worldX, float worldZ) const;

	// 物理モデルとAIコントローラー
	FlightModel flightModel_;
	MouseAimController aimController_;
	GunPod gunpod_;

	// 参照ポインタ
	FlightModel* playerFlightModel_ = nullptr;
	BulletManager* bulletManager_ = nullptr;
	TerrainChunkManager* terrain_ = nullptr;
	Enemy* targetEnemy_ = nullptr;

	float health_ = 0.0f;
	float maxHealth_ = 0.0f;
	bool isAlive_ = true;
	bool hitMarkerTriggered_ = false;

	// 衝突判定用の半径
	float collisionRadius_ = 5.0f;

	// エフェクト関連
	float muzzleFlashTimer_ = 0.0f;
	int muzzleFlashCount_ = 0;

	// 描画用3Dオブジェクト
	std::unique_ptr<dawnEngine::Object3d> object3d_ = nullptr;
	AircraftVisualModel visualModel_;
	bool useVisualModel_ = false;
	std::unique_ptr<Afterburner> afterburner_ = nullptr;
	uint32_t ringTexIndex_ = 0;

	// 特殊機体・演出用状態
	float specialAnimTimer_ = 0.0f;
	float specialPhaseTimer_ = 0.0f;
	MyMath::Vector3 specialPos_{};
	MyMath::Vector3 specialVel_{};
	MyMath::Vector3 specialForward_{ 0.0f, 0.0f, 1.0f };
	float specialRollRad_ = 0.0f;
	MyMath::Vector3 visualForward_{ 0.0f, 0.0f, 1.0f };
	MyMath::Vector3 visualUp_{ 0.0f, 1.0f, 0.0f };
	bool useVisualOrientation_ = false;
	bool hasFactionOverride_ = false;
	TacticalFaction factionOverride_ = TacticalFaction::Enemy;
	float specialFireTimer_ = 0.0f;
	MyMath::Vector3 lastWingTipL_{};
	MyMath::Vector3 lastWingTipR_{};
	bool hasLastWingTips_ = false;

	float droneCruiseZ_ = 0.0f;
	float droneCurrentSpeed_ = 26.0f;
	float droneSmoothedGroundY_ = -485.0f;
	float droneRotorAngle_ = 0.0f;

	bool isInDivePass_ = false;
	bool isDownedSpiral_ = false;
	bool isCrashedFloor_ = false;
	MyMath::Vector3 diveStartPos_{};
	MyMath::Vector3 diveMidPos_{};
	MyMath::Vector3 diveEndPos_{};
	float westernStrafeTimer_ = 0.0f;
	float westernCruiseZ_ = 0.0f;
	float westernCurrentSpeed_ = 68.0f;
	float westernWeavePhaseX_ = 0.0f;
	float westernWeavePhaseY_ = 0.0f;
	float westernSmoothedGroundY_ = -485.0f;
	float portWingHp_ = 45.0f;
	float portWingMaxHp_ = 45.0f;
	float stbdWingHp_ = 45.0f;
	float stbdWingMaxHp_ = 45.0f;
	float engineCoreHp_ = 50.0f;
	float engineCoreMaxHp_ = 50.0f;
	int brokenPart_ = 0; // 0: None, 1: PortWing, 2: StbdWing, 3: EngineCore
	std::string pendingBrokenPartLog_;
	dawnEngine::EffectHandle* damageSmokeEffect_ = nullptr;
	dawnEngine::EffectHandle* crashPlumeEffect_ = nullptr;

	// AI設定・ステート
	AIType aiType_ = AIType::ChaseAttack;
	TypeBState typeBState_ = TypeBState::Cruising;
	MyMath::Vector3 anchoredPosition_{};
	MyMath::Vector3 cruiseDirection_ = { 0.0f, 0.0f, 1.0f };
	std::vector<Waypoint> waypointPoints_;
	bool waypointIsLoop_ = false;
	size_t currentWaypointIndex_ = EnemyWaypointDefaults::kInitialWaypointIndex;

	// ビヘイビアツリー管理
	std::string behaviorTreeJson_ = "";
	std::unique_ptr<AI::BehaviorTree> behaviorTree_;
	const char* activeBehaviorName_ = "WaitPatrol";
};
