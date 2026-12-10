#include "DebrisManager.h"
#include "../../engine/Graphics/Model/Object3dCommon.h"
#include "../../engine/Graphics/Particle/EffectManager.h"
#include "../../engine/Graphics/Particle/GPUParticleManager.h"
#include "../../engine/Graphics/System/DirectXCommon.h"
#include <algorithm>
#include <cmath>
#include <random>
using namespace dawnEngine;

std::unique_ptr<DebrisManager> DebrisManager::sInstance_ = nullptr;

DebrisManager* DebrisManager::GetInstance() {
	if (!sInstance_) {
		sInstance_ = std::make_unique<DebrisManager>(PassKey{});
	}
	return sInstance_.get();
}

namespace {
	Quaternion MakeAxisAngleQuatLocal(const Vector3& axis, float angle) {
		const float half = angle * 0.5f;
		const float s = std::sin(half);
		return { axis.x * s, axis.y * s, axis.z * s, std::cos(half) };
	}

	Quaternion MultiplyQuatLocal(const Quaternion& a, const Quaternion& b) {
		return {
			a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
			a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
			a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
			a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
		};
	}

	Quaternion NormalizeQuatLocal(const Quaternion& q) {
		const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
		if (len > 1e-5f) {
			const float inv = 1.0f / len;
			return { q.x * inv, q.y * inv, q.z * inv, q.w * inv };
		}
		return { 0.0f, 0.0f, 0.0f, 1.0f };
	}
}

