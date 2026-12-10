#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../../engine/base/Math/MyMath.h"
#include "../../engine/io/json.hpp"

// Vector3 の JSON 変換
#ifndef MYMATH_VECTOR3_JSON_DEFINED
#define MYMATH_VECTOR3_JSON_DEFINED
namespace MyMath {
	inline void to_json(nlohmann::json& j, const Vector3& v) {
		j = nlohmann::json{ {"x", v.x}, {"y", v.y}, {"z", v.z} };
	}
	inline void from_json(const nlohmann::json& j, Vector3& v) {
		j.at("x").get_to(v.x);
		j.at("y").get_to(v.y);
		j.at("z").get_to(v.z);
	}
}
#endif

// ============================================================
// ミッション目標の型定義
// ============================================================

// ミッション目標の種類
enum class ObjectiveType {
	DestroyAll,          // 全敵を殲滅
	DestroyCount,        // N体以上の敵を撃破
	DestroyTarget,       // 特定のユニットを撃破
	ReachArea,           // 指定エリアに到達
	Survive,             // 制限時間まで生存
	EscortProtect,       // 護衛対象の生存
	AimLookDuration,     // マウス視線・機首操作の累計時間達成
	ThrottleHoldDuration,// 指定スロットル以上の維持時間達成
	PerformAction,       // プレイヤーアクション実演目標
	LandAtAirfield,      // 飛行場に着陸・減速停止
};

// フレームごとのプレイヤーアクション検知テレメトリ
struct PlayerActionTelemetry {
	float throttle = 0.0f;
	bool isWepActive = false;
	bool aimMoved = false;
	bool manualControlActive = false;
	bool flapCycled = false;
	bool airBrakeToggled = false;
	bool gearToggled = false;
	bool aoaLimiterToggled = false;
	bool countermeasureTriggered = false;
	bool weaponSwitched = false;
	bool isMissileSelected = false;
	bool missileLocked = false;
	bool firedGun = false;
	bool firedMissile = false;
	bool cameraZoomToggled = false;
	bool freeViewHeld = false;
	bool nvdToggled = false;
	bool isOnGround = false;
	float speedMps = 0.0f;
};

// ミッション目標の状態
enum class ObjectiveStatus {
	Inactive,   // 未開始
	Active,     // 進行中
	Completed,  // 達成
	Failed,     // 失敗
};

// ミッション目標のデータ
struct MissionObjective {
	std::string name = "Objective";
	std::string description = "";
	ObjectiveType type = ObjectiveType::DestroyAll;
	ObjectiveStatus status = ObjectiveStatus::Active;
	bool isPrimary = true;       // true: 主目標, false: 副目標
	bool isHidden = false;       // true: HUDに表示しない

	// --- 各目標タイプのパラメータ ---
	int requiredKills = 0;              // DestroyCount用: 必要撃破数
	int targetIndex = -1;               // DestroyTarget / EscortProtect用: 敵インデックス
	MyMath::Vector3 areaCenter{};       // ReachArea用: エリア中心
	float areaRadius = 100.0f;          // ReachArea用: エリア半径
	float duration = 300.0f;            // Survive / AimLookDuration / ThrottleHoldDuration用: 必要秒数
	float minHP = 0.0f;                 // EscortProtect用: 最低HP

	// --- 操縦目標・ゲート・操作制御・HUDガイド設定 ---
	float minThrottle = 0.0f;
	float startDelaySeconds = 0.0f;
	float guideAppearDelaySeconds = 0.0f;
	std::string guideTitle = "";
	std::string guideSub = "";
	bool showProgressBar = false;
	int gateStepIndex = 0;
	int gateTotalCount = 0;
	bool enableGatePassCheck = false;
	bool enableBoundaryLineCheck = false;
	bool waitRadioBeforeComplete = false;
	bool allowSteering = true;
	bool allowThrottle = true;
	bool allowWeapon = true;
	bool enableAltitudeAlerts = false;
	bool enableHighAltitudeCaution = false;
	std::string actionType = "";
	int requiredCount = 1;

