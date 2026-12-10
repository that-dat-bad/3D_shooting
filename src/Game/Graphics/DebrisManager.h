#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>
#include "../../engine/Graphics/Model/Model.h"
#include "../../engine/Graphics/Model/Object3d.h"
#include "math/MyMath.h"

namespace dawnEngine { class Object3dCommon; }
namespace dawnEngine { class Camera; }

struct DebrisSpawnOptions {
	float lifetime = 6.0f;
	float drag = 0.65f;
	float gravity = 9.81f;
	float spinMin = -6.0f;
	float spinMax = 6.0f;
	float randomVelocitySpread = 2.5f;
	bool emitSmoke = true;
	float smokeDuration = 6.0f;
	bool lightSmoke = false;
};

// 切断・破壊されたパーツの破片物理オブジェクト
struct DebrisObject {
	std::unique_ptr<dawnEngine::Model> ownedModel;
	std::unique_ptr<dawnEngine::Object3d> object;
	Matrix4x4 initialWorldMatrix = Identity4x4();
	Vector3 position{};
	Vector3 rotation{};
	Quaternion spinOrientation = { 0.0f, 0.0f, 0.0f, 1.0f };
	Vector3 velocity{};
	Vector3 angularVelocity{};
	Vector3 scale = { 1.0f, 1.0f, 1.0f };

	float radius = 0.25f;
	float age = 0.0f;
	float lifetime = 6.0f;
	float maxLifetime = 6.0f;
	float drag = 0.65f;         // 空気抵抗
	float gravity = 9.81f;      // 重力加速度
	float emitSmokeTimer = 0.0f;
	float shedTimer = 0.0f;
	bool emitSmoke = true;
	float smokeDuration = 6.0f;
	bool lightSmoke = false;
	float groundSparkCooldown = 0.0f;

	void Update(float deltaTime, const std::function<float(float, float)>& groundHeightQuery);
	void Draw();
	bool IsDead() const { return lifetime <= 0.0f; }
};

// 破片オブジェクトの一括管理・物理シミュレーションクラス
class DebrisManager {
private:
	struct PassKey {};

public:
	static DebrisManager* GetInstance();

	explicit DebrisManager(PassKey) {}
	~DebrisManager() = default;

	void Initialize(dawnEngine::Object3dCommon* object3dCommon, dawnEngine::Camera* camera);
	void Update(float deltaTime);
	void Draw();
	void Clear();

	void SetGroundHeightQuery(std::function<float(float, float)> query) {
		groundHeightQuery_ = std::move(query);
	}

	// 破片を生成してワールドへ放出
	// model: 破片用モデル
	// initialWorldMatrix: 切り離された瞬間のワールド行列
	// baseVelocity: 機体の現在速度
	// ejectionForce: 散乱方向の追加力
	// targetNodeName: 描画対象ノード名
	void SpawnDebris(dawnEngine::Model* model, const Matrix4x4& initialWorldMatrix, const Vector3& baseVelocity, const Vector3& ejectionForce, const std::string& targetNodeName = "");

	// 指定ノード／ボーン群をCPUベイク＋重心中心化した独立モデルとして切り離し放出
	bool SpawnDetachedPart(
		dawnEngine::Model* sourceModel,
		const Matrix4x4& sourceWorldMatrix,
		const std::vector<std::string>& targetNodeNames,
		const std::unordered_set<std::string>& includeBoneNames,
		const std::unordered_set<std::string>& excludeBoneNames,
		const Vector3& baseVelocity,
		const Vector3& ejectionForce,
		const DebrisSpawnOptions& options = {},
		Vector3* outWorldPivot = nullptr);

private:
	static constexpr size_t kMaxDebrisCount = 24;

	struct RetiredDebris {
		std::unique_ptr<DebrisObject> debris;
		uint32_t framesRemaining = 3;
	};

	void RetireDebris(std::unique_ptr<DebrisObject> debris);
	void TickRetiredDebris();

	DebrisManager(const DebrisManager&) = delete;
	DebrisManager& operator=(const DebrisManager&) = delete;

	static std::unique_ptr<DebrisManager> sInstance_;

	dawnEngine::Object3dCommon* object3dCommon_ = nullptr;
	dawnEngine::Camera* camera_ = nullptr;
	std::function<float(float, float)> groundHeightQuery_;
	std::vector<std::unique_ptr<DebrisObject>> debrisList_;
	std::vector<RetiredDebris> retiredDebris_;
};
