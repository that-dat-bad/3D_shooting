#include "DamageModel.h"
#include <cstdint>
#include "../../engine/Physics/Collision3DManager.h"
#include <cmath>
#include <algorithm>
#include <cstdlib>
using namespace dawnEngine;

// ============================================================
// 定数
// ============================================================
namespace {
	constexpr float kFireDPS = 2.0f;             // 火災ダメージ
	constexpr float kFireSpreadChance = 0.05f;   // 火災拡散確率
	constexpr float kFireExtinguishSpeed = 166.0f; // 消火可能な最低速度

	// 素材別のダメージ軽減率
	float GetMaterialDamageReduction(ArmorMaterial mat) {
		switch (mat) {
		case ArmorMaterial::Dural:     return 1.0f;   // ジュラルミン: 軽減なし
		case ArmorMaterial::Steel:     return 0.8f;   // 鉄鋼: 20%軽減
		case ArmorMaterial::Armor:     return 0.5f;   // 装甲: 50%軽減
		case ArmorMaterial::Protected: return 0.7f;   // 保護系統: 30%軽減
		}
		return 1.0f;
	}

	// 簡易乱数
	float RandomFloat() {
		return static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX);
	}
}


// ============================================================
// 初期化
// ============================================================
void DamageModel::Initialize()
{
	isInvulnerable_ = false;

	// --- パーツ定義テーブル ---
	auto SetDef = [this](DamagePart part, float hp, ArmorMaterial mat, float dmgMult = 1.0f, bool canSep = false) {
		int32_t idx = static_cast<int32_t>(part);
		partDefs_[idx] = { hp, mat, dmgMult, canSep };
		partStates_[idx].currentHP = hp;
		partStates_[idx].maxHP = hp;
		partStates_[idx].statusFlags = PartStatus::Normal;
		partStates_[idx].fireTimer = 0.0f;
		partStates_[idx].leakRate = 0.0f;
	};

	//                     パーツ             HP      素材            ダメ倍率  切断可
	SetDef(DamagePart::Engine1,     49.5f, ArmorMaterial::Armor,     1.6f,   false);
	SetDef(DamagePart::Propeller1,  20.0f, ArmorMaterial::Dural,     1.0f,   true);
	SetDef(DamagePart::Wing_L,      67.0f, ArmorMaterial::Dural,     0.3f,   false); 
	SetDef(DamagePart::Wing_R,      67.0f, ArmorMaterial::Dural,     0.3f,   false);
	SetDef(DamagePart::Wing1_L,     28.4f, ArmorMaterial::Dural,     0.5f,   true);
	SetDef(DamagePart::Wing1_R,     28.4f, ArmorMaterial::Dural,     0.5f,   true);
	SetDef(DamagePart::Wing2_L,     23.1f, ArmorMaterial::Dural,     0.5f,   true);
	SetDef(DamagePart::Wing2_R,     23.1f, ArmorMaterial::Dural,     0.5f,   true);
	SetDef(DamagePart::Tail,        71.3f, ArmorMaterial::Dural,     0.7f,   true);
	SetDef(DamagePart::Fuse,        38.7f, ArmorMaterial::Dural,     1.0f,   false);
	SetDef(DamagePart::Fuse1,       42.0f, ArmorMaterial::Dural,     1.0f,   false);
	SetDef(DamagePart::Pilot,       20.0f, ArmorMaterial::Steel,     1.0f,   false);
	SetDef(DamagePart::Tank1,       27.3f, ArmorMaterial::Steel,     1.0f,   false);
	SetDef(DamagePart::Tank2,       27.3f, ArmorMaterial::Steel,     1.0f,   false);
	SetDef(DamagePart::Oil1,         9.5f, ArmorMaterial::Steel,     1.0f,   false);
	SetDef(DamagePart::TailControl, 60.5f, ArmorMaterial::Protected, 1.0f,   false);
	SetDef(DamagePart::WingControl, 39.5f, ArmorMaterial::Protected, 1.0f,   false);
	SetDef(DamagePart::Fin,         15.5f, ArmorMaterial::Dural,     1.0f,   true);
	SetDef(DamagePart::Rudder,       9.5f, ArmorMaterial::Dural,     0.3f,   true);
	SetDef(DamagePart::Elevator0,    9.5f, ArmorMaterial::Dural,     0.3f,   true);
	SetDef(DamagePart::Elevator1,    9.5f, ArmorMaterial::Dural,     0.3f,   true);
	SetDef(DamagePart::Aileron_L,   13.8f, ArmorMaterial::Dural,     0.3f,   true);
	SetDef(DamagePart::Aileron_R,   13.8f, ArmorMaterial::Dural,     0.3f,   true);


	// --- サブコライダー定義 ---
	if (meshCollider_.IsValid()) {
		subColliders_ = meshCollider_.GenerateSubColliders();
	} else {
		subColliders_.clear();
		subColliders_ = {
			// パーツ 中心座標 半径
			{ DamagePart::Engine1,  { 0.0f,  0.0f,   5.0f },  { 0.8f,  0.6f,  1.5f } },
			{ DamagePart::Propeller1, { 0.0f, 0.0f,  6.5f },  { 2.0f,  2.0f,  0.2f } },
			{ DamagePart::Fuse,     { 0.0f,  0.0f,   0.0f },  { 0.95f, 0.95f, 7.5f } },
			{ DamagePart::Pilot,    { 0.0f,  0.5f,   1.0f },  { 0.4f,  0.5f,  0.6f } },
			{ DamagePart::Fuse1,    { 0.0f,  0.1f,  -1.0f },  { 0.5f,  0.5f,  1.5f } },
			{ DamagePart::Tail,     { 0.0f,  0.1f,  -4.0f },  { 0.3f,  0.3f,  2.0f } },
			{ DamagePart::Fin,      { 0.0f,  0.8f,  -5.0f },  { 0.1f,  0.6f,  0.6f } },
			{ DamagePart::Wing_L,   {-2.0f, -0.1f,   0.0f },  { 1.5f,  0.15f, 1.2f } },
			{ DamagePart::Wing_R,   { 2.0f, -0.1f,   0.0f },  { 1.5f,  0.15f, 1.2f } },
			{ DamagePart::Wing1_L,  {-4.5f, -0.1f,  -0.2f },  { 1.2f,  0.12f, 1.0f } },
			{ DamagePart::Wing1_R,  { 4.5f, -0.1f,  -0.2f },  { 1.2f,  0.12f, 1.0f } },
			{ DamagePart::Wing2_L,  {-6.5f, -0.1f,  -0.4f },  { 1.0f,  0.1f,  0.8f } },
			{ DamagePart::Wing2_R,  { 6.5f, -0.1f,  -0.4f },  { 1.0f,  0.1f,  0.8f } },
			{ DamagePart::Tank1,    {-2.5f, -0.15f,  0.0f },  { 1.0f,  0.1f,  0.8f } },
			{ DamagePart::Tank2,    { 2.5f, -0.15f,  0.0f },  { 1.0f,  0.1f,  0.8f } },
		};
	}
}

