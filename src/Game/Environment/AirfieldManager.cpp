#include "AirfieldManager.h"
#include "../../engine/Graphics/Model/Object3dCommon.h"
#include "../../engine/Graphics/Model/ModelManager.h"
#include "../../engine/Graphics/System/DirectXCommon.h"
#include "../../engine/Graphics/System/TextureManager.h"
#include "../../engine/Graphics/Camera/Camera.h"
#include <algorithm>
#include <cmath>
using namespace DawnEngine;

namespace {
	constexpr float kPi = 3.14159265358979323846f;
	constexpr float kFoundationTopY = 0.14f;
	constexpr float kFoundationBottomY = -3.0f;
	constexpr float kDeckY = AirfieldSpecDefaults::kDeckSurfaceOffsetY;
	constexpr float kMarkingY = 0.26f;

	enum MaterialSlot : uint32_t {
		kMatPavement = 0,
		kMatRubber = 1,
		kMatMarkingWhite = 2,
		kMatMarkingYellow = 3,
		kMatWall = 4,
		kMatRoof = 5,
		kMatGlass = 6,
		kMatLightWhite = 7,
		kMatLightAccent = 8,
		kMatCount = 9
	};

	struct MeshBuilder {
		Model::ModelData data;
		std::vector<std::vector<uint32_t>> indicesByMat;

		explicit MeshBuilder(bool isRegional) {
			indicesByMat.resize(kMatCount);
			data.materials.resize(kMatCount);

			auto setMat = [&](uint32_t idx, const Vector4& baseCol, float shininess, float spec,
				const Vector3& emissive = { 0.0f, 0.0f, 0.0f }, float emissiveInt = 0.0f) {
				auto& m = data.materials[idx];
				m.textureFilePath = "assets/textures/white1x1.png";
				m.baseColor = baseCol;
				m.shininess = shininess;
				m.specularIntensity = spec;
				m.environmentCoefficient = 0.0f;
				m.emissiveColor = emissive;
				m.emissiveIntensity = emissiveInt;
			};

			if (isRegional) {
				setMat(kMatPavement, { 0.16f, 0.17f, 0.20f, 1.0f }, 14.0f, 0.25f);
				setMat(kMatWall,     { 0.76f, 0.79f, 0.82f, 1.0f }, 16.0f, 0.20f);
				setMat(kMatRoof,     { 0.18f, 0.32f, 0.46f, 1.0f }, 36.0f, 0.55f);
			} else {
				setMat(kMatPavement, { 0.35f, 0.37f, 0.39f, 1.0f }, 12.0f, 0.20f);
				setMat(kMatWall,     { 0.29f, 0.31f, 0.33f, 1.0f }, 12.0f, 0.15f);
				setMat(kMatRoof,     { 0.22f, 0.26f, 0.20f, 1.0f }, 16.0f, 0.20f);
			}
			setMat(kMatRubber,       { 0.12f, 0.13f, 0.14f, 1.0f }, 8.0f, 0.10f);
			setMat(kMatMarkingWhite, { 0.94f, 0.94f, 0.94f, 1.0f }, 18.0f, 0.30f);
			setMat(kMatMarkingYellow,{ 0.90f, 0.72f, 0.18f, 1.0f }, 18.0f, 0.30f);
			setMat(kMatGlass,        { 0.11f, 0.23f, 0.31f, 1.0f }, 80.0f, 0.90f);
			setMat(kMatLightWhite,   { 1.00f, 0.96f, 0.86f, 1.0f }, 32.0f, 0.50f, { 1.00f, 0.94f, 0.80f }, 3.2f);
			setMat(kMatLightAccent,  { 1.00f, 0.28f, 0.16f, 1.0f }, 32.0f, 0.50f, { 1.00f, 0.24f, 0.14f }, 3.8f);
		}