void DebrisObject::Update(float deltaTime, const std::function<float(float, float)>& groundHeightQuery) {
	age += deltaTime;
	lifetime -= deltaTime;
	if (groundSparkCooldown > 0.0f) {
		groundSparkCooldown = (std::max)(0.0f, groundSparkCooldown - deltaTime);
	}

	// 重力と指数減衰の空気抵抗
	velocity.y -= gravity * deltaTime;
	const float dragFactor = std::exp(-(std::max)(0.0f, drag) * (std::max)(0.0f, deltaTime));
	velocity = Multiply(dragFactor, velocity);

	// 移動
	position = Add(position, Multiply(deltaTime, velocity));

	// クォータニオンで重心回りにタンブリング回転
	const float angSpeed = Length(angularVelocity);
	const float angDelta = angSpeed * deltaTime;
	if (angDelta > 1e-5f && angSpeed > 1e-5f) {
		const Vector3 axis = Multiply(1.0f / angSpeed, angularVelocity);
		const Quaternion dq = MakeAxisAngleQuatLocal(axis, angDelta);
		spinOrientation = NormalizeQuatLocal(MultiplyQuatLocal(dq, spinOrientation));
	}

	// 地面・水面バウンド＆スリップ
	if (groundHeightQuery) {
		const float floorY = groundHeightQuery(position.x, position.z);
		if (position.y < floorY + radius) {
			position.y = floorY + radius;
			if (velocity.y < -2.0f) {
				velocity.y = -velocity.y * 0.25f;
			} else {
				velocity.y = 0.0f;
			}
			const float groundFriction = std::exp(-3.5f * (std::max)(0.0f, deltaTime));
			velocity.x *= groundFriction;
			velocity.z *= groundFriction;
			const float spinDamp = std::exp(-3.0f * (std::max)(0.0f, deltaTime));
			angularVelocity = Multiply(spinDamp, angularVelocity);

			const float speed = Length(velocity);
			if (groundSparkCooldown <= 0.0f && speed > 12.0f) {
				groundSparkCooldown = 0.08f;
				if (GPUParticleManager* gpu = GPUParticleManager::GetInstance(); gpu && gpu->IsInitialized()) {
					GpuParticleEmitDesc sparkDesc{};
					sparkDesc.origin = { position.x, floorY + 0.05f, position.z };
					sparkDesc.randomPositionRange = 0.25f;
					sparkDesc.minLifeTime = 0.18f;
					sparkDesc.maxLifeTime = 0.42f;
					sparkDesc.minScale = 0.08f;
					sparkDesc.maxScale = 0.18f;
					sparkDesc.endScale = 0.02f;
					sparkDesc.scaleEasing = 0.7f;
					sparkDesc.minColor = { 1.0f, 0.72f, 0.25f, 0.95f };
					sparkDesc.maxColor = { 1.0f, 0.95f, 0.55f, 1.00f };
					sparkDesc.acceleration = { 0.0f, -14.0f, 0.0f };
					sparkDesc.count = 6u;
					sparkDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kAdditive |
					                  GPUParticleFlags::kBlackbody | GPUParticleFlags::kStretched |
					                  GPUParticleFlags::kSphereEmit | GPUParticleFlags::kWorldUnitsPerSec;
					sparkDesc.shape = GPUParticleShape::SparkStreak;
					sparkDesc.radialSpeedMin = 4.0f;
					sparkDesc.radialSpeedMax = 12.0f;
					sparkDesc.drag = 0.8f;
					sparkDesc.stretchFactor = 0.05f;
					sparkDesc.minTemperature = 0.85f;
					sparkDesc.maxTemperature = 1.15f;
					sparkDesc.coolingRate = 0.7f;
					sparkDesc.emissiveIntensity = 1.7f;
					gpu->EnqueueRichEmit(sparkDesc);

					GpuParticleEmitDesc dustDesc{};
					dustDesc.origin = { position.x, floorY + 0.12f, position.z };
					dustDesc.randomPositionRange = 0.35f;
					dustDesc.minVelocity = { -2.5f, 1.2f, -2.5f };
					dustDesc.maxVelocity = {  2.5f, 3.8f,  2.5f };
					dustDesc.acceleration = { 0.0f, 0.8f, 0.0f };
					dustDesc.minColor = { 0.55f, 0.52f, 0.46f, 0.28f };
					dustDesc.maxColor = { 0.65f, 0.62f, 0.56f, 0.40f };
					dustDesc.minLifeTime = 0.35f;
					dustDesc.maxLifeTime = 0.65f;
					dustDesc.minScale = 0.45f;
					dustDesc.maxScale = 0.75f;
					dustDesc.endScale = 2.10f;
					dustDesc.scaleEasing = 0.55f;
					dustDesc.minRotation = 0.0f;
					dustDesc.maxRotation = 6.283185f;
					dustDesc.minRotationSpeed = -1.5f;
					dustDesc.maxRotationSpeed = 1.5f;
					dustDesc.count = 3u;
					dustDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kCurlNoise |
					                 GPUParticleFlags::kSoftParticle | GPUParticleFlags::kWorldUnitsPerSec;
					dustDesc.shape = GPUParticleShape::SmokeCloud;
					dustDesc.drag = 2.4f;
					dustDesc.curlStrength = 3.0f;
					dustDesc.curlFrequency = 0.18f;
					dustDesc.softDistance = 2.0f;
					gpu->EnqueueRichEmit(dustDesc);
				}
			}
		}
	}

	// 自転行列 * 初期姿勢変換（重心位置へ平行移動）
	Matrix4x4 rotMat = MakeAffineMatrix(scale, spinOrientation, { 0.0f, 0.0f, 0.0f });
	Matrix4x4 world = Multiply(rotMat, initialWorldMatrix);
	world.m[3][0] = position.x;
	world.m[3][1] = position.y;
	world.m[3][2] = position.z;

	if (object) {
		object->UpdateWithWorldMatrix(world);
	}

	// ちぎれた直後の細かな金属片・火花飛散
	if (age < 0.45f) {
		shedTimer += deltaTime;
		if (shedTimer >= 0.055f) {
			shedTimer = 0.0f;
			if (GPUParticleManager* gpu = GPUParticleManager::GetInstance(); gpu && gpu->IsInitialized()) {
				const Vector3 baseShedVel = Multiply(0.6f, velocity);

				GpuParticleEmitDesc fleckDesc{};
				fleckDesc.origin = position;
				fleckDesc.randomPositionRange = 0.28f;
				fleckDesc.minVelocity = Add(baseShedVel, { -5.0f, -3.0f, -5.0f });
				fleckDesc.maxVelocity = Add(baseShedVel, {  5.0f,  4.0f,  5.0f });
				fleckDesc.acceleration = { 0.0f, -9.8f, 0.0f };
				fleckDesc.minColor = { 0.72f, 0.76f, 0.82f, 0.90f };
				fleckDesc.maxColor = { 0.95f, 0.97f, 1.00f, 1.00f };
				fleckDesc.minLifeTime = 0.55f;
				fleckDesc.maxLifeTime = 1.15f;
				fleckDesc.minScale = 0.08f;
				fleckDesc.maxScale = 0.18f;
				fleckDesc.endScale = 0.06f;
				fleckDesc.scaleEasing = 0.8f;
				fleckDesc.minRotationSpeed = -16.0f;
				fleckDesc.maxRotationSpeed = 16.0f;
				fleckDesc.count = 3u;
				fleckDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kCurlNoise |
				                  GPUParticleFlags::kWakeInteract | GPUParticleFlags::kWorldUnitsPerSec;
				fleckDesc.shape = GPUParticleShape::ChaffFoil;
				fleckDesc.drag = 2.0f;
				fleckDesc.curlStrength = 5.5f;
				fleckDesc.curlFrequency = 0.18f;
				fleckDesc.emissiveIntensity = 1.25f;
				fleckDesc.wakeSensitivity = 1.15f;
				gpu->EnqueueRichEmit(fleckDesc);

				GpuParticleEmitDesc shedSparkDesc{};
				shedSparkDesc.origin = position;
				shedSparkDesc.randomPositionRange = 0.22f;
				shedSparkDesc.minVelocity = Add(baseShedVel, { -4.5f, -3.5f, -4.5f });
				shedSparkDesc.maxVelocity = Add(baseShedVel, {  4.5f,  3.5f,  4.5f });
				shedSparkDesc.acceleration = { 0.0f, -12.0f, 0.0f };
				shedSparkDesc.minColor = { 1.0f, 0.72f, 0.28f, 0.95f };
				shedSparkDesc.maxColor = { 1.0f, 0.95f, 0.65f, 1.00f };
				shedSparkDesc.minLifeTime = 0.14f;
				shedSparkDesc.maxLifeTime = 0.30f;
				shedSparkDesc.minScale = 0.08f;
				shedSparkDesc.maxScale = 0.16f;
				shedSparkDesc.endScale = 0.02f;
				shedSparkDesc.scaleEasing = 0.7f;
				shedSparkDesc.count = 2u;
				shedSparkDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kAdditive |
				                      GPUParticleFlags::kBlackbody | GPUParticleFlags::kStretched |
				                      GPUParticleFlags::kWorldUnitsPerSec;
				shedSparkDesc.shape = GPUParticleShape::SparkStreak;
				shedSparkDesc.drag = 0.8f;
				shedSparkDesc.stretchFactor = 0.05f;
				shedSparkDesc.minTemperature = 0.85f;
				shedSparkDesc.maxTemperature = 1.10f;
				shedSparkDesc.coolingRate = 0.9f;
				shedSparkDesc.emissiveIntensity = 1.8f;
				gpu->EnqueueRichEmit(shedSparkDesc);
			}
		}
	}

	// 定期的に航跡煙／ダストエフェクトを発生 (GPUパーティクル)
	if (emitSmoke && age < smokeDuration) {
		emitSmokeTimer += deltaTime;
		if (emitSmokeTimer >= 0.08f) {
			emitSmokeTimer = 0.0f;
			if (GPUParticleManager* gpu = GPUParticleManager::GetInstance(); gpu && gpu->IsInitialized()) {
				GpuParticleEmitDesc smokeDesc{};
				smokeDesc.origin = position;
				smokeDesc.randomPositionRange = lightSmoke ? 0.18f : 0.35f;
				smokeDesc.minVelocity = { -1.2f, 0.4f, -1.2f };
				smokeDesc.maxVelocity = {  1.2f, 1.8f,  1.2f };
				smokeDesc.acceleration = { 0.0f, 1.5f, 0.0f };
				if (lightSmoke) {
					smokeDesc.minColor = { 0.72f, 0.76f, 0.82f, 0.20f };
					smokeDesc.maxColor = { 0.88f, 0.92f, 0.96f, 0.32f };
					smokeDesc.minLifeTime = 0.32f;
					smokeDesc.maxLifeTime = 0.62f;
					smokeDesc.minScale = 0.30f;
					smokeDesc.maxScale = 0.60f;
					smokeDesc.endScale = 1.80f;
					smokeDesc.count = 1u;
					smokeDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kCurlNoise |
					                  GPUParticleFlags::kWakeInteract | GPUParticleFlags::kSoftParticle |
					                  GPUParticleFlags::kWorldUnitsPerSec;
					smokeDesc.shape = GPUParticleShape::VaporMist;
					smokeDesc.wakeSensitivity = 1.1f;
				} else {
					smokeDesc.minColor = { 0.08f, 0.08f, 0.09f, 0.45f };
					smokeDesc.maxColor = { 0.18f, 0.16f, 0.15f, 0.65f };
					smokeDesc.minLifeTime = 0.55f;
					smokeDesc.maxLifeTime = 0.95f;
					smokeDesc.minScale = 1.0f;
					smokeDesc.maxScale = 1.8f;
					smokeDesc.endScale = 3.8f;
					smokeDesc.count = 2u;
					smokeDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kCurlNoise |
					                  GPUParticleFlags::kSoftParticle | GPUParticleFlags::kWorldUnitsPerSec;
					smokeDesc.shape = GPUParticleShape::SmokeCloud;
				}
				smokeDesc.scaleEasing = 0.5f;
				smokeDesc.minRotation = 0.0f;
				smokeDesc.maxRotation = 6.283185f;
				smokeDesc.minRotationSpeed = -1.0f;
				smokeDesc.maxRotationSpeed = 1.0f;
				smokeDesc.drag = 1.5f;
				smokeDesc.curlStrength = 4.5f;
				smokeDesc.curlFrequency = 0.10f;
				smokeDesc.softDistance = 2.5f;
				gpu->EnqueueRichEmit(smokeDesc);
			}
		}
	}
}