bool DamageModel::BuildMeshCollider(const Model* model, const MyMath::Vector3& baseRotation) {
	if (!meshCollider_.BuildFromModel(model, baseRotation)) {
		return false;
	}
	subColliders_ = meshCollider_.GenerateSubColliders();
	return true;
}


// ============================================================
// ワールド座標 → ローカル座標変換
// ============================================================
MyMath::Vector3 DamageModel::WorldToLocal(
	const MyMath::Vector3& worldPos,
	const MyMath::Vector3& origin,
	const MyMath::Quaternion& orientation) const
{
	// ワールド空間での相対位置
	MyMath::Vector3 relative = MyMath::Subtract(worldPos, origin);

	// 逆クォータニオンでローカル空間へ回転
	MyMath::Vector3 qv = { -orientation.x, -orientation.y, -orientation.z };
	float qw = orientation.w;

	// cross(qv, relative)
	MyMath::Vector3 t = {
		2.0f * (qv.y * relative.z - qv.z * relative.y),
		2.0f * (qv.z * relative.x - qv.x * relative.z),
		2.0f * (qv.x * relative.y - qv.y * relative.x)
	};

	// cross(qv, t)
	MyMath::Vector3 tt = {
		qv.y * t.z - qv.z * t.y,
		qv.z * t.x - qv.x * t.z,
		qv.x * t.y - qv.y * t.x
	};

	return {
		relative.x + qw * t.x + tt.x,
		relative.y + qw * t.y + tt.y,
		relative.z + qw * t.z + tt.z
	};
}

MyMath::Vector3 DamageModel::LocalToWorld(
	const MyMath::Vector3& localPos,
	const MyMath::Vector3& origin,
	const MyMath::Quaternion& orientation) const
{
	MyMath::Vector3 qv = { orientation.x, orientation.y, orientation.z };
	float qw = orientation.w;

	MyMath::Vector3 t = {
		2.0f * (qv.y * localPos.z - qv.z * localPos.y),
		2.0f * (qv.z * localPos.x - qv.x * localPos.z),
		2.0f * (qv.x * localPos.y - qv.y * localPos.x)
	};

	MyMath::Vector3 tt = {
		qv.y * t.z - qv.z * t.y,
		qv.z * t.x - qv.x * t.z,
		qv.x * t.y - qv.y * t.x
	};

	return {
		origin.x + localPos.x + qw * t.x + tt.x,
		origin.y + localPos.y + qw * t.y + tt.y,
		origin.z + localPos.z + qw * t.z + tt.z
	};
}


// ============================================================
// 点がOBBボックス内にあるか判定
// ============================================================
bool DamageModel::IsPointInBox(const MyMath::Vector3& point, const SubColliderDef& box)
{
	return (point.x >= box.center.x - box.halfSize.x && point.x <= box.center.x + box.halfSize.x) &&
	       (point.y >= box.center.y - box.halfSize.y && point.y <= box.center.y + box.halfSize.y) &&
	       (point.z >= box.center.z - box.halfSize.z && point.z <= box.center.z + box.halfSize.z);
}


// ============================================================
// サブコライダーヒットテスト
// ============================================================
DamagePart DamageModel::TestHitPart(
	const MyMath::Vector3& bulletWorldPos,
	const MyMath::Vector3& aircraftPos,
	const MyMath::Quaternion& aircraftOrientation) const
{
	// ワールド座標をローカル座標に変換
	MyMath::Vector3 localPos = WorldToLocal(bulletWorldPos, aircraftPos, aircraftOrientation);

	// パイロットを先に判定
	for (const auto& col : subColliders_) {
		if (col.part == DamagePart::Pilot && IsPointInBox(localPos, col)) {
			return DamagePart::Pilot;
		}
	}

	// 通常のサブコライダー判定
	for (const auto& col : subColliders_) {
		if (col.part == DamagePart::Pilot) continue;  // パイロットは上で判定済み
		if (IsPointInBox(localPos, col)) {
			return col.part;
		}
	}

	// どのサブコライダーにも当たらなかった場合 → 最も近いサブコライダーを選択
	float minDistSq = 1e10f;
	DamagePart closest = DamagePart::Fuse;  // デフォルト: 胴体
	for (const auto& col : subColliders_) {
		MyMath::Vector3 diff = MyMath::Subtract(localPos, col.center);
		float distSq = diff.x * diff.x + diff.y * diff.y + diff.z * diff.z;
		if (distSq < minDistSq) {
			minDistSq = distSq;
			closest = col.part;
		}
	}
	return closest;
}