		uint32_t AddVertex(const Vector3& pos, const Vector3& normal, const Vector2& uv = { 0.5f, 0.5f }) {
			Model::VertexData v{};
			v.position = { pos.x, pos.y, pos.z, 1.0f };
			v.texcoord = uv;
			v.normal = normal;
			v.weight = { 0.0f, 0.0f, 0.0f, 0.0f };
			v.indices[0] = v.indices[1] = v.indices[2] = v.indices[3] = 0;
			const uint32_t idx = static_cast<uint32_t>(data.vertices.size());
			data.vertices.push_back(v);
			return idx;
		}

		void AddQuad(const Vector3& p0, const Vector3& p1, const Vector3& p2, const Vector3& p3,
			const Vector3& outwardNormal, uint32_t matIdx) {
			const Vector3 e1 = { p1.x - p0.x, p1.y - p0.y, p1.z - p0.z };
			const Vector3 e2 = { p2.x - p0.x, p2.y - p0.y, p2.z - p0.z };
			const Vector3 c = {
				e1.y * e2.z - e1.z * e2.y,
				e1.z * e2.x - e1.x * e2.z,
				e1.x * e2.y - e1.y * e2.x
			};
			const float dotN = c.x * outwardNormal.x + c.y * outwardNormal.y + c.z * outwardNormal.z;

			const uint32_t i0 = AddVertex(p0, outwardNormal, { 0.0f, 0.0f });
			const uint32_t i1 = AddVertex(p1, outwardNormal, { 1.0f, 0.0f });
			const uint32_t i2 = AddVertex(p2, outwardNormal, { 1.0f, 1.0f });
			const uint32_t i3 = AddVertex(p3, outwardNormal, { 0.0f, 1.0f });

			auto& dst = indicesByMat[matIdx];
			if (dotN >= 0.0f) {
				dst.push_back(i0); dst.push_back(i1); dst.push_back(i2);
				dst.push_back(i0); dst.push_back(i2); dst.push_back(i3);
			} else {
				dst.push_back(i0); dst.push_back(i3); dst.push_back(i2);
				dst.push_back(i0); dst.push_back(i2); dst.push_back(i1);
			}
		}

		void AddUpQuad(float r0, float r1, float f0, float f1, float y, uint32_t matIdx) {
			if (r1 <= r0 || f1 <= f0) return;
			AddQuad(
				{ r0, y, f0 },
				{ r0, y, f1 },
				{ r1, y, f1 },
				{ r1, y, f0 },
				{ 0.0f, 1.0f, 0.0f },
				matIdx);
		}

		void AddBox(float cx, float cf, float cy, float sizeR, float sizeF, float sizeU, uint32_t matIdx) {
			const float hr = sizeR * 0.5f;
			const float hf = sizeF * 0.5f;
			const float hu = sizeU * 0.5f;

			const Vector3 b00 = { cx - hr, cy - hu, cf - hf };
			const Vector3 b01 = { cx - hr, cy - hu, cf + hf };
			const Vector3 b11 = { cx + hr, cy - hu, cf + hf };
			const Vector3 b10 = { cx + hr, cy - hu, cf - hf };

			const Vector3 t00 = { cx - hr, cy + hu, cf - hf };
			const Vector3 t01 = { cx - hr, cy + hu, cf + hf };
			const Vector3 t11 = { cx + hr, cy + hu, cf + hf };
			const Vector3 t10 = { cx + hr, cy + hu, cf - hf };

			AddQuad(t00, t01, t11, t10, {  0.0f,  1.0f,  0.0f }, matIdx); // Top
			AddQuad(b00, b10, b11, b01, {  0.0f, -1.0f,  0.0f }, matIdx); // Bottom
			AddQuad(b00, t00, t10, b10, {  0.0f,  0.0f, -1.0f }, matIdx); // Back (-F)
			AddQuad(b11, t11, t01, b01, {  0.0f,  0.0f,  1.0f }, matIdx); // Front (+F)
			AddQuad(b10, t10, t11, b11, {  1.0f,  0.0f,  0.0f }, matIdx); // Right (+R)
			AddQuad(b01, t01, t00, b00, { -1.0f,  0.0f,  0.0f }, matIdx); // Left (-R)
		}