void DebrisObject::Draw() {
	if (object) {
		object->Draw();
	}
}

void DebrisManager::RetireDebris(std::unique_ptr<DebrisObject> debris) {
	if (!debris) {
		return;
	}
	RetiredDebris retired{};
	retired.debris = std::move(debris);
	retired.framesRemaining = DirectXCommon::kSwapChainBufferCount_ + 1;
	retiredDebris_.push_back(std::move(retired));
}

void DebrisManager::TickRetiredDebris() {
	for (auto it = retiredDebris_.begin(); it != retiredDebris_.end();) {
		if (it->framesRemaining <= 1) {
			it = retiredDebris_.erase(it);
		} else {
			--(it->framesRemaining);
			++it;
		}
	}
}

void DebrisManager::Initialize(Object3dCommon* object3dCommon, Camera* camera) {
	object3dCommon_ = object3dCommon;
	camera_ = camera;
	groundHeightQuery_ = nullptr;
	Clear();
}

void DebrisManager::Update(float deltaTime) {
	TickRetiredDebris();

	for (auto it = debrisList_.begin(); it != debrisList_.end();) {
		(*it)->Update(deltaTime, groundHeightQuery_);
		if ((*it)->IsDead()) {
			RetireDebris(std::move(*it));
			it = debrisList_.erase(it);
		} else {
			++it;
		}
	}
}