// ============================================================
// 被弾処理
// ============================================================
HitResult DamageModel::ProcessHit(DamagePart part, float rawDamage)
{
	HitResult result;
	result.hitPart = part;

	if (isInvulnerable_) {
		return result;
	}

	int32_t idx = static_cast<int32_t>(part);
	if (idx < 0 || idx >= kPartCount) return result;

	DamagePartState& state = partStates_[idx];
	const DamagePartDef& def = partDefs_[idx];

	// 既に破壊済みのパーツにはダメージを与えない
	if (state.HasFlag(PartStatus::Destroyed)) return result;

	// ダメージ計算: 素ダメージ × 素材軽減率 × 汎用ダメージ倍率
	float effectiveDamage = rawDamage * GetMaterialDamageReduction(def.material) * def.genericDamageMult;
	state.currentHP -= effectiveDamage;
	result.damageDealt = effectiveDamage;

	// 損傷フラグ
	if (state.currentHP < state.maxHP * 0.8f) {
		state.SetFlag(PartStatus::Damaged);
	}

	// --- onHit 効果 ---

	// 燃料タンク被弾 → 漏れ・火災の確率
	if (part == DamagePart::Tank1 || part == DamagePart::Tank2) {
		float hpRatio = state.GetHPRatio();
		// HP減少に応じて漏れ確率が上昇
		if (RandomFloat() < (1.0f - hpRatio) * 0.7f) {
			if (!state.HasFlag(PartStatus::Leaking)) {
				state.SetFlag(PartStatus::Leaking);
				state.leakRate = 0.5f + (1.0f - hpRatio) * 1.5f;  // 0.5 ~ 2.0 kg/s
				result.leakStarted = true;
			}
		}
		// 火災確率
		if (hpRatio < 0.5f && RandomFloat() < rawDamage * 0.02f) {
			if (!state.HasFlag(PartStatus::OnFire)) {
				state.SetFlag(PartStatus::OnFire);
				result.fireStarted = true;
			}
		}
	}

	// エンジン被弾 → 火災・オイル漏れの確率
	if (part == DamagePart::Engine1) {
		if (RandomFloat() < rawDamage * 0.01f) {
			if (!state.HasFlag(PartStatus::OnFire)) {
				state.SetFlag(PartStatus::OnFire);
				result.fireStarted = true;
			}
		}
		// オイル漏れ
		DamagePartState& oilState = partStates_[static_cast<int32_t>(DamagePart::Oil1)];
		if (RandomFloat() < 0.3f && !oilState.HasFlag(PartStatus::Leaking)) {
			oilState.SetFlag(PartStatus::Leaking);
			oilState.leakRate = 0.5f;
		}
	}

	// オイルライン被弾 → 漏れ
	if (part == DamagePart::Oil1) {
		if (!state.HasFlag(PartStatus::Leaking)) {
			state.SetFlag(PartStatus::Leaking);
			state.leakRate = 0.95f;
			result.leakStarted = true;
		}
	}

	// --- 撃破判定 ---
	if (state.currentHP <= 0.0f) {
		state.currentHP = 0.0f;
		state.SetFlag(PartStatus::Destroyed);
		result.partDestroyed = true;

		// 切断判定
		if (def.canSeparate) {
			result.partCut = true;
		}

		// onKill 効果
		ApplyOnKillEffects(part, rawDamage, result);
	}

	// --- 連鎖ダメージ ---
	ApplyChainDamage(part, rawDamage, result);

	return result;
}


// ============================================================
// 弾丸ワールド位置からの被弾処理
// ============================================================
HitResult DamageModel::ProcessBulletHit(
	const MyMath::Vector3& bulletWorldPos,
	const MyMath::Vector3& aircraftPos,
	const MyMath::Quaternion& aircraftOrientation,
	float rawDamage)
{
	if (isInvulnerable_) {
		return HitResult{};
	}

	DamagePart hitPart = TestHitPart(bulletWorldPos, aircraftPos, aircraftOrientation);
	return ProcessHit(hitPart, rawDamage);
}

bool DamageModel::TestBulletSegmentHit(
	const MyMath::Vector3& prevWorldPos,
	const MyMath::Vector3& curWorldPos,
	const MyMath::Vector3& aircraftPos,
	const MyMath::Quaternion& aircraftOrientation,
	MeshHitResult* outLocalHit) const
{
	if (!meshCollider_.IsValid()) {
		return true;
	}

	const MyMath::Vector3 localStart = WorldToLocal(prevWorldPos, aircraftPos, aircraftOrientation);
	const MyMath::Vector3 localEnd = WorldToLocal(curWorldPos, aircraftPos, aircraftOrientation);

	MeshHitResult res = meshCollider_.IntersectSegmentLocal(
		localStart,
		localEnd,
		0.35f,
		[this](DamagePart p) { return !IsPartDestroyed(p); });

	if (outLocalHit) {
		*outLocalHit = res;
	}
	return res.hit;
}

HitResult DamageModel::ProcessBulletSegmentHit(
	const MyMath::Vector3& prevWorldPos,
	const MyMath::Vector3& curWorldPos,
	const MyMath::Vector3& aircraftPos,
	const MyMath::Quaternion& aircraftOrientation,
	float rawDamage,
	MyMath::Vector3* outWorldHitPos)
{
	if (isInvulnerable_) {
		return HitResult{};
	}

	if (!meshCollider_.IsValid()) {
		if (outWorldHitPos) {
			*outWorldHitPos = curWorldPos;
		}
		return ProcessBulletHit(curWorldPos, aircraftPos, aircraftOrientation, rawDamage);
	}

	MeshHitResult meshHit;
	if (!TestBulletSegmentHit(prevWorldPos, curWorldPos, aircraftPos, aircraftOrientation, &meshHit) || !meshHit.hit) {
		return HitResult{};
	}

	if (outWorldHitPos) {
		*outWorldHitPos = LocalToWorld(meshHit.localPoint, aircraftPos, aircraftOrientation);
	}

	HitResult result = ProcessHit(meshHit.part, rawDamage);

	// 外装メッシュ命中後、内部モジュール（パイロット/エンジン/燃料タンク）への貫通判定
	const MyMath::Vector3 localStart = WorldToLocal(prevWorldPos, aircraftPos, aircraftOrientation);
	const MyMath::Vector3 localEnd = WorldToLocal(curWorldPos, aircraftPos, aircraftOrientation);
	const MyMath::Vector3 segDelta = MyMath::Subtract(localEnd, localStart);
	const float segLen = MyMath::Length(segDelta);
	if (segLen > 1e-4f) {
		Ray penRay;
		penRay.origin = meshHit.localPoint;
		penRay.direction = MyMath::Multiply(1.0f / segLen, segDelta);
		penRay.maxDistance = 3.0f;

		for (const auto& col : subColliders_) {
			if (col.part != DamagePart::Pilot &&
			    col.part != DamagePart::Engine1 &&
			    col.part != DamagePart::Tank1 &&
			    col.part != DamagePart::Tank2) {
				continue;
			}
			if (col.part == meshHit.part || IsPartDestroyed(col.part)) {
				continue;
			}
			const AABBCollider box = {
				MyMath::Subtract(col.center, col.halfSize),
				MyMath::Add(col.center, col.halfSize)
			};
			if (Collision3DManager::CheckRayAABB(penRay, box)) {
				ProcessHit(col.part, rawDamage * 0.55f);
			}
		}
	}

	return result;
}


