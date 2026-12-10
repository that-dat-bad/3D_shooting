#pragma once
#include <array>
#include <chrono>
#include <d3d12.h>
#include <memory>
#include <string>
#include <vector>
#include <wrl.h>
#include "TerrainPackage.h"
#include "AirfieldDefinition.h"
#include "../FlightModel/GroundSurface.h"
#include "../../engine/Graphics/Model/Object3d.h"
#include "../../engine/base/Math/MyMath.h"

namespace DawnEngine { class Object3dCommon; }
namespace DawnEngine { class Camera; }
namespace DawnEngine { class Model; }

// 地形の描画モード
enum class TerrainMode {
	SingleMesh, // 1枚メッシュ版
	Chunked     // チャンク分割版
};

// LODメッシュ
struct TerrainLodMesh {
	uint32_t lodLevel = 0;       // LODレベル
	float switchDistance = 0.0f; // 切り替え距離
	std::string fullPath;        // ModelManagerキー
	DawnEngine::Model* model = nullptr;      // モデル参照（実体はModelManager管理）
	uint32_t triangleCount = 0;  // 三角形数
	Vector4 originalBaseColor = { 1.0f, 1.0f, 1.0f, 1.0f };
};

namespace TerrainHeightDefaults {
	inline constexpr int kGridResolution = 51;
	inline constexpr int kOriginCellIndex = 0;
	inline constexpr int kNextCellStep = 1;
	inline constexpr int kMaxCellIndex = kGridResolution - kNextCellStep;
	inline constexpr size_t kTotalGridSamples = static_cast<size_t>(kGridResolution * kGridResolution);
	inline constexpr float kZero = 0.0f;
	inline constexpr float kHalf = 0.5f;
	inline constexpr float kUnit = 1.0f;
	inline constexpr float kMinSpanEpsilon = 0.001f;
	inline constexpr float kUnsetHeightSentinel = -1.0e8f;
	inline constexpr float kDefaultFallbackHeight = 0.0f;
	inline constexpr int kNeighborFillPasses = 2;
	inline constexpr int kMinNeighborOffset = -1;
	inline constexpr int kMaxNeighborOffset = 1;
	inline constexpr int kEmptyNeighborCount = 0;
}

// 地形チャンクデータ
struct TerrainChunk {
	int gridX = 0;
	int gridY = 0;
	int worldCx = 0;
	int worldCy = 0;
	float minX = 0.0f;
	float maxX = 0.0f;
	float minY = 0.0f;
	float maxY = 0.0f;
	float minZ = 0.0f;
	float maxZ = 0.0f;
	Vector3 center = { 0.0f, 0.0f, 0.0f };
	std::string fileName;
	std::string fullPath;

	// ハイトマップサンプル (LOD0準拠)
	std::vector<float> heightSamples;

	// LODメッシュ配列 (lodLevel昇順)
	std::vector<TerrainLodMesh> lodMeshes;
	int currentLodIndex = 0;

	// 飛行場整地前の元頂点配列 (LOD別・遅延スナップショット)
	std::vector<std::vector<DawnEngine::Model::VertexData>> baseLodVertices;
	bool isGradedByAirfield = false;

	// 描画用オブジェクト（LOD切替時は Model* を差し替える）
	std::unique_ptr<DawnEngine::Object3d> object3d;

	bool isLoaded = false;
	bool isVisible = false;
	bool isFrustumCulled = false;
	float distanceToViewer = 0.0f;
};

// 地形管理クラス
class TerrainChunkManager {
public:
	static constexpr uint32_t kMaxSupportedLodLevels = 4;

	static TerrainChunkManager* GetInstance();

	// 初期化
	// object3dCommon: 描画共通基盤
	// camera: 描画カメラ
	// terrainPath: .terrain / chunks_info.json / .obj のいずれか
	void Initialize(
		DawnEngine::Object3dCommon* object3dCommon,
		DawnEngine::Camera* camera,
		const std::string& terrainPath = "Resources/terrains/demo2/chunks.terrain");

	// .terrain パッケージから直接読み込み（未存在時は同階層の chunks_info.json へフォールバック）
	bool LoadFromPackage(const std::string& packagePath);

	// 現行の LOD 距離設定を用いて .terrain パッケージを再構築・保存する
	bool RebuildPackageWithLods();

