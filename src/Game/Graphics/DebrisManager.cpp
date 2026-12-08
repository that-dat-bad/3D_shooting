#include "DebrisManager.h"
#include "../../engine/Graphics/Model/Object3dCommon.h"
#include "../../engine/Graphics/Particle/EffectManager.h"
#include "../../engine/Graphics/Particle/GPUParticleManager.h"
#include <random>

std::unique_ptr<DebrisManager> DebrisManager::instance_ = nullptr;

DebrisManager* DebrisManager::GetInstance() {
	if (!instance_) {
		instance_ = std::unique_ptr<DebrisManager>(new DebrisManager());
	}
	return instance_.get();
}

void DebrisObject::Update(float deltaTime) {
	lifetime -= deltaTime;

	// 重力と空気抵抗
	velocity.y -= gravity * deltaTime;
	velocity = Multiply(1.0f - drag * deltaTime, velocity);

	// 移動
	position = Add(position, Multiply(deltaTime, velocity));
	rotation = Add(rotation, Multiply(deltaTime, angularVelocity));

	// 自転行列 * 初期回転変換
	Matrix4x4 rotMat = MakeAffineMatrix(scale, rotation, { 0.0f, 0.0f, 0.0f });
	Matrix4x4 world = Multiply(rotMat, initialWorldMatrix);
	world.m[3][0] = position.x;
	world.m[3][1] = position.y;
	world.m[3][2] = position.z;

	if (object) {
		object->UpdateWithWorldMatrix(world);
	}

	// 定期的に航跡煙エフェクトを発生 (GPUパーティクル)
	emitSmokeTimer += deltaTime;
	if (emitSmokeTimer >= 0.08f) {
		emitSmokeTimer = 0.0f;
		if (GPUParticleManager* gpu = GPUParticleManager::GetInstance(); gpu && gpu->IsInitialized()) {
			GpuParticleEmitDesc smokeDesc{};
			smokeDesc.origin = position;
			smokeDesc.randomPositionRange = 0.35f;
			smokeDesc.minVelocity = { -1.2f, 0.4f, -1.2f };
			smokeDesc.maxVelocity = {  1.2f, 1.8f,  1.2f };
			smokeDesc.acceleration = { 0.0f, 1.5f, 0.0f };
			smokeDesc.minColor = { 0.08f, 0.08f, 0.09f, 0.45f };
			smokeDesc.maxColor = { 0.18f, 0.16f, 0.15f, 0.65f };
			smokeDesc.minLifeTime = 0.55f;
			smokeDesc.maxLifeTime = 0.95f;
			smokeDesc.minScale = 1.0f;
			smokeDesc.maxScale = 1.8f;
			smokeDesc.endScale = 3.8f;
			smokeDesc.scaleEasing = 0.5f;
			smokeDesc.minRotation = 0.0f;
			smokeDesc.maxRotation = 6.283185f;
			smokeDesc.minRotationSpeed = -1.0f;
			smokeDesc.maxRotationSpeed = 1.0f;
			smokeDesc.count = 2u;
			smokeDesc.flags = GPUParticleFlags::kFadeOut | GPUParticleFlags::kCurlNoise |
			                  GPUParticleFlags::kSoftParticle | GPUParticleFlags::kWorldUnitsPerSec;
			smokeDesc.shape = GPUParticleShape::SmokeCloud;
			smokeDesc.drag = 1.5f;
			smokeDesc.curlStrength = 4.5f;
			smokeDesc.curlFrequency = 0.10f;
			smokeDesc.softDistance = 2.5f;
			gpu->EnqueueRichEmit(smokeDesc);
		}
	}
}

void DebrisObject::Draw() {
	if (object) {
		object->Draw();
	}
}

void DebrisManager::Initialize(Object3dCommon* object3dCommon, Camera* camera) {
	object3dCommon_ = object3dCommon;
	camera_ = camera;
	debrisList_.clear();
}

void DebrisManager::Update(float deltaTime) {
	for (auto it = debrisList_.begin(); it != debrisList_.end();) {
		(*it)->Update(deltaTime);
		if ((*it)->IsDead()) {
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
	debrisList_.clear();
}

void DebrisManager::SpawnDebris(Model* model, const Matrix4x4& initialWorldMatrix, const Vector3& baseVelocity, const Vector3& ejectionForce, const std::string& targetNodeName) {
	if (!model || !object3dCommon_) return;

	auto debris = std::make_unique<DebrisObject>();
	debris->object = std::make_unique<Object3d>();
	debris->object->Initialize(object3dCommon_);
	if (camera_) {
		debris->object->SetCamera(camera_);
	}
	debris->object->SetModel(model);
	debris->object->SetTargetNodeName(targetNodeName);

	debris->initialWorldMatrix = initialWorldMatrix;
	debris->position = { initialWorldMatrix.m[3][0], initialWorldMatrix.m[3][1], initialWorldMatrix.m[3][2] };
	debris->rotation = { 0.0f, 0.0f, 0.0f }; // 自転オフセット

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
		debrisList_.erase(debrisList_.begin());
	}
	debrisList_.push_back(std::move(debris));
}