// ============================================================
// 連鎖ダメージの適用
// ============================================================
void DamageModel::ApplyChainDamage(DamagePart hitPart, float damage, HitResult& result)
{
	// 連鎖ダメージは小さめで確率的に発生
	float chainDamage = damage * 0.2f;

	switch (hitPart) {
	case DamagePart::Wing_L:
		// 左翼根元 → エルロン左、操縦系統、燃料タンク1
		if (RandomFloat() < 0.15f) ProcessHit(DamagePart::Aileron_L, chainDamage);
		if (RandomFloat() < 0.10f) ProcessHit(DamagePart::WingControl, chainDamage);
		if (RandomFloat() < 0.20f) ProcessHit(DamagePart::Tank1, chainDamage);
		break;

	case DamagePart::Wing_R:
		if (RandomFloat() < 0.15f) ProcessHit(DamagePart::Aileron_R, chainDamage);
		if (RandomFloat() < 0.10f) ProcessHit(DamagePart::WingControl, chainDamage);
		if (RandomFloat() < 0.20f) ProcessHit(DamagePart::Tank2, chainDamage);
		break;

	case DamagePart::Wing1_L:
		if (RandomFloat() < 0.20f) ProcessHit(DamagePart::Aileron_L, chainDamage);
		break;

	case DamagePart::Wing1_R:
		if (RandomFloat() < 0.20f) ProcessHit(DamagePart::Aileron_R, chainDamage);
		break;

	case DamagePart::Tail:
		// 尾部 → 操縦系統、エレベーター
		if (RandomFloat() < 0.15f) ProcessHit(DamagePart::TailControl, chainDamage);
		if (RandomFloat() < 0.10f) ProcessHit(DamagePart::Elevator0, chainDamage);
		if (RandomFloat() < 0.10f) ProcessHit(DamagePart::Elevator1, chainDamage);
		break;

	case DamagePart::Fin:
		// 垂直尾翼 → ラダー、操縦系統
		if (RandomFloat() < 0.25f) ProcessHit(DamagePart::Rudder, chainDamage);
		if (RandomFloat() < 0.10f) ProcessHit(DamagePart::TailControl, chainDamage);
		break;

	case DamagePart::Fuse:
		// 胴体前部 → パイロット、エンジン
		if (RandomFloat() < 0.05f) ProcessHit(DamagePart::Pilot, chainDamage);
		if (RandomFloat() < 0.10f) ProcessHit(DamagePart::Engine1, chainDamage);
		break;

	case DamagePart::Fuse1:
		// 胴体後部 → 操縦系統
		if (RandomFloat() < 0.15f) ProcessHit(DamagePart::WingControl, chainDamage);
		if (RandomFloat() < 0.10f) ProcessHit(DamagePart::TailControl, chainDamage);
		break;

	default:
		break;
	}
}


// ============================================================
// パーツ撃破時の効果
// ============================================================
void DamageModel::ForceDestroyPart(DamagePart part)
{
	const int32_t idx = static_cast<int32_t>(part);
	if (idx < 0 || idx >= kPartCount) {
		return;
	}
	DamagePartState& st = partStates_[idx];
	if (!st.HasFlag(PartStatus::Destroyed)) {
		st.currentHP = 0.0f;
		st.SetFlag(PartStatus::Destroyed);
	}
}

void DamageModel::ApplyOnKillEffects(DamagePart part, float /*totalDamage*/, HitResult& result)
{
	switch (part) {
	case DamagePart::Wing_L:
		ForceDestroyPart(DamagePart::Wing1_L);
		ForceDestroyPart(DamagePart::Wing2_L);
		ForceDestroyPart(DamagePart::Aileron_L);
		break;

	case DamagePart::Wing1_L:
		ForceDestroyPart(DamagePart::Wing2_L);
		ForceDestroyPart(DamagePart::Aileron_L);
		break;

	case DamagePart::Wing_R:
		ForceDestroyPart(DamagePart::Wing1_R);
		ForceDestroyPart(DamagePart::Wing2_R);
		ForceDestroyPart(DamagePart::Aileron_R);
		break;

	case DamagePart::Wing1_R:
		ForceDestroyPart(DamagePart::Wing2_R);
		ForceDestroyPart(DamagePart::Aileron_R);
		break;

	case DamagePart::Tail:
		ForceDestroyPart(DamagePart::Fin);
		ForceDestroyPart(DamagePart::Rudder);
		ForceDestroyPart(DamagePart::Elevator0);
		ForceDestroyPart(DamagePart::Elevator1);
		break;

	case DamagePart::Engine1:
		// エンジン破壊 → 高確率で火災
		if (RandomFloat() < 0.7f) {
			partStates_[static_cast<int32_t>(part)].SetFlag(PartStatus::OnFire);
			result.fireStarted = true;
		}
		// 操縦系統への連鎖
		if (RandomFloat() < 0.4f) {
			ProcessHit(DamagePart::WingControl, 15.0f);
		}
		break;

	case DamagePart::Tank1:
	case DamagePart::Tank2: {
		// 燃料タンク破壊 → 火災 + 大量漏れ
		DamagePartState& st = partStates_[static_cast<int32_t>(part)];
		if (RandomFloat() < 0.5f) {
			st.SetFlag(PartStatus::OnFire);
			result.fireStarted = true;
		}
		st.SetFlag(PartStatus::Leaking);
		st.leakRate = 3.0f;  // 大量漏れ
		result.leakStarted = true;
		break;
	}

	case DamagePart::Fuse1:
		// 胴体後部破壊 → 尾部への連鎖
		ProcessHit(DamagePart::Tail, 20.0f);
		break;

	case DamagePart::Oil1:
		// オイルライン完全破壊 → エンジン過熱→火災
		if (RandomFloat() < 0.5f) {
			partStates_[static_cast<int32_t>(DamagePart::Engine1)].SetFlag(PartStatus::OnFire);
		}
		break;

	default:
		break;
	}
}


// ============================================================
// 毎フレーム更新
// ============================================================
void DamageModel::UpdateEffects(float dt)
{
	for (int32_t i = 0; i < kPartCount; ++i) {
		DamagePartState& state = partStates_[i];

		// --- 火災ダメージ ---
		if (state.HasFlag(PartStatus::OnFire) && !state.HasFlag(PartStatus::Destroyed)) {
			state.fireTimer += dt;
			state.currentHP -= kFireDPS * dt;

			if (state.currentHP <= 0.0f) {
				state.currentHP = 0.0f;
				state.SetFlag(PartStatus::Destroyed);
				if (partDefs_[i].canSeparate) {
					// 火災による焼失→切断扱い
				}
			}

			// 火災の拡散
			if (RandomFloat() < kFireSpreadChance * dt) {
				DamagePart current = static_cast<DamagePart>(i);
				// エンジン火災 → 胴体前部に延焼
				if (current == DamagePart::Engine1) {
					partStates_[static_cast<int32_t>(DamagePart::Fuse)].SetFlag(PartStatus::OnFire);
				}
				// タンク火災 → 翼に延焼
				if (current == DamagePart::Tank1) {
					partStates_[static_cast<int32_t>(DamagePart::Wing_L)].SetFlag(PartStatus::OnFire);
				}
				if (current == DamagePart::Tank2) {
					partStates_[static_cast<int32_t>(DamagePart::Wing_R)].SetFlag(PartStatus::OnFire);
				}
			}
		}
	}
}


