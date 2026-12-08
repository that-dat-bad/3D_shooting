#include "FlightInstructor.h"
#include <cmath>
#include <algorithm>

void FlightInstructor::ApplyCorrection(
	float rawPitch, float rawRoll, float rawYaw,
	const MyMath::Quaternion& orientation,
	float& outPitch, float& outRoll, float& outYaw,
	bool isOnGround
) const
{
	// 無効時・地上滑走時・プレイヤー入力がある場合はそのまま返す
	outPitch = rawPitch;
	outRoll = rawRoll;
	outYaw = rawYaw;

	if (!enabled_ || isOnGround) { return; }

	// ロール補正 (機体Rightベクトルの世界Y成分で方位不変にバンクを検出)
	if (std::fabs(rawRoll) < 0.01f) {
		MyMath::Vector3 right = GetRightFromOrientation(orientation);
		MyMath::Vector3 up = GetUpFromOrientation(orientation);
		float rollError = -right.y;
		if (up.y < -0.15f) {
			rollError = (right.y >= 0.0f) ? -1.0f : 1.0f;
		}
		outRoll = rollError * correctionStrength_;
		outRoll = std::clamp(outRoll, -1.0f, 1.0f);
	}

	// ピッチ補正
	if (std::fabs(rawPitch) < 0.01f) {
		MyMath::Vector3 forward = GetForwardFromOrientation(orientation);
		float pitchError = forward.y;
		outPitch = pitchError * correctionStrength_;
		outPitch = std::clamp(outPitch, -1.0f, 1.0f);
	}
}

MyMath::Vector3 FlightInstructor::GetRightFromOrientation(const MyMath::Quaternion& q) const
{
	float x = q.x, y = q.y, z = q.z, w = q.w;
	return {
		1.0f - 2.0f * (y * y + z * z),
		2.0f * (x * y + w * z),
		2.0f * (x * z - w * y)
	};
}


MyMath::Vector3 FlightInstructor::GetUpFromOrientation(const MyMath::Quaternion& q) const
{
	float x = q.x, y = q.y, z = q.z, w = q.w;
	return {
		2.0f * (x * y - w * z),
		1.0f - 2.0f * (x * x + z * z),
		2.0f * (y * z + w * x)
	};
}

MyMath::Vector3 FlightInstructor::GetForwardFromOrientation(const MyMath::Quaternion& q) const
{
	float x = q.x, y = q.y, z = q.z, w = q.w;
	return {
		2.0f * (x * z + w * y),
		2.0f * (y * z - w * x),
		1.0f - 2.0f * (x * x + y * y)
	};
}