	// --- ランタイム専用状態 ---
	float currentProgress = 0.0f;
	float activeElapsedSeconds = 0.0f;
	bool boundaryCrossed = false;
	float passFlashTimer = 0.0f;
	uint32_t actionCompletedMask = 0u;
	int actionCount = 0;
};

// ============================================================
// JSON シリアライズ / デシリアライズ
// ============================================================

// ObjectiveType → 文字列変換
inline const char* ObjectiveTypeToString(ObjectiveType type) {
	switch (type) {
	case ObjectiveType::DestroyAll:           return "DestroyAll";
	case ObjectiveType::DestroyCount:         return "DestroyCount";
	case ObjectiveType::DestroyTarget:        return "DestroyTarget";
	case ObjectiveType::ReachArea:            return "ReachArea";
	case ObjectiveType::Survive:              return "Survive";
	case ObjectiveType::EscortProtect:        return "EscortProtect";
	case ObjectiveType::AimLookDuration:      return "AimLookDuration";
	case ObjectiveType::ThrottleHoldDuration: return "ThrottleHoldDuration";
	case ObjectiveType::PerformAction:        return "PerformAction";
	case ObjectiveType::LandAtAirfield:       return "LandAtAirfield";
	default:                                  return "DestroyAll";
	}
}

// 文字列 → ObjectiveType 変換
inline ObjectiveType StringToObjectiveType(const std::string& str) {
	if (str == "DestroyCount")         return ObjectiveType::DestroyCount;
	if (str == "DestroyTarget")        return ObjectiveType::DestroyTarget;
	if (str == "ReachArea")            return ObjectiveType::ReachArea;
	if (str == "Survive")              return ObjectiveType::Survive;
	if (str == "EscortProtect")        return ObjectiveType::EscortProtect;
	if (str == "AimLookDuration")      return ObjectiveType::AimLookDuration;
	if (str == "ThrottleHoldDuration") return ObjectiveType::ThrottleHoldDuration;
	if (str == "PerformAction")        return ObjectiveType::PerformAction;
	if (str == "LandAtAirfield")       return ObjectiveType::LandAtAirfield;
	return ObjectiveType::DestroyAll;
}

// ObjectiveStatus → 文字列変換
inline const char* ObjectiveStatusToString(ObjectiveStatus status) {
	switch (status) {
	case ObjectiveStatus::Inactive:  return "Inactive";
	case ObjectiveStatus::Active:    return "Active";
	case ObjectiveStatus::Completed: return "Completed";
	case ObjectiveStatus::Failed:    return "Failed";
	default:                         return "Active";
	}
}

// 文字列 → ObjectiveStatus 変換
inline ObjectiveStatus StringToObjectiveStatus(const std::string& str) {
	if (str == "Inactive")  return ObjectiveStatus::Inactive;
	if (str == "Completed") return ObjectiveStatus::Completed;
	if (str == "Failed")    return ObjectiveStatus::Failed;
	return ObjectiveStatus::Active;
}

inline void to_json(nlohmann::json& j, const MissionObjective& o) {
	j = nlohmann::json{
		{"name", o.name},
		{"description", o.description},
		{"type", ObjectiveTypeToString(o.type)},
		{"status", ObjectiveStatusToString(o.status)},
		{"isPrimary", o.isPrimary},
		{"isHidden", o.isHidden},
		{"requiredKills", o.requiredKills},
		{"targetIndex", o.targetIndex},
		{"areaCenter", o.areaCenter},
		{"areaRadius", o.areaRadius},
		{"duration", o.duration},
		{"minHP", o.minHP},
		{"minThrottle", o.minThrottle},
		{"startDelaySeconds", o.startDelaySeconds},
		{"guideAppearDelaySeconds", o.guideAppearDelaySeconds},
		{"guideTitle", o.guideTitle},
		{"guideSub", o.guideSub},
		{"showProgressBar", o.showProgressBar},
		{"gateStepIndex", o.gateStepIndex},
		{"gateTotalCount", o.gateTotalCount},
		{"enableGatePassCheck", o.enableGatePassCheck},
		{"enableBoundaryLineCheck", o.enableBoundaryLineCheck},
		{"waitRadioBeforeComplete", o.waitRadioBeforeComplete},
		{"allowSteering", o.allowSteering},
		{"allowThrottle", o.allowThrottle},
		{"allowWeapon", o.allowWeapon},
		{"enableAltitudeAlerts", o.enableAltitudeAlerts},
		{"enableHighAltitudeCaution", o.enableHighAltitudeCaution},
		{"actionType", o.actionType},
		{"requiredCount", o.requiredCount}
	};
}