// ============================================================
// 地面との物理衝突判定および部位別ダメージ処理
// ============================================================
// ============================================================
// サブステップ対応 多点剛体地面接触ソルバ
// ============================================================
bool DamageModel::ProcessGroundCollisionStep(
	MyMath::Vector3& position,
	const MyMath::Quaternion& orientation,
	const MyMath::Vector3& velocity,
	const MyMath::Vector3& angularVelocity,
	float dt,
	float totalMass,
	const std::function<GroundSurfaceSample(float, float)>& surfaceQuery,
	MyMath::Vector3& outWorldForce,
	MyMath::Vector3& outLocalTorque,
	GroundContactTelemetry& outTelemetry)
{
	outWorldForce = { 0.0f, 0.0f, 0.0f };
	outLocalTorque = { 0.0f, 0.0f, 0.0f };
	outTelemetry = {};

	const MyMath::Vector3 right = {
		1.0f - 2.0f * (orientation.y * orientation.y + orientation.z * orientation.z),
		2.0f * (orientation.x * orientation.y + orientation.w * orientation.z),
		2.0f * (orientation.x * orientation.z - orientation.w * orientation.y)
	};
	const MyMath::Vector3 up = {
		2.0f * (orientation.x * orientation.y - orientation.w * orientation.z),
		1.0f - 2.0f * (orientation.x * orientation.x + orientation.z * orientation.z),
		2.0f * (orientation.y * orientation.z + orientation.w * orientation.x)
	};
	const MyMath::Vector3 forward = {
		2.0f * (orientation.x * orientation.z + orientation.w * orientation.y),
		2.0f * (orientation.y * orientation.z - orientation.w * orientation.x),
		1.0f - 2.0f * (orientation.x * orientation.x + orientation.y * orientation.y)
	};

	const float safeMass = (std::max)(1000.0f, totalMass);
	const float safeDt = (std::max)(dt, 1e-4f);
	float maxPenetration = 0.0f;
	bool grounded = false;
	MyMath::Vector3 scrapePosSum = { 0.0f, 0.0f, 0.0f };
	float scrapeWeightSum = 0.0f;

	auto applyDirectAbrasion = [&](DamagePart part, float dmg, float hpFloorRatio) {
		if (isInvulnerable_ || dmg <= 0.0f) {
			return;
		}
		const int32_t idx = static_cast<int32_t>(part);
		if (idx < 0 || idx >= kPartCount) {
			return;
		}
		DamagePartState& st = partStates_[idx];
		if (st.HasFlag(PartStatus::Destroyed)) {
			return;
		}
		const float effDmg = dmg * GetMaterialDamageReduction(partDefs_[idx].material) * partDefs_[idx].genericDamageMult;
		st.currentHP -= effDmg;
		if (hpFloorRatio > 0.0f) {
			st.currentHP = (std::max)(st.currentHP, st.maxHP * hpFloorRatio);
		}
		if (st.currentHP < st.maxHP * 0.8f) {
			st.SetFlag(PartStatus::Damaged);
		}
		if (st.currentHP <= 0.0f) {
			st.currentHP = 0.0f;
			st.SetFlag(PartStatus::Destroyed);
			HitResult dummy{};
			ApplyOnKillEffects(part, effDmg, dummy);
		}
	};

	auto evalContactPoint = [&](bool isDestroyed, const MyMath::Vector3& localPt,
		float& partMaxPen, float& partMaxImpactVn, float& partMaxTanSpeed, SurfaceMaterial& partMat) {
		const MyMath::Vector3 worldPt = {
			position.x + right.x * localPt.x + up.x * localPt.y + forward.x * localPt.z,
			position.y + right.y * localPt.x + up.y * localPt.y + forward.y * localPt.z,
			position.z + right.z * localPt.x + up.z * localPt.y + forward.z * localPt.z
		};
		const GroundSurfaceSample surf = surfaceQuery(worldPt.x, worldPt.z);
		const float pen = (surf.heightY - worldPt.y) * surf.normal.y;
		if (pen <= 0.0f) {
			return;
		}

		// ローカル角速度との外積 v_pt = v_cg + R * (omega_local x r_local)
		const MyMath::Vector3 rotVelLocal = MyMath::Cross(angularVelocity, localPt);
		const MyMath::Vector3 vPt = {
			velocity.x + right.x * rotVelLocal.x + up.x * rotVelLocal.y + forward.x * rotVelLocal.z,
			velocity.y + right.y * rotVelLocal.x + up.y * rotVelLocal.y + forward.y * rotVelLocal.z,
			velocity.z + right.z * rotVelLocal.x + up.z * rotVelLocal.y + forward.z * rotVelLocal.z
		};
		const float vDotN = MyMath::Dot(vPt, surf.normal);
		const float vN = -vDotN;
		const MyMath::Vector3 vTan = {
			vPt.x - surf.normal.x * vDotN,
			vPt.y - surf.normal.y * vDotN,
			vPt.z - surf.normal.z * vDotN
		};
		const float tanSpeed = MyMath::Length(vTan);

		partMaxPen = (std::max)(partMaxPen, pen);
		partMaxImpactVn = (std::max)(partMaxImpactVn, vN);
		partMaxTanSpeed = (std::max)(partMaxTanSpeed, tanSpeed);
		partMat = surf.material;

		if (isDestroyed) {
			return;
		}

		grounded = true;
		maxPenetration = (std::max)(maxPenetration, pen);

		constexpr float kHullStiffness = 380000.0f;
		constexpr float kHullDamper = 42000.0f;
		float fn = kHullStiffness * pen + kHullDamper * vN;
		if (pen > 0.08f) {
			fn += 450000.0f * (pen - 0.08f);
		}
		fn = (std::max)(0.0f, fn);
		const float maxFn = safeMass * ((pen / safeDt) * 0.45f + (std::max)(0.0f, vN) / safeDt + 25.0f);
		fn = (std::min)(fn, maxFn);

		MyMath::Vector3 fWorld = MyMath::Multiply(fn, surf.normal);
		const float muBelly = (surf.material == SurfaceMaterial::PavedRunway || surf.material == SurfaceMaterial::Apron)
			? 0.58f
			: 0.80f;
		if (tanSpeed > 0.005f) {
			const float slipScale = std::tanh(tanSpeed / 0.35f);
			const float fMag = muBelly * fn * slipScale / tanSpeed;
			fWorld.x -= vTan.x * fMag;
			fWorld.y -= vTan.y * fMag;
			fWorld.z -= vTan.z * fMag;
		}

		outWorldForce = MyMath::Add(outWorldForce, fWorld);
		const MyMath::Vector3 fLocal = {
			MyMath::Dot(fWorld, right),
			MyMath::Dot(fWorld, up),
			MyMath::Dot(fWorld, forward)
		};
		outLocalTorque = MyMath::Add(outLocalTorque, MyMath::Cross(localPt, fLocal));

		if (tanSpeed > 1.5f) {
			const float w = tanSpeed * (pen + 0.01f);
			scrapePosSum.x += worldPt.x * w;
			scrapePosSum.y += worldPt.y * w;
			scrapePosSum.z += worldPt.z * w;
			scrapeWeightSum += w;
			outTelemetry.maxScrapeSpeed = (std::max)(outTelemetry.maxScrapeSpeed, tanSpeed);
		}
		outTelemetry.maxImpactVn = (std::max)(outTelemetry.maxImpactVn, vN);
	};

	auto applyPartGroundDamage = [&](DamagePart part, float partMaxPen, float partMaxImpactVn, float partMaxTanSpeed, SurfaceMaterial partMat) {
		if (isInvulnerable_ || partMaxPen <= 0.0f) {
			return;
		}
		// 1. 衝撃ダメージ（強い垂直落下衝突時のみ）
		if (partMaxImpactVn > 4.5f) {
			const float excess = partMaxImpactVn - 4.5f;
			const float impactDps = excess * excess * 18.0f + (partMaxPen > 0.35f ? (partMaxPen - 0.35f) * 200.0f : 0.0f);
			ProcessHit(part, impactDps * safeDt);
		}
		// 2. 水平擦過ダメージ（連鎖抽選を起こさず部位に直接適用・穏やかな胴体着陸ではFuse爆散しない）
		if (partMaxTanSpeed > 2.0f) {
			const float terrainMult = (partMat == SurfaceMaterial::DirtGrass) ? 1.25f : 1.0f;
			const float abrRate = (partMaxTanSpeed * 0.06f + partMaxPen * 8.0f) * terrainMult;
			const float hpFloor = (part == DamagePart::Fuse && partMaxImpactVn < 5.5f) ? 0.18f : 0.0f;
			applyDirectAbrasion(part, abrRate * safeDt, hpFloor);

			// 腹ばい高速滑走でエンジン下部損傷・フラップ破損を誘発し、腹ばい再離陸を物理的に抑止
			if (partMaxTanSpeed > 12.0f && (part == DamagePart::Fuse || part == DamagePart::Tail)) {
				applyDirectAbrasion(DamagePart::Engine1, partMaxTanSpeed * 0.055f * safeDt, 0.15f);
				outTelemetry.shouldBreakFlaps = true;
			}
			// 高速擦過時の火災・燃料漏れはFPS非依存のポアソン確率
			if (partMaxTanSpeed > 28.0f && partMaxImpactVn > 2.5f &&
				(part == DamagePart::Tank1 || part == DamagePart::Tank2 || part == DamagePart::Engine1)) {
				const float fireProb = 1.0f - std::exp(-0.08f * safeDt);
				if (RandomFloat() < fireProb) {
					partStates_[static_cast<int32_t>(part)].SetFlag(PartStatus::OnFire);
				}
			}
		}
	};

	if (meshCollider_.IsValid()) {
		for (const auto& part : meshCollider_.GetParts()) {
			if (part.groundContactPoints.empty()) {
				continue;
			}
			// 部位AABBブロードフェーズ
			const MyMath::Vector3 cLocal = MyMath::Multiply(0.5f, MyMath::Add(part.localBounds.min, part.localBounds.max));
			const MyMath::Vector3 hLocal = MyMath::Multiply(0.5f, MyMath::Subtract(part.localBounds.max, part.localBounds.min));
			const float cWorldX = position.x + right.x * cLocal.x + up.x * cLocal.y + forward.x * cLocal.z;
			const float cWorldY = position.y + right.y * cLocal.x + up.y * cLocal.y + forward.y * cLocal.z;
			const float cWorldZ = position.z + right.z * cLocal.x + up.z * cLocal.y + forward.z * cLocal.z;
			const float extentY = std::fabs(hLocal.x * right.y) + std::fabs(hLocal.y * up.y) + std::fabs(hLocal.z * forward.y);
			const float centerGroundY = surfaceQuery(cWorldX, cWorldZ).heightY;
			if (cWorldY - extentY > centerGroundY + 2.5f) {
				continue;
			}

			const bool isDestroyed = IsPartDestroyed(part.part);
			float partMaxPen = 0.0f;
			float partMaxImpactVn = 0.0f;
			float partMaxTanSpeed = 0.0f;
			SurfaceMaterial partMat = SurfaceMaterial::DirtGrass;
			for (const auto& localPt : part.groundContactPoints) {
				evalContactPoint(isDestroyed, localPt, partMaxPen, partMaxImpactVn, partMaxTanSpeed, partMat);
			}
			applyPartGroundDamage(part.part, partMaxPen, partMaxImpactVn, partMaxTanSpeed, partMat);
		}
	} else {
		for (const auto& col : subColliders_) {
			const bool isDestroyed = IsPartDestroyed(col.part);
			float partMaxPen = 0.0f;
			float partMaxImpactVn = 0.0f;
			float partMaxTanSpeed = 0.0f;
			SurfaceMaterial partMat = SurfaceMaterial::DirtGrass;
			for (int32_t sx = -1; sx <= 1; sx += 2) {
				for (int32_t sy = -1; sy <= 1; sy += 2) {
					for (int32_t sz = -1; sz <= 1; sz += 2) {
						const MyMath::Vector3 localPt = {
							col.center.x + static_cast<float>(sx) * col.halfSize.x,
							col.center.y + static_cast<float>(sy) * col.halfSize.y,
							col.center.z + static_cast<float>(sz) * col.halfSize.z
						};
						evalContactPoint(isDestroyed, localPt, partMaxPen, partMaxImpactVn, partMaxTanSpeed, partMat);
					}
				}
			}
			applyPartGroundDamage(col.part, partMaxPen, partMaxImpactVn, partMaxTanSpeed, partMat);
		}
	}

	if (maxPenetration > 0.05f) {
		position.y += (maxPenetration - 0.05f) * 0.65f;
	}

	outTelemetry.grounded = grounded;
	outTelemetry.maxPenetration = maxPenetration;
	if (scrapeWeightSum > 1e-6f) {
		outTelemetry.scrapeWorldPos = MyMath::Multiply(1.0f / scrapeWeightSum, scrapePosSum);
	} else {
		outTelemetry.scrapeWorldPos = position;
	}

	return grounded;
}

