#pragma once
#include <cstdint>
#include <vector>
#include "TerrainPackage.h"

/// <summary>
/// 1段階分のLOD生成パラメータ
/// </summary>
struct TerrainLodLevelSpec {
	uint32_t lodLevel = 0;       // 0 = 原寸, 1..3 = 低減LOD
	uint32_t gridStride = 1;     // グリッド間引きステップ (1, 2, 4, 8...)
	float switchDistance = 0.0f; // 切り替え推奨距離 (m)
	float skirtDepth = 0.0f;     // チャンク外周スカート深さ (m)
};

/// <summary>
/// LOD0 メッシュから多段階LOD（スカート付き）を自動生成するジェネレータ
/// </summary>
class TerrainLodGenerator {
public:
	/// <summary>既定の4段階LOD仕様 (LOD0〜LOD3) を返す</summary>
	static std::vector<TerrainLodLevelSpec> GetDefaultLodSpecs();

	/// <summary>単一チャンクの LOD0 データから指定仕様の LOD メッシュを生成する</summary>
	static bool GenerateLodFromLod0(
		const dawnEngine::Model::ModelData& lod0,
		float minX,
		float maxX,
		float minZ,
		float maxZ,
		const TerrainLodLevelSpec& spec,
		dawnEngine::Model::ModelData& outLod);

	/// <summary>パッケージ内の不足LODをマルチスレッド並列で生成する（1チャンクでも生成したら true）</summary>
	static bool GenerateMissingLodsParallel(
		TerrainPackageData& packageData,
		const std::vector<TerrainLodLevelSpec>& specs = GetDefaultLodSpecs(),
		uint32_t* outGeneratedChunks = nullptr);
};
