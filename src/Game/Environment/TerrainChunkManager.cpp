#include "TerrainChunkManager.h"
#include "TerrainLodGenerator.h"
#include "../../engine/Graphics/Model/Object3dCommon.h"
#include "../../engine/Graphics/Model/ModelManager.h"
#include "../../engine/Graphics/Camera/CameraManager.h"
#include "../../engine/Graphics/System/DirectXCommon.h"
#include "../../engine/Graphics/System/BlendMode.h"
#include "../../engine/io/json.hpp"
#include "../System/BenchmarkConfig.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <dxcapi.h>
#include <filesystem>
#include <fstream>
#include <limits>

#ifdef USE_IMGUI
#include "../../../external/imgui/imgui.h"
#endif
using namespace dawnEngine;

using json = nlohmann::json;

namespace {
	struct FrustumPlane {
		float a = 0.0f;
		float b = 0.0f;
		float c = 0.0f;
		float d = 0.0f;

		void Normalize() {
			const float len = std::sqrt(a * a + b * b + c * c);
			if (len > 1e-6f) {
				const float inv = 1.0f / len;
				a *= inv;
				b *= inv;
				c *= inv;
				d *= inv;
			}
		}
	};

	void ExtractFrustumPlanes(const Matrix4x4& vp, std::array<FrustumPlane, 6>& outPlanes) {
		// 行ベクトル v * VP (DirectX clip space: -w <= x <= w, -w <= y <= w, 0 <= z <= w)
		// Left
		outPlanes[0] = { vp.m[0][3] + vp.m[0][0], vp.m[1][3] + vp.m[1][0], vp.m[2][3] + vp.m[2][0], vp.m[3][3] + vp.m[3][0] };
		// Right
		outPlanes[1] = { vp.m[0][3] - vp.m[0][0], vp.m[1][3] - vp.m[1][0], vp.m[2][3] - vp.m[2][0], vp.m[3][3] - vp.m[3][0] };
		// Bottom
		outPlanes[2] = { vp.m[0][3] + vp.m[0][1], vp.m[1][3] + vp.m[1][1], vp.m[2][3] + vp.m[2][1], vp.m[3][3] + vp.m[3][1] };
		// Top
		outPlanes[3] = { vp.m[0][3] - vp.m[0][1], vp.m[1][3] - vp.m[1][1], vp.m[2][3] - vp.m[2][1], vp.m[3][3] - vp.m[3][1] };
		// Near
		outPlanes[4] = { vp.m[0][2], vp.m[1][2], vp.m[2][2], vp.m[3][2] };
		// Far
		outPlanes[5] = { vp.m[0][3] - vp.m[0][2], vp.m[1][3] - vp.m[1][2], vp.m[2][3] - vp.m[2][2], vp.m[3][3] - vp.m[3][2] };

		for (auto& plane : outPlanes) {
			plane.Normalize();
		}
	}

	bool IsAabbInFrustum(
		const std::array<FrustumPlane, 6>& planes,
		float minX, float minY, float minZ,
		float maxX, float maxY, float maxZ) {
		for (const auto& p : planes) {
			const float px = (p.a >= 0.0f) ? maxX : minX;
			const float py = (p.b >= 0.0f) ? maxY : minY;
			const float pz = (p.c >= 0.0f) ? maxZ : minZ;
			if (p.a * px + p.b * py + p.c * pz + p.d < 0.0f) {
				return false;
			}
		}
		return true;
	}

	std::string MakeLodModelKey(const std::string& baseKey, uint32_t lodLevel) {
		if (lodLevel == 0) {
			return baseKey;
		}
		return baseKey + "_LOD" + std::to_string(lodLevel);
	}

	Vector4 GetDebugColorForLod(uint32_t lodLevel) {
		switch (lodLevel) {
		case 1:  return { 0.25f, 1.0f, 0.35f, 1.0f }; // 緑
		case 2:  return { 1.0f, 0.9f, 0.2f, 1.0f };   // 黄
		case 3:  return { 1.0f, 0.25f, 0.2f, 1.0f };  // 赤
		default: return { 1.0f, 1.0f, 1.0f, 1.0f };
		}
	}
}

TerrainChunkManager* TerrainChunkManager::GetInstance() {
	static TerrainChunkManager instance;
	return &instance;
}