bool DamageModel::ProcessGroundCollision(
	MyMath::Vector3& position,
	const MyMath::Quaternion& orientation,
	MyMath::Vector3& velocity,
	MyMath::Vector3& angularVelocity,
	float dt,
	float groundY)
{
	MyMath::Vector3 worldForce{};
	MyMath::Vector3 localTorque{};
	GroundContactTelemetry telemetry{};
	auto flatQuery = [groundY](float, float) {
		GroundSurfaceSample s{};
		s.heightY = groundY;
		s.normal = { 0.0f, 1.0f, 0.0f };
		s.material = SurfaceMaterial::DirtGrass;
		s.roughness = 0.30f;
		return s;
	};
	const bool grounded = ProcessGroundCollisionStep(
		position, orientation, velocity, angularVelocity, dt, 6500.0f, flatQuery, worldForce, localTorque, telemetry);
	if (grounded) {
		const float invMass = 1.0f / 6500.0f;
		velocity = MyMath::Add(velocity, MyMath::Multiply(invMass * dt, worldForce));
		angularVelocity.x += (localTorque.x / 75000.0f) * dt;
		angularVelocity.y += (localTorque.y / 85000.0f) * dt;
		angularVelocity.z += (localTorque.z / 16000.0f) * dt;
	}
	return grounded;
}