		void AddArchBunker(float cx, float cf, float baseY, float widthR, float lengthF, float heightU,
			uint32_t matWall, uint32_t matRoof, int segments = 6) {
			const float hr = widthR * 0.5f;
			const float hf = lengthF * 0.5f;
			for (int i = 0; i < segments; ++i) {
				const float t0 = kPi * (static_cast<float>(i) / static_cast<float>(segments));
				const float t1 = kPi * (static_cast<float>(i + 1) / static_cast<float>(segments));
				const float tm = 0.5f * (t0 + t1);
				const Vector3 p0 = { cx + std::cos(t0) * hr, baseY + std::sin(t0) * heightU, cf - hf };
				const Vector3 p1 = { cx + std::cos(t1) * hr, baseY + std::sin(t1) * heightU, cf - hf };
				const Vector3 p2 = { cx + std::cos(t1) * hr, baseY + std::sin(t1) * heightU, cf + hf };
				const Vector3 p3 = { cx + std::cos(t0) * hr, baseY + std::sin(t0) * heightU, cf + hf };
				const Vector3 norm = { std::cos(tm), std::sin(tm), 0.0f };
				AddQuad(p0, p1, p2, p3, norm, matRoof);
			}
			// 背面壁 + 正面両柱
			AddBox(cx, cf + hf - 0.8f, baseY + heightU * 0.42f, widthR * 0.92f, 1.6f, heightU * 0.84f, matWall);
			AddBox(cx - hr * 0.78f, cf - hf + 1.2f, baseY + heightU * 0.35f, widthR * 0.22f, 2.4f, heightU * 0.70f, matWall);
			AddBox(cx + hr * 0.78f, cf - hf + 1.2f, baseY + heightU * 0.35f, widthR * 0.22f, 2.4f, heightU * 0.70f, matWall);
		}

		void AddCylinder(float cx, float cf, float baseY, float radius, float height, uint32_t matIdx, int segments = 12) {
			const float step = (2.0f * kPi) / static_cast<float>(segments);
			for (int i = 0; i < segments; ++i) {
				const float a0 = static_cast<float>(i) * step;
				const float a1 = static_cast<float>(i + 1) * step;
				const float am = 0.5f * (a0 + a1);
				const Vector3 b0 = { cx + std::cos(a0) * radius, baseY, cf + std::sin(a0) * radius };
				const Vector3 b1 = { cx + std::cos(a1) * radius, baseY, cf + std::sin(a1) * radius };
				const Vector3 t1 = { cx + std::cos(a1) * radius, baseY + height, cf + std::sin(a1) * radius };
				const Vector3 t0 = { cx + std::cos(a0) * radius, baseY + height, cf + std::sin(a0) * radius };
				AddQuad(b0, t0, t1, b1, { std::cos(am), 0.0f, std::sin(am) }, matIdx);

				// 天面ファン
				const uint32_t ic = AddVertex({ cx, baseY + height, cf }, { 0.0f, 1.0f, 0.0f });
				const uint32_t it0 = AddVertex(t0, { 0.0f, 1.0f, 0.0f });
				const uint32_t it1 = AddVertex(t1, { 0.0f, 1.0f, 0.0f });
				const Vector3 e1 = { t0.x - cx, 0.0f, t0.z - cf };
				const Vector3 e2 = { t1.x - cx, 0.0f, t1.z - cf };
				const float crossY = e1.z * e2.x - e1.x * e2.z;
				auto& dst = indicesByMat[matIdx];
				if (crossY >= 0.0f) {
					dst.push_back(ic); dst.push_back(it0); dst.push_back(it1);
				} else {
					dst.push_back(ic); dst.push_back(it1); dst.push_back(it0);
				}
			}
		}