void DebrisManager::Draw() {
	for (auto& debris : debrisList_) {
		debris->Draw();
	}
}

void DebrisManager::Clear() {
	for (auto& d : debrisList_) {
		RetireDebris(std::move(d));
	}
	debrisList_.clear();
}

bool DebrisManager::SpawnDetachedPart(
	Model* sourceModel,
	const Matrix4x4& sourceWorldMatrix,
	const std::vector<std::string>& targetNodeNames,
	const std::unordered_set<std::string>& includeBoneNames,
	const std::unordered_set<std::string>& excludeBoneNames,
	const Vector3& baseVelocity,
	const Vector3& ejectionForce,
	const DebrisSpawnOptions& options,
	Vector3* outWorldPivot) {
	if (!sourceModel || !object3dCommon_) {
		return false;
	}

	Vector3 localPivot{};
	Vector3 halfExtents{};
	std::unique_ptr<Model> subModel = sourceModel->CreateDetachedSubModel(
		targetNodeNames, includeBoneNames, excludeBoneNames, &localPivot, &halfExtents);
	if (!subModel) {
		return false;
	}

	const Vector3 worldPivot = TransformV3(localPivot, sourceWorldMatrix);
	Matrix4x4 initialOrient = sourceWorldMatrix;
	initialOrient.m[3][0] = 0.0f;
	initialOrient.m[3][1] = 0.0f;
	initialOrient.m[3][2] = 0.0f;

	auto debris = std::make_unique<DebrisObject>();
	debris->ownedModel = std::move(subModel);
	debris->object = std::make_unique<Object3d>();
	debris->object->Initialize(object3dCommon_);
	if (camera_) {
		debris->object->SetCamera(camera_);
	}
	debris->object->SetModel(debris->ownedModel.get());

	debris->initialWorldMatrix = initialOrient;
	debris->position = worldPivot;
	debris->rotation = { 0.0f, 0.0f, 0.0f };
	debris->spinOrientation = { 0.0f, 0.0f, 0.0f, 1.0f };

	const float maxHalf = (std::max)({ halfExtents.x, halfExtents.y, halfExtents.z });
	debris->radius = std::clamp(maxHalf * 0.5f, 0.12f, 0.8f);
	debris->lifetime = options.lifetime;
	debris->maxLifetime = options.lifetime;
	debris->drag = options.drag;
	debris->gravity = options.gravity;
	debris->emitSmoke = options.emitSmoke;
	debris->smokeDuration = options.smokeDuration;
	debris->lightSmoke = options.lightSmoke;

	static std::random_device rd;
	static std::mt19937 gen(rd());
	const float spinLo = (std::min)(options.spinMin, options.spinMax);
	const float spinHi = (std::max)(options.spinMin, options.spinMax);
	const float spread = (std::max)(0.0f, options.randomVelocitySpread);
	std::uniform_real_distribution<float> rotDist(spinLo, spinHi);
	std::uniform_real_distribution<float> randForce(-spread, spread);

	const Vector3 randomVec = { randForce(gen), randForce(gen), randForce(gen) };
	debris->velocity = Add(Add(baseVelocity, ejectionForce), randomVec);
	debris->angularVelocity = { rotDist(gen), rotDist(gen), rotDist(gen) };

	Matrix4x4 initWorld = initialOrient;
	initWorld.m[3][0] = worldPivot.x;
	initWorld.m[3][1] = worldPivot.y;
	initWorld.m[3][2] = worldPivot.z;
	debris->object->UpdateWithWorldMatrix(initWorld);

	if (debrisList_.size() >= kMaxDebrisCount) {
		RetireDebris(std::move(debrisList_.front()));
		debrisList_.erase(debrisList_.begin());
	}
	debrisList_.push_back(std::move(debris));

	if (outWorldPivot) {
		*outWorldPivot = worldPivot;
	}
	return true;
}