void TerrainChunkManager::CreateTerrainPipeline() {
	if (terrainPipelineState_ || !object3dCommon_) return;

	DirectXCommon* dxCommon = object3dCommon_->GetDirectXCommon();
	if (!dxCommon) return;

	D3D12_INPUT_ELEMENT_DESC inputElementDescs[5] = {};
	inputElementDescs[0] = { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[1] = { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[2] = { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[3] = { "WEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[4] = { "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_SINT, 0, 64, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };

	D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
	psoDesc.pRootSignature = object3dCommon_->GetRootSignature();
	psoDesc.InputLayout = { inputElementDescs, _countof(inputElementDescs) };

	Microsoft::WRL::ComPtr<IDxcBlob> vsBlob = dxCommon->CompileShader(L"./assets/shaders/Object3D.VS.hlsl", L"vs_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psBlob = dxCommon->CompileShader(L"./assets/shaders/Terrain.PS.hlsl", L"ps_6_0");
	if (!vsBlob || !psBlob) return;

	psoDesc.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
	psoDesc.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };

	D3D12_RASTERIZER_DESC rasterizerDesc{};
	rasterizerDesc.CullMode = D3D12_CULL_MODE_BACK;
	rasterizerDesc.FillMode = D3D12_FILL_MODE_SOLID;
	psoDesc.RasterizerState = rasterizerDesc;

	D3D12_DEPTH_STENCIL_DESC depthStencilDesc{};
	depthStencilDesc.DepthEnable = true;
	depthStencilDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
	depthStencilDesc.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
	psoDesc.DepthStencilState = depthStencilDesc;
	psoDesc.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

	psoDesc.NumRenderTargets = 1;
	psoDesc.RTVFormats[0] = dxCommon->GetSceneRTVFormat();
	psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	psoDesc.SampleDesc.Count = 1;
	psoDesc.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;
	psoDesc.BlendState = GetBlendDesc(BlendMode::kNormal);

	HRESULT hr = dxCommon->GetDevice()->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&terrainPipelineState_));
	if (FAILED(hr)) {
		terrainPipelineState_.Reset();
	}
}

void TerrainChunkManager::CreateWaterPipeline() {
	if (waterPipelineState_ || !object3dCommon_) return;

	DirectXCommon* dxCommon = object3dCommon_->GetDirectXCommon();
	if (!dxCommon) return;

	D3D12_INPUT_ELEMENT_DESC inputElementDescs[5] = {};
	inputElementDescs[0] = { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[1] = { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[2] = { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[3] = { "WEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[4] = { "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_SINT, 0, 64, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };

	D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
	psoDesc.pRootSignature = object3dCommon_->GetRootSignature();
	psoDesc.InputLayout = { inputElementDescs, _countof(inputElementDescs) };

	Microsoft::WRL::ComPtr<IDxcBlob> vsBlob = dxCommon->CompileShader(L"./assets/shaders/Water.VS.hlsl", L"vs_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psBlob = dxCommon->CompileShader(L"./assets/shaders/Water.PS.hlsl", L"ps_6_0");
	if (!vsBlob || !psBlob) {
		Benchmark::Log("[TerrainChunkManager] Error: Failed to compile Water.VS.hlsl or Water.PS.hlsl");
		return;
	}

	psoDesc.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
	psoDesc.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };

	D3D12_RASTERIZER_DESC rasterizerDesc{};
	rasterizerDesc.CullMode = D3D12_CULL_MODE_NONE;
	rasterizerDesc.FillMode = D3D12_FILL_MODE_SOLID;
	psoDesc.RasterizerState = rasterizerDesc;

	D3D12_DEPTH_STENCIL_DESC depthStencilDesc{};
	depthStencilDesc.DepthEnable = true;
	depthStencilDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
	depthStencilDesc.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
	psoDesc.DepthStencilState = depthStencilDesc;
	psoDesc.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

	psoDesc.NumRenderTargets = 1;
	psoDesc.RTVFormats[0] = dxCommon->GetSceneRTVFormat();
	psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	psoDesc.SampleDesc.Count = 1;
	psoDesc.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;
	psoDesc.BlendState = GetBlendDesc(BlendMode::kNormal);

	HRESULT hr = dxCommon->GetDevice()->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&waterPipelineState_));
	if (FAILED(hr)) {
		char errBuf[128];
		sprintf_s(errBuf, "[TerrainChunkManager] Error: Failed to create water PSO (hr=0x%08X)", static_cast<unsigned int>(hr));
		Benchmark::Log(errBuf);
		waterPipelineState_.Reset();
	}
}

void TerrainChunkManager::CreateContourPipeline() {
	if (contourPipelineState_ || !object3dCommon_) return;

	DirectXCommon* dxCommon = object3dCommon_->GetDirectXCommon();
	if (!dxCommon) return;

	D3D12_INPUT_ELEMENT_DESC inputElementDescs[5] = {};
	inputElementDescs[0] = { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[1] = { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[2] = { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[3] = { "WEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
	inputElementDescs[4] = { "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_SINT, 0, 64, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };

	D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
	psoDesc.pRootSignature = object3dCommon_->GetRootSignature();
	psoDesc.InputLayout = { inputElementDescs, _countof(inputElementDescs) };

	Microsoft::WRL::ComPtr<IDxcBlob> vsBlob = dxCommon->CompileShader(L"./assets/shaders/Object3D.VS.hlsl", L"vs_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psBlob = dxCommon->CompileShader(L"./assets/shaders/ContourMap.PS.hlsl", L"ps_6_0");
	if (!vsBlob || !psBlob) return;

	psoDesc.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
	psoDesc.PS = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };

	D3D12_RASTERIZER_DESC rasterizerDesc{};
	rasterizerDesc.CullMode = D3D12_CULL_MODE_BACK;
	rasterizerDesc.FillMode = D3D12_FILL_MODE_SOLID;
	psoDesc.RasterizerState = rasterizerDesc;

	D3D12_DEPTH_STENCIL_DESC depthStencilDesc{};
	depthStencilDesc.DepthEnable = true;
	depthStencilDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
	depthStencilDesc.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
	psoDesc.DepthStencilState = depthStencilDesc;
	psoDesc.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

	psoDesc.NumRenderTargets = 1;
	psoDesc.RTVFormats[0] = dxCommon->GetSceneRTVFormat();
	psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	psoDesc.SampleDesc.Count = 1;
	psoDesc.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;
	psoDesc.BlendState = GetBlendDesc(BlendMode::kNormal);

	HRESULT hr = dxCommon->GetDevice()->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&contourPipelineState_));
	if (FAILED(hr)) {
		contourPipelineState_.Reset();
	}
}

void TerrainChunkManager::Initialize(Object3dCommon* object3dCommon, Camera* camera, const std::string& terrainPath) {
	object3dCommon_ = object3dCommon;
	camera_ = camera;
	isLoaded_ = false;

	CreateTerrainPipeline();
	CreateWaterPipeline();
	CreateContourPipeline();

	if (terrainPath.ends_with(".obj")) {
		mode_ = TerrainMode::SingleMesh;
		singleMeshPath_ = terrainPath;
	} else if (terrainPath.ends_with(".terrain")) {
		mode_ = TerrainMode::Chunked;
		terrainPackagePath_ = terrainPath;
		const std::filesystem::path pkgFs(terrainPath);
		chunkJsonPath_ = (pkgFs.parent_path() / "chunks_info.json").generic_string();
	} else if (terrainPath.ends_with(".json")) {
		mode_ = TerrainMode::Chunked;
		chunkJsonPath_ = terrainPath;
		const std::filesystem::path jsonFs(terrainPath);
		terrainPackagePath_ = (jsonFs.parent_path() / "chunks.terrain").generic_string();
	}

	if (mode_ == TerrainMode::SingleMesh) {
		LoadSingleMesh(singleMeshPath_);
	} else {
#if !BENCHMARK_LEGACY_ASSIMP_TERRAIN
		std::error_code ec;
		if (!terrainPackagePath_.empty() && std::filesystem::exists(terrainPackagePath_, ec)) {
			if (LoadFromPackage(terrainPackagePath_)) {
				return;
			}
		}
#endif
		LoadChunked(chunkJsonPath_);
	}
}

void TerrainChunkManager::SetTerrainMode(TerrainMode mode) {
	if (mode_ == mode && isLoaded_) return;
	mode_ = mode;
	Reload();
}

void TerrainChunkManager::Reload() {
	if (!object3dCommon_ || !camera_) return;
	Finalize();
	if (mode_ == TerrainMode::SingleMesh) {
		LoadSingleMesh(singleMeshPath_);
	} else {
#if !BENCHMARK_LEGACY_ASSIMP_TERRAIN
		std::error_code ec;
		if (!terrainPackagePath_.empty() && std::filesystem::exists(terrainPackagePath_, ec)) {
			if (LoadFromPackage(terrainPackagePath_)) {
				return;
			}
		}
#endif
		LoadChunked(chunkJsonPath_);
	}
}

void TerrainChunkManager::LoadSingleMesh(const std::string& objPath) {
	chunks_.clear();
	singleMeshObject_.reset();
	isLoaded_ = false;
	maxLodCount_ = 1;
	packageHeader_ = TerrainPackageHeader{};

	if (!std::filesystem::exists(objPath)) {
		char errBuf[256];
		sprintf_s(errBuf, "[TerrainChunkManager] Error: 1-Mesh file not found: %s", objPath.c_str());
		Benchmark::Log(errBuf);
		return;
	}

	char startBuf[256];
	sprintf_s(startBuf, "[TerrainChunkManager] === Loading 1-Mesh Monolithic Terrain: %s ===", objPath.c_str());
	Benchmark::Log(startBuf);

	auto startTime = std::chrono::high_resolution_clock::now();

	ModelManager::GetInstance()->LoadModel(objPath);

	Model* model = ModelManager::GetInstance()->FindModel(objPath);
	if (model) {
		singleMeshObject_ = std::make_unique<Object3d>();
		singleMeshObject_->Initialize(object3dCommon_);
		singleMeshObject_->SetCamera(camera_);
		singleMeshObject_->SetModel(objPath);
		if (terrainPipelineState_) {
			singleMeshObject_->SetCustomPipelineState(terrainPipelineState_.Get());
		}
		singleMeshObject_->SetScale({ 1.0f, 1.0f, 1.0f });
		singleMeshObject_->SetRotate({ 0.0f, 0.0f, 0.0f });
		singleMeshObject_->SetTranslate({ 0.0f, 0.0f, 0.0f });
		singleMeshObject_->Update();

		const uint32_t triCount = static_cast<uint32_t>(model->GetModelDataRef().indices.size() / 3);
		fullDetailTriangleCount_ = triCount;
		renderedTriangleCount_ = triCount;
	}

	auto endTime = std::chrono::high_resolution_clock::now();
	lastLoadTimeMs_ = std::chrono::duration<double, std::milli>(endTime - startTime).count();

	char logBuf[256];
	sprintf_s(logBuf, "[TerrainChunkManager] 1-Mesh Monolithic Terrain loaded: %.2f ms (Main-Thread Hitch Spike: %.2f ms)",
		lastLoadTimeMs_, lastLoadTimeMs_);
	Benchmark::Log(logBuf);

	isLoaded_ = (singleMeshObject_ != nullptr);
}

bool TerrainChunkManager::BuildRuntimeFromPackageData(
	const TerrainPackageData& pkgData,
	const std::string& baseDir,
	bool forceOverwriteModels) {
	chunks_.clear();
	chunks_.reserve(pkgData.chunks.size());
	singleMeshObject_.reset();
	appliedDebugLodColors_ = false;
	lodChunkCounts_.fill(0);
	renderedChunkCount_ = 0;
	frustumCulledChunkCount_ = 0;
	renderedTriangleCount_ = 0;
	fullDetailTriangleCount_ = 0;

	ModelCommon* modelCommon = ModelManager::GetInstance()->GetModelCommon();
	packageHeader_ = pkgData.header;
	uint32_t observedMaxLod = 1;

	for (const auto& srcChunk : pkgData.chunks) {
		TerrainChunk chunk;
		chunk.gridX = srcChunk.header.gridX;
		chunk.gridY = srcChunk.header.gridY;
		chunk.worldCx = srcChunk.header.worldCx;
		chunk.worldCy = srcChunk.header.worldCy;
		chunk.minX = srcChunk.header.minX;
		chunk.maxX = srcChunk.header.maxX;
		chunk.minZ = srcChunk.header.minZ;
		chunk.maxZ = srcChunk.header.maxZ;
		chunk.center = { srcChunk.header.centerX, srcChunk.header.centerY, srcChunk.header.centerZ };
		chunk.fileName = srcChunk.fileName;
		chunk.fullPath = srcChunk.fullPath;

		chunk.lodMeshes.reserve(srcChunk.lods.size());
		for (const auto& srcLod : srcChunk.lods) {
			const std::string modelKey = MakeLodModelKey(chunk.fullPath, srcLod.header.lodLevel);
			Model* modelPtr = ModelManager::GetInstance()->FindModel(modelKey);
			if ((!modelPtr || forceOverwriteModels) && modelCommon && !srcLod.modelData.vertices.empty()) {
				auto model = std::make_unique<Model>();
				model->InitializeFromModelData(modelCommon, srcLod.modelData);
				ModelManager::GetInstance()->RegisterModel(modelKey, std::move(model));
				modelPtr = ModelManager::GetInstance()->FindModel(modelKey);
			}
			if (!modelPtr) {
				continue;
			}

			TerrainLodMesh lodMesh;
			lodMesh.lodLevel = srcLod.header.lodLevel;
			lodMesh.switchDistance = srcLod.header.switchDistance;
			lodMesh.fullPath = modelKey;
			lodMesh.model = modelPtr;
			lodMesh.triangleCount = static_cast<uint32_t>(modelPtr->GetModelDataRef().indices.size() / 3);
			if (!modelPtr->GetModelDataRef().materials.empty()) {
				lodMesh.originalBaseColor = modelPtr->GetModelDataRef().materials[0].baseColor;
			}
			chunk.lodMeshes.push_back(std::move(lodMesh));
		}

		std::sort(chunk.lodMeshes.begin(), chunk.lodMeshes.end(), [](const TerrainLodMesh& a, const TerrainLodMesh& b) {
			return a.lodLevel < b.lodLevel;
		});

		if (!chunk.lodMeshes.empty()) {
			observedMaxLod = (std::max)(observedMaxLod, static_cast<uint32_t>(chunk.lodMeshes.size()));
			Model* lod0Model = chunk.lodMeshes[0].model;

			chunk.object3d = std::make_unique<Object3d>();
			chunk.object3d->Initialize(object3dCommon_);
			chunk.object3d->SetCamera(camera_);
			chunk.object3d->SetModel(lod0Model);
			if (terrainPipelineState_) {
				chunk.object3d->SetCustomPipelineState(terrainPipelineState_.Get());
			}
			chunk.object3d->SetScale({ 1.0f, 1.0f, 1.0f });
			chunk.object3d->SetRotate({ 0.0f, 0.0f, 0.0f });
			chunk.object3d->SetTranslate({ 0.0f, 0.0f, 0.0f });
			chunk.object3d->Update();
			chunk.currentLodIndex = 0;
			chunk.isLoaded = true;

			BuildChunkHeightGrid(chunk, lod0Model);
			fullDetailTriangleCount_ += chunk.lodMeshes[0].triangleCount;
		}

		chunks_.push_back(std::move(chunk));
	}

	maxLodCount_ = (std::max)(packageHeader_.maxLODCount, observedMaxLod);
	packageHeader_.maxLODCount = maxLodCount_;

	if (pkgData.water.hasWaterSection) {
		ApplyWaterData(pkgData.water, baseDir);
		terrainAirfields_.clear();
		if (!chunkJsonPath_.empty() && std::filesystem::exists(chunkJsonPath_)) {
			std::ifstream afFile(chunkJsonPath_);
			if (afFile.is_open()) {
				try {
					json j;
					afFile >> j;
					if (j.contains("airfields") && j["airfields"].is_array()) {
						terrainAirfields_ = j["airfields"].get<std::vector<AirfieldDefinition>>();
					}
				} catch (...) {
				}
			}
		}
	} else if (!chunkJsonPath_.empty() && std::filesystem::exists(chunkJsonPath_)) {
		LoadWaterFromJson(chunkJsonPath_);
	}

	if (debugLodColors_) {
		ApplyDebugLodColors(true);
	}

	isLoaded_ = !chunks_.empty();
	return isLoaded_;
}

bool TerrainChunkManager::LoadFromPackage(const std::string& packagePath) {
	if (!object3dCommon_ || !camera_) {
		return false;
	}

	terrainPackagePath_ = packagePath;
	const std::filesystem::path pkgFs(packagePath);
	const std::string siblingJson = (pkgFs.parent_path() / "chunks_info.json").generic_string();
	if (!siblingJson.empty()) {
		chunkJsonPath_ = siblingJson;
	}

	auto startTime = std::chrono::high_resolution_clock::now();

	// chunks_info.json が .terrain より新しい場合は再ロード＆再パッケージする
	std::error_code ec;
	if (!chunkJsonPath_.empty() && std::filesystem::exists(chunkJsonPath_, ec) && std::filesystem::exists(packagePath, ec)) {
		auto jsonTime = std::filesystem::last_write_time(chunkJsonPath_, ec);
		auto pkgTime = std::filesystem::last_write_time(packagePath, ec);
		if (!ec && jsonTime > pkgTime) {
			Benchmark::Log("[TerrainChunkManager] chunks_info.json is newer than chunks.terrain. Rebuilding package...");
			LoadChunked(chunkJsonPath_);
			return isLoaded_;
		}
	}

	if (LoadPackage(packagePath)) {
		auto endTime = std::chrono::high_resolution_clock::now();
		lastLoadTimeMs_ = std::chrono::duration<double, std::milli>(endTime - startTime).count();

		char logBuf[320];
		sprintf_s(logBuf,
			"[TerrainChunkManager] Loaded %zu chunks (maxLOD=%u, fullTris=%u) from %s (%.2f ms)",
			chunks_.size(),
			maxLodCount_,
			fullDetailTriangleCount_,
			pkgFs.filename().string().c_str(),
			lastLoadTimeMs_);
		Benchmark::Log(logBuf);
		return true;
	}

	// パッケージが存在しない・読めない場合は chunks_info.json へフォールバック
	if (!chunkJsonPath_.empty() && std::filesystem::exists(chunkJsonPath_)) {
		LoadChunked(chunkJsonPath_);
		return isLoaded_;
	}
	return false;
}

bool TerrainChunkManager::LoadPackage(const std::string& packagePath) {
	TerrainPackageData pkgData;
	if (!TerrainPackage::Load(packagePath, pkgData)) {
		return false;
	}

	const std::string baseDir = std::filesystem::path(packagePath).parent_path().generic_string();

	// 既存 .terrain が LOD0 のみだった場合は並列生成して .terrain を多段階LOD版へアップグレード
	bool needsUpgrade = false;
	if (pkgData.header.maxLODCount <= 1) {
		needsUpgrade = true;
	} else {
		for (const auto& chunk : pkgData.chunks) {
			if (chunk.lods.size() <= 1) {
				needsUpgrade = true;
				break;
			}
		}
	}

	if (needsUpgrade) {
		auto lodStart = std::chrono::high_resolution_clock::now();
		uint32_t upgradedChunks = 0;
		std::vector<TerrainLodLevelSpec> specs = TerrainLodGenerator::GetDefaultLodSpecs();
		for (size_t i = 0; i < specs.size() && i < kMaxSupportedLodLevels; ++i) {
			specs[i].switchDistance = lodSwitchDistances_[i];
		}

		const bool generated = TerrainLodGenerator::GenerateMissingLodsParallel(pkgData, specs, &upgradedChunks);
		if (!pkgData.water.hasWaterSection && !chunkJsonPath_.empty() && std::filesystem::exists(chunkJsonPath_)) {
			ParseWaterFromJson(chunkJsonPath_, pkgData.water);
		}
		if (generated) {
			const bool saved = TerrainPackage::Save(packagePath, pkgData);
			auto lodEnd = std::chrono::high_resolution_clock::now();
			const double lodMs = std::chrono::duration<double, std::milli>(lodEnd - lodStart).count();
			char lodBuf[320];
			sprintf_s(lodBuf,
				"[TerrainChunkManager] Auto-generated multi-LOD (maxLOD=%u) for %u chunks in %.2f ms (save=%s)",
				pkgData.header.maxLODCount,
				upgradedChunks,
				lodMs,
				saved ? "OK" : "FAILED");
			Benchmark::Log(lodBuf);
		}
	}

	return BuildRuntimeFromPackageData(pkgData, baseDir, /*forceOverwriteModels=*/false);
}

bool TerrainChunkManager::RebuildPackageWithLods() {
	if (mode_ != TerrainMode::Chunked || !object3dCommon_ || !camera_) {
		return false;
	}

	TerrainPackageData pkgData;
	std::string baseDir;

	if (!terrainPackagePath_.empty() && TerrainPackage::Load(terrainPackagePath_, pkgData)) {
		baseDir = std::filesystem::path(terrainPackagePath_).parent_path().generic_string();
		// LOD0 のみ残して指定距離で再生成
		for (auto& chunk : pkgData.chunks) {
			if (chunk.lods.size() > 1) {
				chunk.lods.resize(1);
			}
			chunk.header.lodCount = static_cast<uint32_t>(chunk.lods.size());
		}
		pkgData.header.maxLODCount = 1;
	} else {
		return false;
	}

	if (!pkgData.water.hasWaterSection && !chunkJsonPath_.empty() && std::filesystem::exists(chunkJsonPath_)) {
		ParseWaterFromJson(chunkJsonPath_, pkgData.water);
	}

	std::vector<TerrainLodLevelSpec> specs = TerrainLodGenerator::GetDefaultLodSpecs();
	for (size_t i = 0; i < specs.size() && i < kMaxSupportedLodLevels; ++i) {
		specs[i].switchDistance = lodSwitchDistances_[i];
	}

	auto startTime = std::chrono::high_resolution_clock::now();
	uint32_t generatedChunks = 0;
	TerrainLodGenerator::GenerateMissingLodsParallel(pkgData, specs, &generatedChunks);
	const bool saved = TerrainPackage::Save(terrainPackagePath_, pkgData);
	const bool built = BuildRuntimeFromPackageData(pkgData, baseDir, /*forceOverwriteModels=*/true);
	auto endTime = std::chrono::high_resolution_clock::now();
	lastLoadTimeMs_ = std::chrono::duration<double, std::milli>(endTime - startTime).count();

	char logBuf[320];
	sprintf_s(logBuf,
		"[TerrainChunkManager] Rebuilt .terrain package (%u chunks updated, maxLOD=%u, save=%s, %.2f ms)",
		generatedChunks,
		maxLodCount_,
		saved ? "OK" : "FAILED",
		lastLoadTimeMs_);
	Benchmark::Log(logBuf);
	return saved && built;
}

bool TerrainChunkManager::ParseWaterFromJson(const std::string& jsonPath, TerrainPackageWaterData& outWater) const {
	outWater = TerrainPackageWaterData{};
	if (!std::filesystem::exists(jsonPath)) {
		return false;
	}
	std::ifstream file(jsonPath);
	if (!file.is_open()) {
		return false;
	}

	json j;
	try {
		file >> j;
	} catch (...) {
		return false;
	}

	outWater.hasWaterSection = true;
	outWater.hasWaterLevel = j.contains("water_level") && !j["water_level"].is_null();
	outWater.waterLevel = outWater.hasWaterLevel ? j["water_level"].get<float>() : 0.0f;

	if (j.contains("ocean_mesh") && j["ocean_mesh"].is_string()) {
		outWater.oceanMeshFile = j["ocean_mesh"].get<std::string>();
	}
	if (j.contains("river_mesh") && j["river_mesh"].is_string()) {
		outWater.riverMeshFile = j["river_mesh"].get<std::string>();
	}

	if (j.contains("rivers") && j["rivers"].is_array()) {
		for (const auto& rItem : j["rivers"]) {
			TerrainWaterRiverSpline rs;
			rs.width = rItem.value("width", 120.0f);
			if (rItem.contains("points") && rItem["points"].is_array()) {
				for (const auto& pt : rItem["points"]) {
					if (pt.is_array() && pt.size() >= 3) {
						TerrainWaterRiverPoint rp;
						// Blender -> DirectX
						rp.x = -pt[0].get<float>();
						rp.z = -pt[1].get<float>();
						rp.y = pt[2].get<float>();
						rp.width = (pt.size() >= 4) ? pt[3].get<float>() : rs.width;
						rs.points.push_back(rp);
					}
				}
			}
			if (rs.points.size() >= 2) {
				outWater.rivers.push_back(std::move(rs));
			}
		}
	}

	return true;
}

void TerrainChunkManager::ApplyWaterData(const TerrainPackageWaterData& waterData, const std::string& baseDir) {
	hasWaterLevel_ = waterData.hasWaterLevel;
	waterLevel_ = waterData.waterLevel;
	rivers_.clear();
	rivers_.reserve(waterData.rivers.size());
	for (const auto& srcRiver : waterData.rivers) {
		RiverSpline rs;
		rs.width = srcRiver.width;
		rs.points.reserve(srcRiver.points.size());
		for (const auto& pt : srcRiver.points) {
			rs.points.push_back({ pt.x, pt.y, pt.z, pt.width });
		}
		rivers_.push_back(std::move(rs));
	}

	auto resolveRelative = [&](const std::string& rel) -> std::string {
		if (rel.empty()) {
			return "";
		}
		std::string joined = baseDir.empty() ? rel : (baseDir + "/" + rel);
		std::replace(joined.begin(), joined.end(), '\\', '/');
		return std::filesystem::exists(joined) ? joined : "";
	};

	const std::string oceanObjPath = resolveRelative(waterData.oceanMeshFile);
	const std::string riverObjPath = resolveRelative(waterData.riverMeshFile);

	std::vector<std::string> waterModels;
	if (!oceanObjPath.empty()) waterModels.push_back(oceanObjPath);
	if (!riverObjPath.empty()) waterModels.push_back(riverObjPath);
	if (!waterModels.empty()) {
		ModelManager::GetInstance()->LoadModelsParallel(waterModels, /*useFastObjLoader=*/true);
	}

	oceanObject_.reset();
	if (!oceanObjPath.empty() && ModelManager::GetInstance()->FindModel(oceanObjPath)) {
		oceanObject_ = std::make_unique<Object3d>();
		oceanObject_->Initialize(object3dCommon_);
		oceanObject_->SetCamera(camera_);
		oceanObject_->SetModel(oceanObjPath);
		oceanObject_->SetBlendMode(BlendMode::kNormal);
		if (waterPipelineState_) oceanObject_->SetCustomPipelineState(waterPipelineState_.Get());
		oceanObject_->SetMaterialEmissive(0, { 0.0f, 0.0f, 0.0f }, 0.0f);
		oceanObject_->Update();
	}

	riverObject_.reset();
	if (!riverObjPath.empty() && ModelManager::GetInstance()->FindModel(riverObjPath)) {
		riverObject_ = std::make_unique<Object3d>();
		riverObject_->Initialize(object3dCommon_);
		riverObject_->SetCamera(camera_);
		riverObject_->SetModel(riverObjPath);
		riverObject_->SetBlendMode(BlendMode::kNormal);
		if (waterPipelineState_) riverObject_->SetCustomPipelineState(waterPipelineState_.Get());
		riverObject_->SetMaterialEmissive(0, { 1.0f, 0.0f, 0.0f }, 0.0f);
		riverObject_->Update();
	}
}

void TerrainChunkManager::LoadWaterFromJson(const std::string& jsonPath) {
	TerrainPackageWaterData waterData;
	if (!ParseWaterFromJson(jsonPath, waterData)) {
		return;
	}
	const std::string baseDir = std::filesystem::path(jsonPath).parent_path().generic_string();
	ApplyWaterData(waterData, baseDir);

	terrainAirfields_.clear();
	std::ifstream file(jsonPath);
	if (file.is_open()) {
		try {
			json j;
			file >> j;
			if (j.contains("airfields") && j["airfields"].is_array()) {
				terrainAirfields_ = j["airfields"].get<std::vector<AirfieldDefinition>>();
			}
		} catch (...) {
		}
	}
}

void TerrainChunkManager::LoadChunked(const std::string& jsonPath) {
	chunks_.clear();
	singleMeshObject_.reset();
	isLoaded_ = false;

	const std::filesystem::path jPath(jsonPath);
	const std::filesystem::path packagePath = jPath.parent_path() / "chunks.terrain";
	terrainPackagePath_ = packagePath.generic_string();

	std::error_code ec;
	bool packageValid = false;
	if (std::filesystem::exists(packagePath, ec) && std::filesystem::exists(jPath, ec)) {
		auto pkgTime = std::filesystem::last_write_time(packagePath, ec);
		auto jsonTime = std::filesystem::last_write_time(jPath, ec);
		if (!ec && pkgTime >= jsonTime) {
			packageValid = true;
		}
	}

#if !BENCHMARK_LEGACY_ASSIMP_TERRAIN
	if (packageValid) {
		auto startTime = std::chrono::high_resolution_clock::now();
		if (LoadPackage(packagePath.string())) {
			auto endTime = std::chrono::high_resolution_clock::now();
			lastLoadTimeMs_ = std::chrono::duration<double, std::milli>(endTime - startTime).count();
			char logBuf[320];
			sprintf_s(logBuf,
				"[TerrainChunkManager] Successfully loaded %zu chunks (maxLOD=%u) from unified package %s (%.2f ms)",
				chunks_.size(),
				maxLodCount_,
				packagePath.filename().string().c_str(),
				lastLoadTimeMs_);
			Benchmark::Log(logBuf);
			return;
		}
	}
#endif

	if (!std::filesystem::exists(jsonPath)) {
		char errBuf[256];
		sprintf_s(errBuf, "[TerrainChunkManager] Error: File not found: %s", jsonPath.c_str());
		Benchmark::Log(errBuf);
		return;
	}

	auto startTime = std::chrono::high_resolution_clock::now();

	std::ifstream file(jsonPath);
	if (!file.is_open()) {
		Benchmark::Log("[TerrainChunkManager] Error: Failed to open chunks_info.json");
		return;
	}

	json j;
	try {
		file >> j;
	} catch (const std::exception& e) {
		char errBuf[256];
		sprintf_s(errBuf, "[TerrainChunkManager] JSON parse error: %s", e.what());
		Benchmark::Log(errBuf);
		return;
	}

	if (!j.contains("chunks") || !j["chunks"].is_array()) {
		Benchmark::Log("[TerrainChunkManager] JSON format error: 'chunks' array not found");
		return;
	}

	const std::string baseDir = std::filesystem::path(jsonPath).parent_path().generic_string();
	std::vector<std::string> modelPathsToLoad;

	struct ParsedJsonChunk {
		ChunkMetaHeader header{};
		std::string fileName;
		std::string fullPath;
		std::vector<std::pair<uint32_t, std::string>> lodFilePaths; // (lodLevel, path)
	};
	std::vector<ParsedJsonChunk> parsedChunks;
	parsedChunks.reserve(j["chunks"].size());

	TerrainPackageWaterData waterData;
	ParseWaterFromJson(jsonPath, waterData);
	if (!waterData.oceanMeshFile.empty()) {
		std::string oceanPath = baseDir.empty() ? waterData.oceanMeshFile : (baseDir + "/" + waterData.oceanMeshFile);
		std::replace(oceanPath.begin(), oceanPath.end(), '\\', '/');
		if (std::filesystem::exists(oceanPath)) {
			modelPathsToLoad.push_back(oceanPath);
		}
	}
	if (!waterData.riverMeshFile.empty()) {
		std::string riverPath = baseDir.empty() ? waterData.riverMeshFile : (baseDir + "/" + waterData.riverMeshFile);
		std::replace(riverPath.begin(), riverPath.end(), '\\', '/');
		if (std::filesystem::exists(riverPath)) {
			modelPathsToLoad.push_back(riverPath);
		}
	}

	for (const auto& item : j["chunks"]) {
		ParsedJsonChunk pc;
		pc.header.gridX = item.value("grid_x", 0);
		pc.header.gridY = item.value("grid_y", 0);
		pc.header.worldCx = item.value("world_cx", 0);
		pc.header.worldCy = item.value("world_cy", 0);

		const float origMinX = item.value("min_x", 0.0f);
		const float origMaxX = item.value("max_x", 0.0f);
		const float origMinY = item.value("min_y", 0.0f);
		const float origMaxY = item.value("max_y", 0.0f);

		// DirectX座標系変換
		pc.header.minX = -origMaxX;
		pc.header.maxX = -origMinX;
		pc.header.minZ = -origMaxY;
		pc.header.maxZ = -origMinY;

		pc.header.centerX = (pc.header.minX + pc.header.maxX) * 0.5f;
		pc.header.centerY = 0.0f;
		pc.header.centerZ = (pc.header.minZ + pc.header.maxZ) * 0.5f;

		pc.fileName = item.value("file", "");
		if (pc.fileName.empty() && item.contains("lod_files") && item["lod_files"].is_array() && !item["lod_files"].empty()) {
			pc.fileName = item["lod_files"][0].get<std::string>();
		}

		pc.fullPath = baseDir.empty() ? pc.fileName : (baseDir + "/" + pc.fileName);
		std::replace(pc.fullPath.begin(), pc.fullPath.end(), '\\', '/');

		if (item.contains("lod_files") && item["lod_files"].is_array() && !item["lod_files"].empty()) {
			for (size_t li = 0; li < item["lod_files"].size(); ++li) {
				if (!item["lod_files"][li].is_string()) continue;
				const std::string lodRel = item["lod_files"][li].get<std::string>();
				std::string lodFull = baseDir.empty() ? lodRel : (baseDir + "/" + lodRel);
				std::replace(lodFull.begin(), lodFull.end(), '\\', '/');
				if (std::filesystem::exists(lodFull)) {
					pc.lodFilePaths.emplace_back(static_cast<uint32_t>(li), lodFull);
					modelPathsToLoad.push_back(lodFull);
				}
			}
		}

		if (pc.lodFilePaths.empty() && !pc.fullPath.empty()) {
			pc.lodFilePaths.emplace_back(0u, pc.fullPath);
			modelPathsToLoad.push_back(pc.fullPath);
		}

		parsedChunks.push_back(std::move(pc));
	}

	char logBuf[320];
#if BENCHMARK_LEGACY_ASSIMP_TERRAIN
	sprintf_s(logBuf, "[TerrainChunkManager] Found %zu chunks in %s. Loading sequentially via Assimp...",
		parsedChunks.size(), jsonPath.c_str());
	Benchmark::Log(logBuf);

	if (!modelPathsToLoad.empty()) {
		auto legacyStart = std::chrono::high_resolution_clock::now();
		for (const auto& p : modelPathsToLoad) {
			ModelManager::GetInstance()->LoadModel(p);
		}
		auto legacyEnd = std::chrono::high_resolution_clock::now();
		double legacyMs = std::chrono::duration<double, std::milli>(legacyEnd - legacyStart).count();
		sprintf_s(logBuf, "[TerrainChunkManager] Sequential Assimp Load (%zu models): %.2f ms",
			modelPathsToLoad.size(), legacyMs);
		Benchmark::Log(logBuf);
	}
#else
	sprintf_s(logBuf, "[TerrainChunkManager] Found %zu chunks in %s. Loading models in parallel...",
		parsedChunks.size(), jsonPath.c_str());
	Benchmark::Log(logBuf);

	if (!modelPathsToLoad.empty()) {
		ModelManager::GetInstance()->LoadModelsParallel(modelPathsToLoad, /*useFastObjLoader=*/true);

		auto* mm = ModelManager::GetInstance();
		sprintf_s(logBuf, "[TerrainChunkManager] Breakdown -> Parse(FastOBJ, %u workers): %.2f ms / GPU Init(main thread): %.2f ms",
			mm->GetLastParallelWorkerCount(), mm->GetLastParallelParseMs(), mm->GetLastParallelGpuInitMs());
		Benchmark::Log(logBuf);
	}
#endif

	// TerrainPackageData を構築
	TerrainPackageData pkgData;
	pkgData.header.chunkCount = static_cast<uint32_t>(parsedChunks.size());
	pkgData.water = waterData;
	pkgData.chunks.reserve(parsedChunks.size());

	for (const auto& pc : parsedChunks) {
		TerrainPackageChunkData cData;
		cData.header = pc.header;
		cData.fileName = pc.fileName;
		cData.fullPath = pc.fullPath;

		for (const auto& [lodLvl, lodPath] : pc.lodFilePaths) {
			Model* m = ModelManager::GetInstance()->FindModel(lodPath);
			if (!m) continue;
			TerrainPackageLodData lData;
			lData.header.lodLevel = lodLvl;
			lData.header.switchDistance = (lodLvl < kMaxSupportedLodLevels) ? lodSwitchDistances_[lodLvl] : 0.0f;
			lData.modelData = m->GetModelData();
			lData.header.vertexCount = static_cast<uint32_t>(lData.modelData.vertices.size());
			lData.header.indexCount = static_cast<uint32_t>(lData.modelData.indices.size());
			lData.header.materialCount = static_cast<uint32_t>(lData.modelData.materials.size());
			cData.lods.push_back(std::move(lData));
		}

		cData.header.lodCount = static_cast<uint32_t>(cData.lods.size());
		pkgData.chunks.push_back(std::move(cData));
	}

	// 不足LOD（LOD1〜LOD3）を自動生成
	std::vector<TerrainLodLevelSpec> specs = TerrainLodGenerator::GetDefaultLodSpecs();
	for (size_t i = 0; i < specs.size() && i < kMaxSupportedLodLevels; ++i) {
		specs[i].switchDistance = lodSwitchDistances_[i];
	}
	uint32_t generatedChunks = 0;
	TerrainLodGenerator::GenerateMissingLodsParallel(pkgData, specs, &generatedChunks);

#if !BENCHMARK_LEGACY_ASSIMP_TERRAIN
	TerrainPackage::Save(packagePath.string(), pkgData);
#endif

	BuildRuntimeFromPackageData(pkgData, baseDir, /*forceOverwriteModels=*/false);

	auto endTime = std::chrono::high_resolution_clock::now();
	lastLoadTimeMs_ = std::chrono::duration<double, std::milli>(endTime - startTime).count();

#if BENCHMARK_LEGACY_ASSIMP_TERRAIN
	sprintf_s(logBuf, "[TerrainChunkManager] Successfully loaded terrain via Assimp (%d/%zu chunks, %.2f ms)",
		GetLoadedChunkCount(), chunks_.size(), lastLoadTimeMs_);
#else
	sprintf_s(logBuf,
		"[TerrainChunkManager] Successfully loaded and created multi-LOD package %s (%d/%zu chunks, maxLOD=%u, generated=%u, %.2f ms)",
		packagePath.filename().string().c_str(),
		GetLoadedChunkCount(),
		chunks_.size(),
		maxLodCount_,
		generatedChunks,
		lastLoadTimeMs_);
#endif
	Benchmark::Log(logBuf);
}

int TerrainChunkManager::GetLoadedChunkCount() const {
	if (mode_ == TerrainMode::SingleMesh) {
		return (singleMeshObject_ != nullptr) ? 1 : 0;
	}
	int count = 0;
	for (const auto& chunk : chunks_) {
		if (chunk.isLoaded) count++;
	}
	return count;
}

int TerrainChunkManager::GetRenderedLodChunkCount(uint32_t lodLevel) const {
	if (lodLevel >= kMaxSupportedLodLevels) {
		return 0;
	}
	return lodChunkCounts_[lodLevel];
}

void TerrainChunkManager::SetLodSwitchDistances(const std::array<float, kMaxSupportedLodLevels>& distances) {
	lodSwitchDistances_ = distances;
	lodSwitchDistances_[0] = 0.0f;
	for (size_t i = 1; i < kMaxSupportedLodLevels; ++i) {
		lodSwitchDistances_[i] = (std::max)(lodSwitchDistances_[i], lodSwitchDistances_[i - 1]);
	}
	useCustomLodDistances_ = true;
}

void TerrainChunkManager::SetLodHysteresis(float meters) {
	lodHysteresisMeters_ = (std::max)(0.0f, meters);
}

float TerrainChunkManager::GetEffectiveSwitchDistance(const TerrainChunk& chunk, int lodIndex) const {
	if (lodIndex <= 0 || lodIndex >= static_cast<int>(chunk.lodMeshes.size())) {
		return 0.0f;
	}
	const auto& lod = chunk.lodMeshes[lodIndex];
	if (!useCustomLodDistances_ && lod.switchDistance > 0.0f) {
		return lod.switchDistance;
	}
	if (lod.lodLevel < kMaxSupportedLodLevels) {
		return lodSwitchDistances_[lod.lodLevel];
	}
	return lod.switchDistance;
}

void TerrainChunkManager::ApplyDebugLodColors(bool enable) {
	for (auto& chunk : chunks_) {
		for (auto& lod : chunk.lodMeshes) {
			if (!lod.model) continue;
			const Vector4 targetColor = enable ? GetDebugColorForLod(lod.lodLevel) : lod.originalBaseColor;
			const size_t matCount = lod.model->GetMaterialCount();
			for (size_t m = 0; m < matCount; ++m) {
				lod.model->SetMaterialColor(static_cast<uint32_t>(m), targetColor);
			}
		}
	}
	appliedDebugLodColors_ = enable;
}

void TerrainChunkManager::Update(const Vector3& viewerPos, Camera* overrideCamera) {
	if (!isLoaded_ || !isVisible_) return;

	auto nowTick = std::chrono::steady_clock::now();
	if (hasWaterTick_) {
		float dt = std::chrono::duration<float>(nowTick - lastWaterTick_).count();
		waterTimeSec_ += std::clamp(dt, 0.0f, 0.1f);
	}
	lastWaterTick_ = nowTick;
	hasWaterTick_ = true;

	Camera* targetCam = overrideCamera ? overrideCamera : CameraManager::GetInstance()->GetActiveCamera();
	if (targetCam) {
		camera_ = targetCam;
	}

	if (oceanObject_) {
		oceanObject_->SetCamera(camera_);
		oceanObject_->SetMaterialEmissive(0, { 0.0f, 0.0f, 0.0f }, waterTimeSec_);
		oceanObject_->Update();
	}
	if (riverObject_) {
		riverObject_->SetCamera(camera_);
		riverObject_->SetMaterialEmissive(0, { 1.0f, 0.0f, 0.0f }, waterTimeSec_);
		riverObject_->Update();
	}

	if (mode_ == TerrainMode::SingleMesh) {
		if (singleMeshObject_) {
			singleMeshObject_->SetCamera(camera_);
			singleMeshObject_->Update();
		}
		renderedChunkCount_ = 1;
		return;
	}

	if (debugLodColors_ != appliedDebugLodColors_) {
		ApplyDebugLodColors(debugLodColors_);
	}

	std::array<FrustumPlane, 6> frustumPlanes{};
	const bool useFrustum = frustumCullingEnabled_ && (camera_ != nullptr);
	if (useFrustum) {
		ExtractFrustumPlanes(camera_->GetViewProjectionMatrix(), frustumPlanes);
	}

	renderedChunkCount_ = 0;
	frustumCulledChunkCount_ = 0;
	lodChunkCounts_.fill(0);
	renderedTriangleCount_ = 0;
	fullDetailTriangleCount_ = 0;

	constexpr float kSkirtSafetyMinYMargin = 85.0f;
	constexpr float kSafetyMaxYMargin = 25.0f;

	for (auto& chunk : chunks_) {
		if (!chunk.isLoaded || !chunk.object3d || chunk.lodMeshes.empty()) {
			chunk.isVisible = false;
			chunk.isFrustumCulled = false;
			continue;
		}

		// チャンクAABBへの最近接最短距離を計算
		const float clampedX = std::clamp(viewerPos.x, chunk.minX, chunk.maxX);
		const float clampedZ = std::clamp(viewerPos.z, chunk.minZ, chunk.maxZ);
		const float dx = clampedX - viewerPos.x;
		const float dz = clampedZ - viewerPos.z;
		const float distToAABB = std::sqrt(dx * dx + dz * dz);
		chunk.distanceToViewer = distToAABB;

		// 1. 距離カリング判定
		if (distToAABB > drawDistance_) {
			chunk.isVisible = false;
			chunk.isFrustumCulled = false;
			continue;
		}

		// 2. フラスタムカリング判定
		if (useFrustum && !IsAabbInFrustum(
			frustumPlanes,
			chunk.minX, chunk.minY - kSkirtSafetyMinYMargin, chunk.minZ,
			chunk.maxX, chunk.maxY + kSafetyMaxYMargin, chunk.maxZ)) {
			chunk.isVisible = false;
			chunk.isFrustumCulled = true;
			++frustumCulledChunkCount_;
			continue;
		}

		// 3. 多段階LOD選択（ヒステリシス付き）
		const int maxLodIdx = static_cast<int>(chunk.lodMeshes.size()) - 1;
		int targetLodIdx = 0;

		if (!lodEnabled_ || maxLodIdx <= 0) {
			targetLodIdx = 0;
		} else if (forcedLodLevel_ >= 0) {
			targetLodIdx = std::clamp(forcedLodLevel_, 0, maxLodIdx);
		} else {
			int rawLodIdx = 0;
			for (int i = 1; i <= maxLodIdx; ++i) {
				if (distToAABB >= GetEffectiveSwitchDistance(chunk, i)) {
					rawLodIdx = i;
				}
			}

			int curIdx = std::clamp(chunk.currentLodIndex, 0, maxLodIdx);
			if (rawLodIdx > curIdx) {
				while (curIdx < maxLodIdx &&
					distToAABB >= GetEffectiveSwitchDistance(chunk, curIdx + 1) + lodHysteresisMeters_) {
					++curIdx;
				}
			} else if (rawLodIdx < curIdx) {
				while (curIdx > 0 &&
					distToAABB < GetEffectiveSwitchDistance(chunk, curIdx) - lodHysteresisMeters_) {
					--curIdx;
				}
			}
			targetLodIdx = curIdx;
		}

		Model* targetModel = chunk.lodMeshes[targetLodIdx].model;
		if (chunk.currentLodIndex != targetLodIdx || chunk.object3d->GetModel() != targetModel) {
			chunk.currentLodIndex = targetLodIdx;
			chunk.object3d->SetModel(targetModel);
		}

		chunk.isVisible = true;
		chunk.isFrustumCulled = false;
		chunk.object3d->SetCamera(camera_);
		chunk.object3d->Update();

		++renderedChunkCount_;
		const uint32_t bucket = (std::min)(chunk.lodMeshes[targetLodIdx].lodLevel, kMaxSupportedLodLevels - 1);
		++lodChunkCounts_[bucket];
		renderedTriangleCount_ += chunk.lodMeshes[targetLodIdx].triangleCount;
		fullDetailTriangleCount_ += chunk.lodMeshes[0].triangleCount;
	}
}

void TerrainChunkManager::Draw() {
	if (!isLoaded_ || !isVisible_) return;

	Object3dCommon::GetInstance()->SetupCommonState();

	if (mode_ == TerrainMode::SingleMesh) {
		if (singleMeshObject_) {
			singleMeshObject_->Draw();
			renderedChunkCount_ = 1;
		}
		return;
	}

	renderedChunkCount_ = 0;
	for (auto& chunk : chunks_) {
		if (chunk.isVisible && chunk.object3d) {
			chunk.object3d->Draw();
			renderedChunkCount_++;
		}
	}

	if (oceanObject_) {
		oceanObject_->Draw();
	}
	if (riverObject_) {
		riverObject_->Draw();
	}
}

void TerrainChunkManager::DrawContourMap(Camera* cam) {
	if (!isLoaded_ || !cam) return;
	if (!contourPipelineState_) {
		CreateContourPipeline();
	}
	if (!contourPipelineState_) return;

	Object3dCommon::GetInstance()->SetupCommonState();
	Object3dCommon::GetInstance()->SetCameraPosition(cam->GetTranslate());

	if (mode_ == TerrainMode::SingleMesh) {
		if (singleMeshObject_) {
			singleMeshObject_->SetCamera(cam);
			singleMeshObject_->SetCustomPipelineState(contourPipelineState_.Get());
			singleMeshObject_->Update();
			singleMeshObject_->Draw();
			singleMeshObject_->SetCustomPipelineState(terrainPipelineState_.Get());
		}
		return;
	}

	for (auto& chunk : chunks_) {
		if (chunk.isVisible && chunk.object3d) {
			chunk.object3d->SetCamera(cam);
			chunk.object3d->SetCustomPipelineState(contourPipelineState_.Get());
			chunk.object3d->Update();
			chunk.object3d->Draw();
			chunk.object3d->SetCustomPipelineState(terrainPipelineState_.Get());
		}
	}
}

void TerrainChunkManager::Finalize() {
	chunks_.clear();
	singleMeshObject_.reset();
	oceanObject_.reset();
	riverObject_.reset();
	rivers_.clear();
	hasWaterLevel_ = false;
	hasWaterTick_ = false;
	terrainAirfields_.clear();
	appliedGradingAirfields_.clear();
	hasAppliedAirfieldGrading_ = false;
	isLoaded_ = false;
	appliedDebugLodColors_ = false;
	maxLodCount_ = 1;
	packageHeader_ = TerrainPackageHeader{};
	renderedChunkCount_ = 0;
	frustumCulledChunkCount_ = 0;
	lodChunkCounts_.fill(0);
	renderedTriangleCount_ = 0;
	fullDetailTriangleCount_ = 0;
}

void TerrainChunkManager::BuildChunkHeightGrid(TerrainChunk& chunk, const Model* model) {
	using namespace TerrainHeightDefaults;
	if (!model) {
		return;
	}
	const auto& vertices = model->GetModelData().vertices;
	if (vertices.empty()) {
		return;
	}

	const float spanX = chunk.maxX - chunk.minX;
	const float spanZ = chunk.maxZ - chunk.minZ;
	if (spanX <= kMinSpanEpsilon || spanZ <= kMinSpanEpsilon) {
		return;
	}

	chunk.heightSamples.assign(kTotalGridSamples, kUnsetHeightSentinel);

	float sumY = kZero;
	float minY = (std::numeric_limits<float>::max)();
	float maxY = std::numeric_limits<float>::lowest();

	for (const auto& v : vertices) {
		sumY += v.position.y;
		minY = (std::min)(minY, v.position.y);
		maxY = (std::max)(maxY, v.position.y);
		const float normX = std::clamp((v.position.x - chunk.minX) / spanX, kZero, kUnit);
		const float normZ = std::clamp((v.position.z - chunk.minZ) / spanZ, kZero, kUnit);
		const int ix = static_cast<int>(std::round(normX * static_cast<float>(kMaxCellIndex)));
		const int iz = static_cast<int>(std::round(normZ * static_cast<float>(kMaxCellIndex)));
		const size_t cellIdx = static_cast<size_t>(iz * kGridResolution + ix);
		if (v.position.y > chunk.heightSamples[cellIdx]) {
			chunk.heightSamples[cellIdx] = v.position.y;
		}
	}

	chunk.minY = minY;
	chunk.maxY = maxY;
	chunk.center.y = (minY + maxY) * 0.5f;

	const float meanY = sumY / static_cast<float>(vertices.size());

	for (int pass = kOriginCellIndex; pass < kNeighborFillPasses; ++pass) {
		std::vector<float> nextSamples = chunk.heightSamples;
		for (int iz = kOriginCellIndex; iz < kGridResolution; ++iz) {
			for (int ix = kOriginCellIndex; ix < kGridResolution; ++ix) {
				const size_t idx = static_cast<size_t>(iz * kGridResolution + ix);
				if (chunk.heightSamples[idx] > kUnsetHeightSentinel * kHalf) {
					continue;
				}
				float neighborSum = kZero;
				int neighborCount = kEmptyNeighborCount;
				for (int dz = kMinNeighborOffset; dz <= kMaxNeighborOffset; ++dz) {
					for (int dx = kMinNeighborOffset; dx <= kMaxNeighborOffset; ++dx) {
						const int nx = ix + dx;
						const int nz = iz + dz;
						if (nx < kOriginCellIndex || nx > kMaxCellIndex || nz < kOriginCellIndex || nz > kMaxCellIndex) {
							continue;
						}
						const float val = chunk.heightSamples[static_cast<size_t>(nz * kGridResolution + nx)];
						if (val > kUnsetHeightSentinel * kHalf) {
							neighborSum += val;
							++neighborCount;
						}
					}
				}
				if (neighborCount > kEmptyNeighborCount) {
					nextSamples[idx] = neighborSum / static_cast<float>(neighborCount);
				}
			}
		}
		chunk.heightSamples = std::move(nextSamples);
	}

	for (float& sample : chunk.heightSamples) {
		if (sample <= kUnsetHeightSentinel * kHalf) {
			sample = meanY;
		}
	}
}

namespace {
	void RecomputeTerrainChunkNormals(
		std::vector<Model::VertexData>& vertices,
		const std::vector<uint32_t>& indices) {
		std::vector<Vector3> accum(vertices.size(), { 0.0f, 0.0f, 0.0f });
		const size_t triCount = indices.size() / 3;
		for (size_t t = 0; t < triCount; ++t) {
			const uint32_t i0 = indices[t * 3 + 0];
			const uint32_t i1 = indices[t * 3 + 1];
			const uint32_t i2 = indices[t * 3 + 2];
			if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) {
				continue;
			}
			const auto& p0 = vertices[i0].position;
			const auto& p1 = vertices[i1].position;
			const auto& p2 = vertices[i2].position;
			const float e1x = p1.x - p0.x, e1y = p1.y - p0.y, e1z = p1.z - p0.z;
			const float e2x = p2.x - p0.x, e2y = p2.y - p0.y, e2z = p2.z - p0.z;
			float nx = e1y * e2z - e1z * e2y;
			float ny = e1z * e2x - e1x * e2z;
			float nz = e1x * e2y - e1y * e2x;
			if (ny < 0.0f) {
				nx = -nx;
				ny = -ny;
				nz = -nz;
			}
			accum[i0].x += nx; accum[i0].y += ny; accum[i0].z += nz;
			accum[i1].x += nx; accum[i1].y += ny; accum[i1].z += nz;
			accum[i2].x += nx; accum[i2].y += ny; accum[i2].z += nz;
		}
		for (size_t i = 0; i < vertices.size(); ++i) {
			const float len = std::sqrt(accum[i].x * accum[i].x + accum[i].y * accum[i].y + accum[i].z * accum[i].z);
			if (len > 1e-5f) {
				const float inv = 1.0f / len;
				vertices[i].normal = { accum[i].x * inv, accum[i].y * inv, accum[i].z * inv };
			} else {
				vertices[i].normal = { 0.0f, 1.0f, 0.0f };
			}
		}
	}
}

void TerrainChunkManager::ApplyAirfieldGrading(const std::vector<AirfieldDefinition>& airfields) {
	if (!isLoaded_ || mode_ != TerrainMode::Chunked || chunks_.empty()) {
		return;
	}
	if (hasAppliedAirfieldGrading_ && airfields == appliedGradingAirfields_) {
		return;
	}
	appliedGradingAirfields_ = airfields;
	hasAppliedAirfieldGrading_ = true;

	std::vector<const AirfieldDefinition*> activeAfs;
	activeAfs.reserve(airfields.size());
	for (const auto& af : airfields) {
		if (af.deformTerrain) {
			activeAfs.push_back(&af);
		}
	}

	for (auto& chunk : chunks_) {
		if (!chunk.isLoaded || chunk.lodMeshes.empty()) {
			continue;
		}

		bool overlapsAny = false;
		for (const AirfieldDefinition* af : activeAfs) {
			const float ext = af->GetExpandedGradingHalfExtent();
			if (chunk.maxX >= (af->position.x - ext) && chunk.minX <= (af->position.x + ext) &&
			    chunk.maxZ >= (af->position.z - ext) && chunk.minZ <= (af->position.z + ext)) {
				overlapsAny = true;
				break;
			}
		}

		if (!overlapsAny) {
			if (chunk.isGradedByAirfield && chunk.baseLodVertices.size() == chunk.lodMeshes.size()) {
				for (size_t li = 0; li < chunk.lodMeshes.size(); ++li) {
					if (chunk.lodMeshes[li].model && !chunk.baseLodVertices[li].empty()) {
						chunk.lodMeshes[li].model->UpdateVertices(chunk.baseLodVertices[li]);
					}
				}
				chunk.isGradedByAirfield = false;
				BuildChunkHeightGrid(chunk, chunk.lodMeshes[0].model);
			}
			continue;
		}

		if (chunk.baseLodVertices.size() != chunk.lodMeshes.size()) {
			chunk.baseLodVertices.clear();
			chunk.baseLodVertices.resize(chunk.lodMeshes.size());
			for (size_t li = 0; li < chunk.lodMeshes.size(); ++li) {
				if (chunk.lodMeshes[li].model) {
					chunk.baseLodVertices[li] = chunk.lodMeshes[li].model->GetModelDataRef().vertices;
				}
			}
		}

		for (size_t li = 0; li < chunk.lodMeshes.size(); ++li) {
			Model* lodModel = chunk.lodMeshes[li].model;
			const auto& baseVerts = chunk.baseLodVertices[li];
			if (!lodModel || baseVerts.empty()) {
				continue;
			}

			std::vector<Model::VertexData> gradedVerts = baseVerts;
			for (auto& v : gradedVerts) {
				float weightSum = 0.0f;
				float targetSum = 0.0f;
				float maxWeight = 0.0f;
				for (const AirfieldDefinition* af : activeAfs) {
					const float w = af->ComputeGradingWeight(v.position.x, v.position.z);
					if (w > 0.0f) {
						weightSum += w;
						targetSum += w * af->position.y;
						if (w > maxWeight) {
							maxWeight = w;
						}
					}
				}
				if (weightSum > 1e-5f) {
					const float targetY = targetSum / weightSum;
					const float alpha = std::clamp(maxWeight, 0.0f, 1.0f);
					v.position.y = v.position.y + (targetY - v.position.y) * alpha;
				}
			}

			RecomputeTerrainChunkNormals(gradedVerts, lodModel->GetModelDataRef().indices);
			lodModel->UpdateVertices(gradedVerts);
		}

		chunk.isGradedByAirfield = true;
		BuildChunkHeightGrid(chunk, chunk.lodMeshes[0].model);
	}
}

float TerrainChunkManager::GetTerrainHeightAt(float worldX, float worldZ, float fallbackY) const {
	return QuerySurfaceSample(worldX, worldZ, fallbackY).heightY;
}

GroundSurfaceSample TerrainChunkManager::QuerySurfaceSample(float worldX, float worldZ, float fallbackY) const {
	using namespace TerrainHeightDefaults;
	GroundSurfaceSample sample{};
	sample.heightY = fallbackY;
	sample.normal = { 0.0f, 1.0f, 0.0f };
	sample.material = SurfaceMaterial::DirtGrass;
	sample.roughness = 0.30f;

	if (!isLoaded_ || chunks_.empty()) {
		return sample;
	}

	auto sampleChunk = [&](const TerrainChunk& chunk) -> bool {
		if (worldX < chunk.minX || worldX > chunk.maxX ||
		    worldZ < chunk.minZ || worldZ > chunk.maxZ) {
			return false;
		}
		if (chunk.heightSamples.size() != kTotalGridSamples) {
			return true;
		}
		const float spanX = chunk.maxX - chunk.minX;
		const float spanZ = chunk.maxZ - chunk.minZ;
		if (spanX <= kMinSpanEpsilon || spanZ <= kMinSpanEpsilon) {
			return true;
		}

		const float fx = std::clamp((worldX - chunk.minX) / spanX, kZero, kUnit) * static_cast<float>(kMaxCellIndex);
		const float fz = std::clamp((worldZ - chunk.minZ) / spanZ, kZero, kUnit) * static_cast<float>(kMaxCellIndex);

		const int x0 = std::clamp(static_cast<int>(std::floor(fx)), kOriginCellIndex, kMaxCellIndex);
		const int z0 = std::clamp(static_cast<int>(std::floor(fz)), kOriginCellIndex, kMaxCellIndex);
		const int x1 = (std::min)(x0 + kNextCellStep, kMaxCellIndex);
		const int z1 = (std::min)(z0 + kNextCellStep, kMaxCellIndex);

		const float tx = fx - static_cast<float>(x0);
		const float tz = fz - static_cast<float>(z0);

		const float h00 = chunk.heightSamples[static_cast<size_t>(z0 * kGridResolution + x0)];
		const float h10 = chunk.heightSamples[static_cast<size_t>(z0 * kGridResolution + x1)];
		const float h01 = chunk.heightSamples[static_cast<size_t>(z1 * kGridResolution + x0)];
		const float h11 = chunk.heightSamples[static_cast<size_t>(z1 * kGridResolution + x1)];

		const float hx0 = h00 + (h10 - h00) * tx;
		const float hx1 = h01 + (h11 - h01) * tx;
		sample.heightY = hx0 + (hx1 - hx0) * tz;

		const float cellX = spanX / static_cast<float>(kMaxCellIndex);
		const float cellZ = spanZ / static_cast<float>(kMaxCellIndex);
		const float dhdx = ((h10 - h00) * (1.0f - tz) + (h11 - h01) * tz) / cellX;
		const float dhdz = ((h01 - h00) * (1.0f - tx) + (h11 - h10) * tx) / cellZ;
		const MyMath::Vector3 n = { -dhdx, 1.0f, -dhdz };
		const float nLen = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
		if (nLen > 1e-5f) {
			sample.normal = { n.x / nLen, n.y / nLen, n.z / nLen };
		}
		return true;
	};

	bool hitChunk = false;
	if (lastHitChunkIndex_ >= 0 && lastHitChunkIndex_ < static_cast<int>(chunks_.size())) {
		hitChunk = sampleChunk(chunks_[static_cast<size_t>(lastHitChunkIndex_)]);
	}
	if (!hitChunk) {
		for (int i = 0; i < static_cast<int>(chunks_.size()); ++i) {
			if (i == lastHitChunkIndex_) { continue; }
			if (sampleChunk(chunks_[static_cast<size_t>(i)])) {
				lastHitChunkIndex_ = i;
				hitChunk = true;
				break;
			}
		}
	}

	float wy = 0.0f;
	if (GetWaterSurfaceHeightAt(worldX, worldZ, wy, nullptr) && wy > sample.heightY) {
		sample.hasWater = true;
		sample.waterY = wy;
		sample.waterDepth = wy - sample.heightY;
	} else {
		sample.hasWater = false;
		sample.waterY = sample.heightY;
		sample.waterDepth = 0.0f;
	}

	return sample;
}

bool TerrainChunkManager::GetWaterSurfaceHeightAt(float worldX, float worldZ, float& outWaterY, bool* outIsRiver) const {
	bool found = false;
	float bestY = -1.0e8f;
	bool isRiverHit = false;

	if (hasWaterLevel_) {
		// CPU側ではパイプラインストールを避けるため低周波解析波で海面高を近似
		float waveOffset =
			0.85f * std::sin(worldX * 0.018f * 0.866f + worldZ * 0.018f * 0.500f + waterTimeSec_ * 1.15f) +
			0.42f * std::sin(worldX * 0.037f * 0.422f - worldZ * 0.037f * 0.906f + waterTimeSec_ * 1.65f);
		bestY = waterLevel_ + waveOffset;
		found = true;
	}

	for (const auto& river : rivers_) {
		if (river.points.size() < 2) continue;
		for (size_t i = 0; i + 1 < river.points.size(); ++i) {
			const auto& p0 = river.points[i];
			const auto& p1 = river.points[i + 1];
			float vx = p1.x - p0.x;
			float vz = p1.z - p0.z;
			float len2 = vx * vx + vz * vz;
			float t = (len2 > 1e-4f) ? std::clamp(((worldX - p0.x) * vx + (worldZ - p0.z) * vz) / len2, 0.0f, 1.0f) : 0.0f;
			float cx = p0.x + vx * t;
			float cz = p0.z + vz * t;
			float dist = std::hypot(worldX - cx, worldZ - cz);
			float halfW = (p0.width + (p1.width - p0.width) * t) * 0.55f;
			if (dist <= halfW) {
				float ry = p0.y + (p1.y - p0.y) * t;
				if (!found || ry > bestY) {
					bestY = ry;
					found = true;
					isRiverHit = true;
				}
			}
		}
	}

	if (found) {
		outWaterY = bestY;
		if (outIsRiver) *outIsRiver = isRiverHit;
	}
	return found;
}

TerrainChunkManager::SurfaceHit TerrainChunkManager::QuerySurfaceAt(float worldX, float worldZ, float fallbackY) const {
	SurfaceHit hit;
	hit.landY = GetTerrainHeightAt(worldX, worldZ, fallbackY);
	float wy = 0.0f;
	bool isRiv = false;
	if (GetWaterSurfaceHeightAt(worldX, worldZ, wy, &isRiv) && wy > hit.landY) {
		hit.type = SurfaceType::Water;
		hit.waterY = wy;
		hit.waterDepth = wy - hit.landY;
		hit.isRiver = isRiv;
	} else {
		hit.type = SurfaceType::Land;
		hit.waterY = hit.landY;
		hit.waterDepth = 0.0f;
		hit.isRiver = false;
	}
	return hit;
}

void TerrainChunkManager::DrawImGui() {
#ifdef USE_IMGUI
	if (!ImGui::Begin("Terrain System & Mode Switcher")) {
		ImGui::End();
		return;
	}

	ImGui::Text("Active Mode:");
	int modeIndex = (mode_ == TerrainMode::SingleMesh) ? 0 : 1;
	if (ImGui::RadioButton("1-Mesh (demo.obj)", &modeIndex, 0)) {
		SetTerrainMode(TerrainMode::SingleMesh);
	}
	ImGui::SameLine();
	if (ImGui::RadioButton("Chunked + Multi-LOD", &modeIndex, 1)) {
		SetTerrainMode(TerrainMode::Chunked);
	}

	ImGui::Separator();
	ImGui::Text("Load Status: %s (Last Load Time: %.2f ms)", isLoaded_ ? "Loaded" : "Not Loaded", lastLoadTimeMs_);
	ImGui::Checkbox("Visible", &isVisible_);

	if (mode_ == TerrainMode::SingleMesh) {
		ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "Mode: 1-Mesh Monolithic Terrain (40km x 40km)");
		ImGui::Text("Rendered Meshes: 1 / 1 (Tris: %u)", renderedTriangleCount_);
		ImGui::TextDisabled("Note: Distance culling and LOD cannot be applied to a single mesh.");
	} else {
		ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Package: %s (TRNP v%u, MaxLOD=%u)",
			terrainPackagePath_.c_str(), packageHeader_.version, maxLodCount_);
		ImGui::Text("Loaded Chunks: %d / %zu", GetLoadedChunkCount(), chunks_.size());

		const int distCulled = static_cast<int>(chunks_.size()) - renderedChunkCount_ - frustumCulledChunkCount_;
		ImGui::Text("Rendered: %d | Frustum Culled: %d | Dist Culled: %d",
			renderedChunkCount_, frustumCulledChunkCount_, (std::max)(0, distCulled));

		ImGui::Text("LOD Breakdown -> LOD0: %d | LOD1: %d | LOD2: %d | LOD3: %d",
			lodChunkCounts_[0], lodChunkCounts_[1], lodChunkCounts_[2], lodChunkCounts_[3]);

		const float reductionPct = (fullDetailTriangleCount_ > 0)
			? (1.0f - static_cast<float>(renderedTriangleCount_) / static_cast<float>(fullDetailTriangleCount_)) * 100.0f
			: 0.0f;
		ImGui::Text("Triangles: %u / %u full LOD0 (%.1f%% reduced)",
			renderedTriangleCount_, fullDetailTriangleCount_, reductionPct);

		ImGui::Separator();
		ImGui::Checkbox("Multi-Level LOD", &lodEnabled_);
		ImGui::SameLine();
		ImGui::Checkbox("Frustum Culling", &frustumCullingEnabled_);
		ImGui::SameLine();
		ImGui::Checkbox("Debug LOD Colors", &debugLodColors_);

		const char* lodModeLabels[] = { "Auto", "Force LOD0", "Force LOD1", "Force LOD2", "Force LOD3" };
		int comboIdx = (forcedLodLevel_ < 0) ? 0 : (forcedLodLevel_ + 1);
		if (ImGui::Combo("LOD Override", &comboIdx, lodModeLabels, IM_ARRAYSIZE(lodModeLabels))) {
			forcedLodLevel_ = comboIdx - 1;
		}

		ImGui::SliderFloat("Culling Distance (m)", &drawDistance_, 2000.0f, 40000.0f, "%.0f m");
		if (ImGui::Button("Reset to 10km (10000m)")) {
			drawDistance_ = 10000.0f;
		}

		bool distEdited = false;
		distEdited |= ImGui::SliderFloat("LOD1 Distance (m)", &lodSwitchDistances_[1], 500.0f, 15000.0f, "%.0f m");
		distEdited |= ImGui::SliderFloat("LOD2 Distance (m)", &lodSwitchDistances_[2], 1000.0f, 25000.0f, "%.0f m");
		distEdited |= ImGui::SliderFloat("LOD3 Distance (m)", &lodSwitchDistances_[3], 2000.0f, 35000.0f, "%.0f m");
		if (distEdited) {
			SetLodSwitchDistances(lodSwitchDistances_);
		}
		ImGui::SliderFloat("LOD Hysteresis (m)", &lodHysteresisMeters_, 0.0f, 500.0f, "%.0f m");

		if (ImGui::Button("Reset LOD Distances")) {
			lodSwitchDistances_ = { 0.0f, 2500.0f, 5000.0f, 8000.0f };
			lodHysteresisMeters_ = 150.0f;
			useCustomLodDistances_ = false;
		}
		ImGui::SameLine();
		if (ImGui::Button("Rebuild .terrain Package")) {
			RebuildPackageWithLods();
		}
	}

	ImGui::Separator();
	if (ImGui::Button("Reload Terrain")) {
		Reload();
	}

	ImGui::End();
#endif
}