inline void from_json(const nlohmann::json& j, MissionObjective& o) {
	if (j.contains("name"))        j.at("name").get_to(o.name);
	if (j.contains("description")) j.at("description").get_to(o.description);
	if (j.contains("type")) {
		std::string typeStr;
		j.at("type").get_to(typeStr);
		o.type = StringToObjectiveType(typeStr);
	}
	if (j.contains("status")) {
		std::string statusStr;
		j.at("status").get_to(statusStr);
		o.status = StringToObjectiveStatus(statusStr);
	}
	if (j.contains("isPrimary"))     j.at("isPrimary").get_to(o.isPrimary);
	if (j.contains("isHidden"))      j.at("isHidden").get_to(o.isHidden);
	if (j.contains("requiredKills")) j.at("requiredKills").get_to(o.requiredKills);
	if (j.contains("targetIndex"))   j.at("targetIndex").get_to(o.targetIndex);
	if (j.contains("areaCenter"))    j.at("areaCenter").get_to(o.areaCenter);
	if (j.contains("areaRadius"))    j.at("areaRadius").get_to(o.areaRadius);
	if (j.contains("duration"))      j.at("duration").get_to(o.duration);
	if (j.contains("minHP"))         j.at("minHP").get_to(o.minHP);
	if (j.contains("minThrottle"))             j.at("minThrottle").get_to(o.minThrottle);
	if (j.contains("startDelaySeconds"))       j.at("startDelaySeconds").get_to(o.startDelaySeconds);
	if (j.contains("guideAppearDelaySeconds")) j.at("guideAppearDelaySeconds").get_to(o.guideAppearDelaySeconds);
	if (j.contains("guideTitle"))              j.at("guideTitle").get_to(o.guideTitle);
	if (j.contains("guideSub"))                j.at("guideSub").get_to(o.guideSub);
	if (j.contains("showProgressBar"))         j.at("showProgressBar").get_to(o.showProgressBar);
	if (j.contains("gateStepIndex"))           j.at("gateStepIndex").get_to(o.gateStepIndex);
	if (j.contains("gateTotalCount"))          j.at("gateTotalCount").get_to(o.gateTotalCount);
	if (j.contains("enableGatePassCheck"))     j.at("enableGatePassCheck").get_to(o.enableGatePassCheck);
	if (j.contains("enableBoundaryLineCheck")) j.at("enableBoundaryLineCheck").get_to(o.enableBoundaryLineCheck);
	if (j.contains("waitRadioBeforeComplete")) j.at("waitRadioBeforeComplete").get_to(o.waitRadioBeforeComplete);
	if (j.contains("allowSteering"))           j.at("allowSteering").get_to(o.allowSteering);
	if (j.contains("allowThrottle"))           j.at("allowThrottle").get_to(o.allowThrottle);
	if (j.contains("allowWeapon"))             j.at("allowWeapon").get_to(o.allowWeapon);
	if (j.contains("enableAltitudeAlerts"))    j.at("enableAltitudeAlerts").get_to(o.enableAltitudeAlerts);
	if (j.contains("enableHighAltitudeCaution")) j.at("enableHighAltitudeCaution").get_to(o.enableHighAltitudeCaution);
	if (j.contains("actionType"))              j.at("actionType").get_to(o.actionType);
	if (j.contains("requiredCount"))           j.at("requiredCount").get_to(o.requiredCount);

	o.currentProgress = 0.0f;
	o.activeElapsedSeconds = 0.0f;
	o.boundaryCrossed = false;
	o.passFlashTimer = 0.0f;
	o.actionCompletedMask = 0u;
	o.actionCount = 0;
}