void DebrisManager::SpawnDebris(Model* model, const Matrix4x4& initialWorldMatrix, const Vector3& baseVelocity, const Vector3& ejectionForce, const std::string& targetNodeName) {
	if (!model || !object3dCommon_) return;

	if (!targetNodeName.empty()) {
		if (SpawnDetachedPart(model, initialWorldMatrix, { targetNodeName }, {}, {}, baseVelocity, ejectionForce)) {
			return;
		}
	}

	auto debris = std::make_unique<DebrisObject>();
	debris->object = std::make_unique<Object3d>();
	debris->object->Initialize(object3dCommon_);
	if (camera_) {
		debris->object->SetCamera(camera_);
	}
	debris->object->SetModel(model);
	debris->object->SetTargetNodeName(targetNodeName);

	Matrix4x4 initialOrient = initialWorldMatrix;
	initialOrient.m[3][0] = 0.0f;
	initialOrient.m[3][1] = 0.0f;
	initialOrient.m[3][2] = 0.0f;
	debris->initialWorldMatrix = initialOrient;
	debris->position = { initialWorldMatrix.m[3][0], initialWorldMatrix.m[3][1], initialWorldMatrix.m[3][2] };
	debris->rotation = { 0.0f, 0.0f, 0.0f }; // 自転オフセット
	debris->spinOrientation = { 0.0f, 0.0f, 0.0f, 1.0f };

	// ランダムな自転角速度
	static std::random_device rd;
	static std::mt19937 gen(rd());
	std::uniform_real_distribution<float> rotDist(-5.0f, 5.0f);
	std::uniform_real_distribution<float> randForce(-3.0f, 3.0f);

	Vector3 randomVec = { randForce(gen), randForce(gen), randForce(gen) };
	debris->velocity = Add(Add(baseVelocity, ejectionForce), randomVec);
	debris->angularVelocity = { rotDist(gen), rotDist(gen), rotDist(gen) };
	debris->lifetime = 6.0f;

	if (debrisList_.size() >= kMaxDebrisCount) {
		RetireDebris(std::move(debrisList_.front()));
		debrisList_.erase(debrisList_.begin());
	}
	debrisList_.push_back(std::move(debris));
}