	// モード切り替え
	void SetTerrainMode(TerrainMode mode);
	TerrainMode GetTerrainMode() const { return mode_; }

	// 更新
	// viewerPos: 視点座標
	// overrideCamera: 指定時はアクティブカメラの代わりにこのカメラを使用
	void Update(const Vector3& viewerPos, DawnEngine::Camera* overrideCamera = nullptr);

	// 描画
	void Draw();
	void DrawContourMap(DawnEngine::Camera* cam);
	void SetCamera(DawnEngine::Camera* cam) { camera_ = cam; }

	// 終了処理
	void Finalize();

	bool IsLoaded() const { return isLoaded_; }

	// 再読み込み
	void Reload();

	// 表示設定
	void SetVisible(bool visible) { isVisible_ = visible; }
	bool IsVisible() const { return isVisible_; }

	// パッケージ・チャンク・LOD情報アクセサ
	const TerrainPackageHeader& GetPackageHeader() const { return packageHeader_; }
	const std::vector<TerrainChunk>& GetChunks() const { return chunks_; }
	uint32_t GetMaxLodCount() const { return maxLodCount_; }

	// 統計情報
	int GetTotalChunkCount() const { return (mode_ == TerrainMode::SingleMesh) ? 1 : static_cast<int>(chunks_.size()); }
	int GetLoadedChunkCount() const;
	int GetRenderedChunkCount() const { return renderedChunkCount_; }
	int GetFrustumCulledChunkCount() const { return frustumCulledChunkCount_; }
	int GetRenderedLodChunkCount(uint32_t lodLevel) const;
	uint32_t GetRenderedTriangleCount() const { return renderedTriangleCount_; }
	uint32_t GetFullDetailTriangleCount() const { return fullDetailTriangleCount_; }

	// LOD / カリング制御
	void SetDrawDistance(float distance) { drawDistance_ = distance; }
	float GetDrawDistance() const { return drawDistance_; }

	void SetLodEnabled(bool enabled) { lodEnabled_ = enabled; }
	bool IsLodEnabled() const { return lodEnabled_; }

	void SetFrustumCullingEnabled(bool enabled) { frustumCullingEnabled_ = enabled; }
	bool IsFrustumCullingEnabled() const { return frustumCullingEnabled_; }

	void SetLodSwitchDistances(const std::array<float, kMaxSupportedLodLevels>& distances);
	const std::array<float, kMaxSupportedLodLevels>& GetLodSwitchDistances() const { return lodSwitchDistances_; }

	void SetLodHysteresis(float meters);
	float GetLodHysteresis() const { return lodHysteresisMeters_; }

	// 地形標高取得
	float GetTerrainHeightAt(
		float worldX,
		float worldZ,
		float fallbackY = TerrainHeightDefaults::kDefaultFallbackHeight) const;

	// 地表種別
	enum class SurfaceType {
		Land,
		Water
	};

	struct SurfaceHit {
		SurfaceType type = SurfaceType::Land;
		float landY = 0.0f;
		float waterY = 0.0f;
		float waterDepth = 0.0f;
		bool isRiver = false;
	};

	struct RiverPoint {
		float x = 0.0f;
		float y = 0.0f; // 水面標高
		float z = 0.0f;
		float width = 120.0f;
	};

	struct RiverSpline {
		float width = 120.0f;
		std::vector<RiverPoint> points;
	};

	// 水面標高取得
	bool GetWaterSurfaceHeightAt(float worldX, float worldZ, float& outWaterY, bool* outIsRiver = nullptr) const;

	// 陸地・水面を統合したサーフェス判定
	SurfaceHit QuerySurfaceAt(float worldX, float worldZ, float fallbackY = TerrainHeightDefaults::kDefaultFallbackHeight) const;
	GroundSurfaceSample QuerySurfaceSample(float worldX, float worldZ, float fallbackY = TerrainHeightDefaults::kDefaultFallbackHeight) const;

	bool HasWater() const { return hasWaterLevel_ || !rivers_.empty(); }
	float GetWaterLevel() const { return waterLevel_; }