// ============================================================
// 致命的ダメージ判定
// ============================================================
bool DamageModel::IsCriticallyDamaged() const
{
	// 胴体破壊
	if (IsPartDestroyed(DamagePart::Fuse)) return true;

	// パイロット死亡
	if (IsPartDestroyed(DamagePart::Pilot)) return true;

	// 両翼根元が破壊
	if (IsPartDestroyed(DamagePart::Wing_L) && IsPartDestroyed(DamagePart::Wing_R)) return true;

	// 尾部切断
	if (IsPartDestroyed(DamagePart::Tail)) return true;

	return false;
}

bool DamageModel::HasActiveFire() const
{
	for (int32_t i = 0; i < kPartCount; ++i) {
		if (partStates_[i].HasFlag(PartStatus::OnFire)) return true;
	}
	return false;
}


// ============================================================
// フライトモデル連動用アクセッサ
// ============================================================

float DamageModel::GetEnginePowerFactor() const
{
	const auto& st = GetPartState(DamagePart::Engine1);
	if (st.HasFlag(PartStatus::Destroyed)) return 0.0f;
	if (st.HasFlag(PartStatus::OnFire)) return 0.3f; // 火災中は30%出力

	// オイル漏れでエンジン出力低下
	const auto& oil = GetPartState(DamagePart::Oil1);
	float oilPenalty = oil.HasFlag(PartStatus::Leaking) ? 0.2f : 0.0f;

	return std::clamp(st.GetHPRatio() - oilPenalty, 0.0f, 1.0f);
}

float DamageModel::GetPitchControlFactor() const
{
	// エレベーター + 尾翼操縦系統の状態
	const auto& el0 = GetPartState(DamagePart::Elevator0);
	const auto& el1 = GetPartState(DamagePart::Elevator1);
	const auto& tc = GetPartState(DamagePart::TailControl);

	// 両エレベーターの平均有効度
	float elevatorFactor = (el0.IsAlive() ? el0.GetHPRatio() : 0.0f) * 0.5f
	                     + (el1.IsAlive() ? el1.GetHPRatio() : 0.0f) * 0.5f;

	// 操縦系統の有効度
	float controlFactor = tc.IsAlive() ? tc.GetHPRatio() : 0.0f;

	return std::clamp(elevatorFactor * controlFactor, 0.0f, 1.0f);
}

float DamageModel::GetRollControlFactor() const
{
	const auto& alL = GetPartState(DamagePart::Aileron_L);
	const auto& alR = GetPartState(DamagePart::Aileron_R);
	const auto& wc = GetPartState(DamagePart::WingControl);

	float aileronFactor = (alL.IsAlive() ? alL.GetHPRatio() : 0.0f) * 0.5f
	                    + (alR.IsAlive() ? alR.GetHPRatio() : 0.0f) * 0.5f;
	float controlFactor = wc.IsAlive() ? wc.GetHPRatio() : 0.0f;

	return std::clamp(aileronFactor * controlFactor, 0.0f, 1.0f);
}

float DamageModel::GetYawControlFactor() const
{
	const auto& rud = GetPartState(DamagePart::Rudder);
	const auto& tc = GetPartState(DamagePart::TailControl);

	float rudderFactor = rud.IsAlive() ? rud.GetHPRatio() : 0.0f;
	float controlFactor = tc.IsAlive() ? tc.GetHPRatio() : 0.0f;

	return std::clamp(rudderFactor * controlFactor, 0.0f, 1.0f);
}

float DamageModel::GetLeftWingLiftFactor() const
{
	// 翼端から順に破壊で揚力が減る
	const auto& w0 = GetPartState(DamagePart::Wing_L);   // 付け根
	const auto& w1 = GetPartState(DamagePart::Wing1_L);  // 中間
	const auto& w2 = GetPartState(DamagePart::Wing2_L);  // 翼端

	// 外側が切断されたら内側も機能しない
	float f2 = w2.IsAlive() ? w2.GetHPRatio() : 0.0f;
	float f1 = w1.IsAlive() ? w1.GetHPRatio() : 0.0f;
	float f0 = w0.IsAlive() ? w0.GetHPRatio() : 0.0f;

	// 中間が切断されたら翼端も失われる
	if (!w1.IsAlive()) f2 = 0.0f;
	// 付け根が切断されたら全て失われる
	if (!w0.IsAlive()) { f1 = 0.0f; f2 = 0.0f; }

	return f0 * 0.4f + f1 * 0.35f + f2 * 0.25f;
}

float DamageModel::GetRightWingLiftFactor() const
{
	const auto& w0 = GetPartState(DamagePart::Wing_R);
	const auto& w1 = GetPartState(DamagePart::Wing1_R);
	const auto& w2 = GetPartState(DamagePart::Wing2_R);

	float f2 = w2.IsAlive() ? w2.GetHPRatio() : 0.0f;
	float f1 = w1.IsAlive() ? w1.GetHPRatio() : 0.0f;
	float f0 = w0.IsAlive() ? w0.GetHPRatio() : 0.0f;

	if (!w1.IsAlive()) f2 = 0.0f;
	if (!w0.IsAlive()) { f1 = 0.0f; f2 = 0.0f; }

	return f0 * 0.4f + f1 * 0.35f + f2 * 0.25f;
}

float DamageModel::GetTotalFuelLeakRate() const
{
	float total = 0.0f;
	const auto& t1 = GetPartState(DamagePart::Tank1);
	const auto& t2 = GetPartState(DamagePart::Tank2);
	if (t1.HasFlag(PartStatus::Leaking)) total += t1.leakRate;
	if (t2.HasFlag(PartStatus::Leaking)) total += t2.leakRate;
	return total;
}