		Model::ModelData Finalize(const std::string& rootName) {
			data.rootNode.name = rootName;
			data.rootNode.localMatrix = Identity4x4();
			data.indices.clear();
			data.rootNode.meshes.clear();

			for (uint32_t matIdx = 0; matIdx < kMatCount; ++matIdx) {
				const auto& src = indicesByMat[matIdx];
				if (src.empty()) continue;
				Model::MeshInfo mi{};
				mi.indexOffset = static_cast<uint32_t>(data.indices.size());
				mi.indexCount = static_cast<uint32_t>(src.size());
				mi.materialIndex = matIdx;
				data.indices.insert(data.indices.end(), src.begin(), src.end());
				data.rootNode.meshes.push_back(mi);
			}
			return std::move(data);
		}
	};
}

void AirfieldManager::Initialize(Object3dCommon* object3dCommon, Camera* camera) {
	object3dCommon_ = object3dCommon;
	camera_ = camera;
	TextureManager::GetInstance()->LoadTexture("assets/textures/white1x1.png");
}

void AirfieldManager::Clear() {
	if (!entries_.empty()) {
		if (DirectXCommon* dx = DirectXCommon::GetInstance()) {
			dx->WaitForGPU();
		}
	}
	entries_.clear();
	definitions_.clear();
}

void AirfieldManager::BuildAirfields(const std::vector<AirfieldDefinition>& defs) {
	if (!object3dCommon_) {
		return;
	}
	if (defs == definitions_ && entries_.size() == defs.size()) {
		return;
	}

	if (!entries_.empty()) {
		if (DirectXCommon* dx = DirectXCommon::GetInstance()) {
			dx->WaitForGPU();
		}
	}

	entries_.clear();
	definitions_ = defs;

	ModelManager* mm = ModelManager::GetInstance();
	ModelCommon* modelCommon = mm ? mm->GetModelCommon() : nullptr;
	if (!modelCommon) {
		return;
	}
	TextureManager::GetInstance()->LoadTexture("assets/textures/white1x1.png");

	entries_.reserve(defs.size());
	for (const auto& def : defs) {
		RuntimeAirfield entry;
		entry.def = def;
		Model::ModelData modelData = GenerateAirfieldModelData(def);
		entry.model = std::make_unique<Model>();
		entry.model->InitializeFromModelData(modelCommon, std::move(modelData));

		entry.object3d = std::make_unique<Object3d>();
		entry.object3d->Initialize(object3dCommon_);
		entry.object3d->SetCamera(camera_);
		entry.object3d->SetModel(entry.model.get());
		entry.object3d->SetScale({ 1.0f, 1.0f, 1.0f });
		entry.object3d->SetRotate({ 0.0f, def.yawDeg * AirfieldSpecDefaults::kDegToRad, 0.0f });
		entry.object3d->SetTranslate(def.position);
		entry.object3d->Update();

		entries_.push_back(std::move(entry));
	}
}

void AirfieldManager::Update(Camera* camera) {
	camera_ = camera;
	for (auto& entry : entries_) {
		if (entry.object3d) {
			entry.object3d->SetCamera(camera_);
			entry.object3d->Update();
		}
	}
}

void AirfieldManager::Draw() {
	for (auto& entry : entries_) {
		if (entry.object3d) {
			entry.object3d->Draw();
		}
	}
}

bool AirfieldManager::QuerySurfaceSample(float worldX, float worldZ, GroundSurfaceSample& outSample) const {
	bool hit = false;
	GroundSurfaceSample best{};
	for (const auto& entry : entries_) {
		GroundSurfaceSample s{};
		if (entry.def.QuerySurfaceSample(worldX, worldZ, s)) {
			if (!hit || s.heightY > best.heightY) {
				best = s;
				hit = true;
			}
		}
	}
	if (hit) {
		outSample = best;
	}
	return hit;
}

bool AirfieldManager::QueryDeckHeightAt(float worldX, float worldZ, float& outDeckY) const {
	GroundSurfaceSample sample{};
	if (QuerySurfaceSample(worldX, worldZ, sample) &&
		(sample.material == SurfaceMaterial::PavedRunway || sample.material == SurfaceMaterial::Apron)) {
		outDeckY = sample.heightY;
		return true;
	}
	return false;
}

