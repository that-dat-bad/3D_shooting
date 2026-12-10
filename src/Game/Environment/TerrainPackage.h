#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../../engine/Graphics/Model/Model.h"

// 統合地形パッケージフォーマット定義 (TRNP v1)
#pragma pack(push, 1)
struct TerrainPackageHeader {
	char magic[4] = { 'T', 'R', 'N', 'P' }; // "TRNP"
	uint32_t version = 1;                   // フォーマットバージョン
	uint32_t chunkCount = 0;                // チャンク総数
	uint32_t maxLODCount = 1;               // サポート最大LOD段階数
	float worldSizeX = 40000.0f;            // 全体ワールドXサイズ
	float worldSizeZ = 40000.0f;            // 全体ワールドZサイズ
	float chunkSize = 4000.0f;              // 1チャンクの一辺のサイズ
	uint8_t reserved[32] = { 0 };           // 将来拡張用パディング
};

struct ChunkMetaHeader {
	int32_t gridX = 0;
	int32_t gridY = 0;
	int32_t worldCx = 0;
	int32_t worldCy = 0;
	float minX = 0.0f;
	float maxX = 0.0f;
	float minZ = 0.0f;
	float maxZ = 0.0f;
	float centerX = 0.0f;
	float centerY = 0.0f;
	float centerZ = 0.0f;
	uint32_t lodCount = 1;                  // 格納されているLODメッシュ数
	uint8_t reserved[32] = { 0 };           // 将来拡張用パディング
};

struct LodMetaHeader {
	uint32_t lodLevel = 0;                  // 0 = LOD0, 1 = LOD1, ...
	float switchDistance = 0.0f;            // LOD切り替え推奨距離
	uint32_t vertexCount = 0;
	uint32_t indexCount = 0;
	uint32_t materialCount = 0;
	uint8_t reserved[16] = { 0 };
};
#pragma pack(pop)

static_assert(sizeof(TerrainPackageHeader) == 60, "TerrainPackageHeader size must remain 60 bytes for TRNP v1 compatibility");
static_assert(sizeof(ChunkMetaHeader) == 80, "ChunkMetaHeader size must remain 80 bytes for TRNP v1 compatibility");
static_assert(sizeof(LodMetaHeader) == 36, "LodMetaHeader size must remain 36 bytes for TRNP v1 compatibility");

// パッケージ内水系データ
struct TerrainWaterRiverPoint {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float width = 120.0f;
};

struct TerrainWaterRiverSpline {
	float width = 120.0f;
	std::vector<TerrainWaterRiverPoint> points;
};

struct TerrainPackageWaterData {
	bool hasWaterSection = false;
	bool hasWaterLevel = false;
	float waterLevel = 0.0f;
	std::string oceanMeshFile;
	std::string riverMeshFile;
	std::vector<TerrainWaterRiverSpline> rivers;
};

// 1つのLODメッシュデータ
struct TerrainPackageLodData {
	LodMetaHeader header{};
	dawnEngine::Model::ModelData modelData;
};

// 1チャンクの全データ（メタ情報 + 全LODモデル）
struct TerrainPackageChunkData {
	ChunkMetaHeader header{};
	std::string fileName;
	std::string fullPath;
	std::vector<TerrainPackageLodData> lods;
};

// パッケージ全体データ
struct TerrainPackageData {
	TerrainPackageHeader header{};
	std::vector<TerrainPackageChunkData> chunks;
	TerrainPackageWaterData water;
};

// 頂点本体をスキップして取得する軽量サマリー情報
struct TerrainPackageChunkSummary {
	ChunkMetaHeader header{};
	std::string fileName;
	std::string fullPath;
	std::vector<LodMetaHeader> lodHeaders;
};

/// <summary>
/// .terrain (TRNP v1) バイナリパッケージの読み込み・書き出しユーティリティ
/// </summary>
class TerrainPackage {
public:
	static constexpr uint32_t kSupportedVersion = 1;

	/// <summary>.terrain からヘッダ・全チャンク情報・全LODモデルデータを読み込む</summary>
	static bool Load(const std::string& packagePath, TerrainPackageData& outData);

	/// <summary>頂点/インデックス本体をスキップし、チャンク情報とLOD構成メタ情報だけを取得する</summary>
	static bool ReadSummary(
		const std::string& packagePath,
		TerrainPackageHeader& outHeader,
		std::vector<TerrainPackageChunkSummary>& outChunks);

	/// <summary>多段階LODおよびメタ情報を .terrain へ書き出す（一時ファイル経由の安全書き込み）</summary>
	static bool Save(const std::string& packagePath, const TerrainPackageData& data);
};