float DamageModel::GetDragIncreaseFactor() const
{
	// 破壊・切断されたパーツの数に応じて空気抵抗が増加
	float increase = 0.0f;
	for (int32_t i = 0; i < kPartCount; ++i) {
		const auto& st = partStates_[i];
		if (st.HasFlag(PartStatus::Destroyed)) {
			increase += 0.03f;  // 破壊パーツ1つにつき3%の抵抗増加
		} else if (st.HasFlag(PartStatus::Damaged)) {
			increase += 0.01f;  // 損傷パーツ1つにつき1%の抵抗増加
		}
		if (st.HasFlag(PartStatus::OnFire)) {
			increase += 0.02f;  // 火災中のパーツは追加抵抗
		}
	}
	return increase;
}

float DamageModel::GetAsymmetricRollMoment() const
{
	// 左右翼の揚力差 → 非対称ロールモーメント
	float leftLift = GetLeftWingLiftFactor();
	float rightLift = GetRightWingLiftFactor();

	// 揚力差によるロール方向
	return (rightLift - leftLift);
}


// ============================================================
// パーツ名文字列
// ============================================================
const char* DamageModel::GetPartName(DamagePart part)
{
	switch (part) {
	case DamagePart::Engine1:     return "Engine";
	case DamagePart::Propeller1:  return "Propeller";
	case DamagePart::Wing_L:      return "Wing L (root)";
	case DamagePart::Wing_R:      return "Wing R (root)";
	case DamagePart::Wing1_L:     return "Wing1 L (mid)";
	case DamagePart::Wing1_R:     return "Wing1 R (mid)";
	case DamagePart::Wing2_L:     return "Wing2 L (tip)";
	case DamagePart::Wing2_R:     return "Wing2 R (tip)";
	case DamagePart::Tail:        return "Tail";
	case DamagePart::Fuse:        return "Fuselage (front)";
	case DamagePart::Fuse1:       return "Fuselage (rear)";
	case DamagePart::Pilot:       return "Pilot";
	case DamagePart::Tank1:       return "Fuel Tank 1";
	case DamagePart::Tank2:       return "Fuel Tank 2";
	case DamagePart::Oil1:        return "Oil Line";
	case DamagePart::TailControl: return "Tail Control";
	case DamagePart::WingControl: return "Wing Control";
	case DamagePart::Fin:         return "Fin";
	case DamagePart::Rudder:      return "Rudder";
	case DamagePart::Elevator0:   return "Elevator L";
	case DamagePart::Elevator1:   return "Elevator R";
	case DamagePart::Aileron_L:   return "Aileron L";
	case DamagePart::Aileron_R:   return "Aileron R";
	default:                      return "Unknown";
	}
}


// ============================================================
// 水面との衝突・水没・浮力判定
// ============================================================
bool DamageModel::ProcessWaterCollision(
	MyMath::Vector3& position,
	const MyMath::Quaternion& orientation,
	MyMath::Vector3& velocity,
	MyMath::Vector3& angularVelocity,
	float dt,
	float waterY,
	float waterDepth,
	bool isSeaplane)
{
	if (waterDepth < 1.2f) {
		return false;
	}

	MyMath::Vector3 right = {
		1.0f - 2.0f * (orientation.y * orientation.y + orientation.z * orientation.z),
		2.0f * (orientation.x * orientation.y + orientation.w * orientation.z),
		2.0f * (orientation.x * orientation.z - orientation.w * orientation.y)
	};
	MyMath::Vector3 up = {
		2.0f * (orientation.x * orientation.y - orientation.w * orientation.z),
		1.0f - 2.0f * (orientation.x * orientation.x + orientation.z * orientation.z),
		2.0f * (orientation.y * orientation.z + orientation.w * orientation.x)
	};
	MyMath::Vector3 forward = {
		2.0f * (orientation.x * orientation.z + orientation.w * orientation.y),
		2.0f * (orientation.y * orientation.z - orientation.w * orientation.x),
		1.0f - 2.0f * (orientation.x * orientation.x + orientation.y * orientation.y)
	};

	float maxPenetration = 0.0f;
	bool hitWater = false;

	for (const auto& col : subColliders_) {
		MyMath::Vector3 centerWorld = {
			position.x + right.x * col.center.x + up.x * col.center.y + forward.x * col.center.z,
			position.y + right.y * col.center.x + up.y * col.center.y + forward.y * col.center.z,
			position.z + right.z * col.center.x + up.z * col.center.y + forward.z * col.center.z
		};
		float extentY = std::fabs(col.halfSize.x * right.y) +
		                std::fabs(col.halfSize.y * up.y) +
		                std::fabs(col.halfSize.z * forward.y);
		float lowestY = centerWorld.y - extentY;

		if (lowestY < waterY) {
			hitWater = true;
			float pen = waterY - lowestY;
			if (pen > maxPenetration) {
				maxPenetration = pen;
			}
			if (!isSeaplane) {
				ProcessHit(col.part, 280.0f);
			}
		}
	}

	if (!hitWater) {
		return false;
	}

	float speed = MyMath::Length(velocity);
	if (!isSeaplane) {
		// War Thunder 実仕様: 通常陸上機の深水域接触は強大な流体抵抗＋機体破壊
		float dragFactor = std::max(0.05f, 1.0f - 6.5f * dt);
		velocity.x *= dragFactor;
		velocity.y *= std::max(0.05f, 1.0f - 8.0f * dt);
		velocity.z *= dragFactor;
		angularVelocity.x += 2.5f * dt; // 水面に機首が突っ込む強いピッチダウントルク (+X = nose down)

		if (speed > 22.0f) {
			ProcessHit(DamagePart::Fuse, 400.0f);
			ProcessHit(DamagePart::Engine1, 400.0f);
			ProcessHit(DamagePart::Wing_L, 350.0f);
			ProcessHit(DamagePart::Wing_R, 350.0f);
		} else {
			// 低速着水でも深水域では浸水により沈没・大破
			ProcessHit(DamagePart::Fuse, 80.0f * dt);
			ProcessHit(DamagePart::Engine1, 120.0f * dt);
		}
	} else {
		// 水上機フック: 浮力＋水抵抗で水面滑走・着水可能
		float buoyancy = std::min(maxPenetration * 35.0f, 45.0f);
		velocity.y += buoyancy * dt;
		float waterDrag = std::max(0.5f, 1.0f - 0.85f * dt);
		velocity.x *= waterDrag;
		velocity.z *= waterDrag;
	}

	return true;
}