Model::ModelData AirfieldManager::GenerateAirfieldModelData(const AirfieldDefinition& def) {
	const bool isReg = (def.style == AirfieldStyle::Regional);
	const float rLen = (std::max)(def.runwayLength, AirfieldSpecDefaults::kMinRunwayLength);
	const float rWid = (std::max)(def.runwayWidth, AirfieldSpecDefaults::kMinRunwayWidth);
	const float halfLen = rLen * 0.5f;
	const float halfWid = rWid * 0.5f;
	const AirfieldPadBounds bounds = def.ComputePadBounds();

	MeshBuilder mb(isReg);

	// 1. 基礎パッド土台ボックス（斜面境界での浮き防止）
	mb.AddBox(
		(bounds.minRight + bounds.maxRight) * 0.5f,
		(bounds.minFwd + bounds.maxFwd) * 0.5f,
		(kFoundationTopY + kFoundationBottomY) * 0.5f,
		(bounds.maxRight - bounds.minRight) * 0.96f,
		(bounds.maxFwd - bounds.minFwd) * 0.96f,
		kFoundationTopY - kFoundationBottomY,
		kMatPavement);

	// 2. 主滑走路デッキ (+0.22m)
	mb.AddUpQuad(-halfWid, halfWid, -halfLen, halfLen, kDeckY, kMatPavement);

	// 3. 滑走路マーキング (+0.26m)
	for (float endSign : { -1.0f, 1.0f }) {
		const float fEdge = endSign * (halfLen - 18.0f);
		const float f0 = (std::min)(fEdge - 14.0f, fEdge + 14.0f);
		const float f1 = (std::max)(fEdge - 14.0f, fEdge + 14.0f);
		const int barCount = isReg ? 4 : 6;
		const float barW = (std::max)(1.0f, (rWid * 0.34f) / static_cast<float>(barCount * 2 - 1));
		for (int b = 0; b < barCount; ++b) {
			const float off = 3.2f + static_cast<float>(b) * barW * 2.0f;
			mb.AddUpQuad(-off - barW, -off, f0, f1, kMarkingY, kMatMarkingWhite);
			mb.AddUpQuad(off, off + barW, f0, f1, kMarkingY, kMatMarkingWhite);
		}

		const float aimF = endSign * (rLen >= 1000.0f ? (halfLen - 140.0f) : (halfLen * 0.68f));
		mb.AddUpQuad(-halfWid * 0.55f, -halfWid * 0.25f, aimF - 18.0f, aimF + 18.0f, kMarkingY, kMatMarkingWhite);
		mb.AddUpQuad(halfWid * 0.25f, halfWid * 0.55f, aimF - 18.0f, aimF + 18.0f, kMarkingY, kMatMarkingWhite);

		const float tdF = endSign * (rLen >= 1000.0f ? (halfLen - 190.0f) : (halfLen * 0.60f));
		mb.AddUpQuad(-halfWid * 0.22f, halfWid * 0.22f, tdF - 45.0f, tdF + 45.0f, kDeckY + 0.015f, kMatRubber);

		if (!isReg) {
			const float overF = endSign * (halfLen + 36.0f);
			mb.AddUpQuad(-halfWid, halfWid, overF - 28.0f, overF + 28.0f, kDeckY - 0.01f, kMatRubber);
			mb.AddUpQuad(-halfWid * 0.75f, halfWid * 0.75f, overF - 2.0f, overF + 2.0f, kMarkingY, kMatMarkingYellow);
		}
	}

	// サイドライン & センターライン破線
	mb.AddUpQuad(-halfWid + 0.8f, -halfWid + 1.8f, -halfLen + 8.0f, halfLen - 8.0f, kMarkingY, kMatMarkingWhite);
	mb.AddUpQuad(halfWid - 1.8f, halfWid - 0.8f, -halfLen + 8.0f, halfLen - 8.0f, kMarkingY, kMatMarkingWhite);
	for (float curF = -halfLen + 55.0f; curF + 26.0f < halfLen - 55.0f; curF += 60.0f) {
		mb.AddUpQuad(-0.75f, 0.75f, curF, curF + 26.0f, kMarkingY, kMatMarkingWhite);
	}

	// 4. 誘導路・エプロン
	if (def.includeTaxiway) {
		if (!isReg) {
			const float taxiR = halfWid + 81.0f;
			const float taxiHalfW = 12.0f;
			mb.AddUpQuad(taxiR - taxiHalfW, taxiR + taxiHalfW, -halfLen + 20.0f, halfLen - 20.0f, kDeckY, kMatPavement);
			mb.AddUpQuad(taxiR - 0.45f, taxiR + 0.45f, -halfLen + 26.0f, halfLen - 26.0f, kMarkingY, kMatMarkingYellow);
			const float conns[4] = { -halfLen + 45.0f, -halfLen * 0.30f, halfLen * 0.30f, halfLen - 45.0f };
			for (float cf : conns) {
				mb.AddUpQuad(halfWid, taxiR, cf - 11.0f, cf + 11.0f, kDeckY, kMatPavement);
				mb.AddUpQuad(halfWid + 4.0f, taxiR, cf - 0.4f, cf + 0.4f, kMarkingY, kMatMarkingYellow);
			}
			mb.AddUpQuad(taxiR + taxiHalfW, halfWid + 165.0f, -halfLen * 0.55f, halfLen * 0.55f, kDeckY, kMatPavement);
		} else {
			const float apronR0 = halfWid + 34.0f;
			const float apronR1 = halfWid + 78.0f;
			const float apronLen = (std::min)(220.0f, rLen * 0.38f);
			mb.AddUpQuad(apronR0, apronR1, -apronLen * 0.5f, apronLen * 0.5f, kDeckY, kMatPavement);
			for (float cf : { -apronLen * 0.36f, apronLen * 0.36f }) {
				mb.AddUpQuad(halfWid, apronR0, cf - 8.5f, cf + 8.5f, kDeckY, kMatPavement);
				mb.AddUpQuad(halfWid + 3.0f, apronR0 + 8.0f, cf - 0.35f, cf + 0.35f, kMarkingY, kMatMarkingYellow);
			}
			for (float endSign : { -1.0f, 1.0f }) {
				const float pf = endSign * (halfLen - 22.0f);
				mb.AddUpQuad(halfWid, halfWid + 18.0f, pf - 18.0f, pf + 18.0f, kDeckY, kMatPavement);
			}
		}
	}

	// 5. 建築物
	if (def.includeFacilities) {
		if (!isReg) {
			const float facR = halfWid + 182.0f;
			const float shelterOffsets[4] = { -halfLen * 0.44f, -halfLen * 0.28f, halfLen * 0.28f, halfLen * 0.44f };
			for (float sf : shelterOffsets) {
				mb.AddArchBunker(facR, sf, kDeckY, 26.0f, 34.0f, 10.5f, kMatWall, kMatRoof, 6);
			}
			// 軍事管制塔
			mb.AddBox(facR - 8.0f, 0.0f, kDeckY + 12.0f, 11.0f, 11.0f, 24.0f, kMatWall);
			mb.AddBox(facR - 8.0f, 0.0f, kDeckY + 25.5f, 16.0f, 16.0f, 4.2f, kMatGlass);
			mb.AddBox(facR - 8.0f, 0.0f, kDeckY + 28.4f, 17.5f, 17.5f, 1.6f, kMatRoof);
			mb.AddBox(facR - 8.0f, 0.0f, kDeckY + 32.0f, 1.4f, 1.4f, 5.6f, kMatLightAccent);

			// 大型ハンガー & 燃料タンク
			mb.AddBox(facR + 6.0f, -halfLen * 0.11f, kDeckY + 7.5f, 36.0f, 48.0f, 15.0f, kMatWall);
			mb.AddBox(facR + 6.0f, -halfLen * 0.11f, kDeckY + 15.6f, 38.0f, 50.0f, 1.4f, kMatRoof);
			for (float tf : { halfLen * 0.08f, halfLen * 0.14f }) {
				mb.AddCylinder(facR + 4.0f, tf, kDeckY, 9.0f, 12.0f, kMatWall, 12);
				mb.AddCylinder(facR + 4.0f, tf, kDeckY + 12.0f, 9.2f, 0.8f, kMatRoof, 12);
			}
		} else {
			const float termR = halfWid + 92.0f;
			mb.AddBox(termR, 0.0f, kDeckY + 4.2f, 22.0f, 54.0f, 8.4f, kMatWall);
			mb.AddBox(termR - 9.5f, 0.0f, kDeckY + 4.8f, 4.0f, 48.0f, 4.2f, kMatGlass);
			mb.AddBox(termR - 3.0f, 0.0f, kDeckY + 9.0f, 29.0f, 58.0f, 1.2f, kMatRoof);
			mb.AddBox(termR, 0.0f, kDeckY + 11.8f, 8.0f, 8.0f, 4.4f, kMatWall);
			mb.AddBox(termR, 0.0f, kDeckY + 15.2f, 9.6f, 9.6f, 2.8f, kMatGlass);
			mb.AddBox(termR, 0.0f, kDeckY + 17.1f, 10.6f, 10.6f, 1.0f, kMatRoof);

			for (float hfOff : { -58.0f, 58.0f }) {
				mb.AddBox(termR + 2.0f, hfOff, kDeckY + 4.5f, 22.0f, 28.0f, 9.0f, kMatWall);
				mb.AddBox(termR + 2.0f, hfOff, kDeckY + 9.8f, 24.0f, 30.0f, 1.6f, kMatRoof);
			}

			// 吹き流しポール
			const float wsR = -halfWid - 14.0f;
			const float wsF = -halfLen * 0.55f;
			mb.AddCylinder(wsR, wsF, kDeckY, 0.35f, 9.5f, kMatMarkingWhite, 6);
			mb.AddBox(wsR - 1.6f, wsF, kDeckY + 9.2f, 3.2f, 0.9f, 0.9f, kMatLightAccent);
		}
	}

	// 6. 誘導灯・進入灯 (エミッシブ)
	if (def.includeLighting) {
		const float edgeStep = isReg ? 85.0f : 100.0f;
		for (float fCur = -halfLen + 20.0f; fCur <= halfLen - 20.0f; fCur += edgeStep) {
			mb.AddBox(-halfWid - 1.5f, fCur, kDeckY + 0.55f, 1.1f, 1.1f, 1.1f, kMatLightWhite);
			mb.AddBox(halfWid + 1.5f, fCur, kDeckY + 0.55f, 1.1f, 1.1f, 1.1f, kMatLightWhite);
		}

		for (float endSign : { -1.0f, 1.0f }) {
			const float tf = endSign * (halfLen + 1.2f);
			const float rPositions[5] = { -halfWid * 0.7f, -halfWid * 0.35f, 0.0f, halfWid * 0.35f, halfWid * 0.7f };
			for (float rp : rPositions) {
				mb.AddBox(rp, tf, kDeckY + 0.55f, 1.4f, 1.4f, 1.1f, kMatLightAccent);
			}

			const int alsCount = isReg ? 3 : 6;
			for (int barI = 1; barI <= alsCount; ++barI) {
				const float af = endSign * (halfLen + static_cast<float>(barI) * 35.0f);
				const float barSpan = halfWid * (barI == 3 ? 0.65f : 0.32f);
				mb.AddBox(0.0f, af, kDeckY + 0.75f, barSpan * 2.0f, 1.2f, 1.2f, kMatLightWhite);
			}

			const float papiF = endSign * (rLen >= 1000.0f ? (halfLen - 140.0f) : (halfLen * 0.32f));
			for (int pI = 0; pI < 4; ++pI) {
				const float pr = -halfWid - 7.0f - static_cast<float>(pI) * 3.0f;
				const uint32_t pMat = (pI < 2) ? kMatLightWhite : kMatLightAccent;
				mb.AddBox(pr, papiF, kDeckY + 0.70f, 1.4f, 1.8f, 1.2f, pMat);
			}
		}
	}

	return mb.Finalize(def.name);
}