	// 飛行場に合わせたチャンク頂点・高度グリッドのリアルタイム非破壊整地
	void ApplyAirfieldGrading(const std::vector<AirfieldDefinition>& airfields);
	const std::vector<AirfieldDefinition>& GetTerrainAirfields() const { return terrainAirfields_; }
	const std::string& GetActiveTerrainPath() const {
		if (mode_ == TerrainMode::SingleMesh) {
			return singleMeshPath_;
		}
		return !terrainPackagePath_.empty() ? terrainPackagePath_ : chunkJsonPath_;
	}

	// デバッグ用UI
	void DrawImGui();

private:
	TerrainChunkManager() = default;
	~TerrainChunkManager() = default;
	TerrainChunkManager(const TerrainChunkManager&) = delete;
	TerrainChunkManager& operator=(const TerrainChunkManager&) = delete;

	void LoadSingleMesh(const std::string& objPath);
	void LoadChunked(const std::string& jsonPath);
	bool LoadPackage(const std::string& packagePath);
	bool BuildRuntimeFromPackageData(const TerrainPackageData& pkgData, const std::string& baseDir, bool forceOverwriteModels = false);
	void ApplyWaterData(const TerrainPackageWaterData& waterData, const std::string& baseDir);
	bool ParseWaterFromJson(const std::string& jsonPath, TerrainPackageWaterData& outWater) const;
	void LoadWaterFromJson(const std::string& jsonPath);
	float GetEffectiveSwitchDistance(const TerrainChunk& chunk, int lodIndex) const;
	void ApplyDebugLodColors(bool enable);
	static void BuildChunkHeightGrid(TerrainChunk& chunk, const DawnEngine::Model* model);

	TerrainMode mode_ = TerrainMode::Chunked;
	std::string singleMeshPath_ = "Resources/terrains/demo.obj";
	std::string terrainPackagePath_ = "Resources/terrains/demo2/chunks.terrain";
	std::string chunkJsonPath_ = "Resources/terrains/demo2/chunks_info.json";

	TerrainPackageHeader packageHeader_{};
	uint32_t maxLodCount_ = 1;

	std::unique_ptr<DawnEngine::Object3d> singleMeshObject_;
	std::vector<TerrainChunk> chunks_;

	DawnEngine::Object3dCommon* object3dCommon_ = nullptr;
	DawnEngine::Camera* camera_ = nullptr;

	bool isLoaded_ = false;
	bool isVisible_ = true;
	float drawDistance_ = 10000.0f; // デフォルト10kmカリング距離
	bool lodEnabled_ = true;
	bool frustumCullingEnabled_ = true; // デフォルトON
	bool debugLodColors_ = false;
	bool appliedDebugLodColors_ = false;
	int forcedLodLevel_ = -1; // -1 = Auto
	std::array<float, kMaxSupportedLodLevels> lodSwitchDistances_ = { 0.0f, 2500.0f, 5000.0f, 8000.0f };
	bool useCustomLodDistances_ = false;
	float lodHysteresisMeters_ = 150.0f;

	int renderedChunkCount_ = 0;
	int frustumCulledChunkCount_ = 0;
	std::array<int, kMaxSupportedLodLevels> lodChunkCounts_{};
	uint32_t renderedTriangleCount_ = 0;
	uint32_t fullDetailTriangleCount_ = 0;
	double lastLoadTimeMs_ = 0.0;

	void CreateTerrainPipeline();
	void CreateWaterPipeline();
	void CreateContourPipeline();
	Microsoft::WRL::ComPtr<ID3D12PipelineState> terrainPipelineState_;
	Microsoft::WRL::ComPtr<ID3D12PipelineState> waterPipelineState_;
	Microsoft::WRL::ComPtr<ID3D12PipelineState> contourPipelineState_;

	// 水系データ
	bool hasWaterLevel_ = false;
	float waterLevel_ = 0.0f;
	float waterTimeSec_ = 0.0f;
	std::chrono::steady_clock::time_point lastWaterTick_{};
	bool hasWaterTick_ = false;
	std::vector<RiverSpline> rivers_;
	std::unique_ptr<DawnEngine::Object3d> oceanObject_;
	std::unique_ptr<DawnEngine::Object3d> riverObject_;

	// 飛行場メタ情報・適用済みキャッシュ
	std::vector<AirfieldDefinition> terrainAirfields_;
	std::vector<AirfieldDefinition> appliedGradingAirfields_;
	bool hasAppliedAirfieldGrading_ = false;
	mutable int lastHitChunkIndex_ = -1;
};
