#pragma once
#include <string>
#include <cstdint>
#include "../base/Math/MyMath.h"

namespace dawnEngine {

// ============================================================
// 3D コライダー
// ============================================================

/// <summary>
/// コライダーの種類
/// </summary>
enum class ColliderType3D {
	kSphere,
	kAABB,
};

/// <summary>
/// 球コライダー
/// </summary>
struct SphereCollider {
	MyMath::Vector3 center;
	float radius = 1.0f;
};

/// <summary>
/// AABBコライダー
/// </summary>
struct AABBCollider {
	MyMath::Vector3 min;
	MyMath::Vector3 max;
};

/// <summary>
/// レイ構造体
/// </summary>
struct Ray {
	MyMath::Vector3 origin = { 0.0f, 0.0f, 0.0f };
	MyMath::Vector3 direction = { 0.0f, 0.0f, 1.0f }; // 正規化推奨
	float maxDistance = 10000.0f;
};

/// <summary>
/// レイキャストヒット結果情報
/// </summary>
struct RaycastHit {
	bool hit = false;
	float distance = 0.0f;
	MyMath::Vector3 point = { 0.0f, 0.0f, 0.0f };
	MyMath::Vector3 normal = { 0.0f, 1.0f, 0.0f };
	std::string nodeName;
	uint32_t triangleIndex = 0;
};

// ============================================================
// 2D コライダー
// ============================================================

/// <summary>
/// コライダーの種類
/// </summary>
enum class ColliderType2D {
	kCircle,
	kRect,
};

/// <summary>
/// 円コライダー
/// </summary>
struct CircleCollider {
	Vector2 center;
	float radius = 1.0f;
};

/// <summary>
/// 矩形コライダー
/// </summary>
struct RectCollider {
	Vector2 min;
	Vector2 max;
};
} // namespace dawnEngine
