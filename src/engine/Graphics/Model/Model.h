#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include "../base/Math/MyMath.h"
#include "../../Physics/Collider.h"

using namespace MyMath;

namespace dawnEngine {
class ModelCommon;
class Camera;

// <summary>
// 3Dモデルデータを保持し描画を行うクラス
// </summary>
class Model {
public:
	// <summary>
	// モデルの初期化
	// </summary>
	// <param name="modelCommon">ModelCommonポインタ</param>
	// <param name="directorypath">ディレクトリパス</param>
	// <param name="filename">ファイル名</param>
	void Initialize(ModelCommon* modelCommon, const std::string& directorypath, const std::string& filename);
	
	// <summary>
	// モデルの描画コマンド発行
	// </summary>
	void Draw();

	// CSスキニング実行（グラフィックス描画前にObject3d::Drawから呼ぶ）
	void DispatchSkinning(ID3D12GraphicsCommandList* commandList);

	// 特定のノードのみを描画するコマンド発行
	void DrawNode(const std::string& nodeName);

	// スケルトン・プロシージャルボーン制御API
	bool HasBones() const { return !modelData_.bones.empty(); }
	bool HasBone(const std::string& boneName) const { return modelData_.boneIndexMap.contains(boneName); }
	void SetBoneLocalRotation(const std::string& boneName, const Quaternion& deltaRot);
	void SetBoneLocalTransform(const std::string& boneName, const Vector3& deltaTranslate, const Quaternion& deltaRot, const Vector3& deltaScale = { 1.0f, 1.0f, 1.0f });
	void ClearBoneOverrides();
	void UpdateBoneMatrices();
	std::unique_ptr<Model> CreateDetachedSubModel(
		const std::vector<std::string>& targetNodeNames,
		const std::unordered_set<std::string>& includeBoneNames,
		const std::unordered_set<std::string>& excludeBoneNames,
		Vector3* outLocalPivot = nullptr,
		Vector3* outHalfExtents = nullptr) const;

	// <summary>
	// デバッグ用: スケルトンの描画
	// </summary>
	// <param name="objectWorldMatrix">オブジェクトのワールド行列</param>
	// <param name="camera">カメラ</param>
	// <param name="color">描画色</param>
	void DebugDrawSkeleton(const Matrix4x4& objectWorldMatrix, Camera* camera, const Vector4& color = { 1.0f, 1.0f, 1.0f, 1.0f });

	void SetShininess(float shininess) { for (auto* mat : materialDatas_) { if (mat) mat->shininess = shininess; } }
	float GetShininess() const { return !materialDatas_.empty() && materialDatas_[0] ? materialDatas_[0]->shininess : 0.0f; }

	void SetEnvironmentCoefficient(float coefficient) { for (auto* mat : materialDatas_) { if (mat) mat->environmentCoefficient = coefficient; } }
	float GetEnvironmentCoefficient() const { return !materialDatas_.empty() && materialDatas_[0] ? materialDatas_[0]->environmentCoefficient : 0.0f; }

	void SetSpecularIntensity(float intensity) { for (auto* mat : materialDatas_) { if (mat) mat->specularIntensity = intensity; } }
	float GetSpecularIntensity() const { return !materialDatas_.empty() && materialDatas_[0] ? materialDatas_[0]->specularIntensity : 0.0f; }

	void SetColor(const Vector4& color) { for (auto* mat : materialDatas_) { if (mat) mat->color = color; } }

	struct VertexData {
		Vector4 position;
		Vector2 texcoord;
		Vector3 normal;
		float padding[3] = { 0.0f, 0.0f, 0.0f };
		Vector4 weight;
		int32_t indices[4];
	};
	struct Material {
		Vector4 color;
		int32_t enableLighting;
		float shininess;
		float environmentCoefficient;
		float specularIntensity; // 反射強度
		Vector3 emissiveColor = { 0.0f, 0.0f, 0.0f }; // 自発光色
		float emissiveIntensity = 0.0f;               // 自発光強度
		Matrix4x4 uvTransform; // UV変換行列
	};

	struct BoneMatrix {
		Matrix4x4 matrices[100];
	};
	void ComputeCurrentBoneMatrices(BoneMatrix* outBoneMatrix) const;
	struct SkinningParams {
		uint32_t numVertices;
		float padding[3] = { 0.0f, 0.0f, 0.0f };
	};
	struct MaterialData {
		std::string textureFilePath;
		uint32_t textureIndex = 0;
		Vector4 baseColor = { 1.0f, 1.0f, 1.0f, 1.0f }; //デフォルトは白
		float shininess = 50.0f;
		float environmentCoefficient = 0.0f; //環境マップの反射度合い
		float specularIntensity = 1.0f;      // 反射強度
		Vector3 emissiveColor = { 0.0f, 0.0f, 0.0f }; // 自発光色
		float emissiveIntensity = 0.0f;               // 自発光強度
	};
	struct MeshInfo {
		uint32_t indexOffset;
		uint32_t indexCount;
		uint32_t materialIndex = 0;
	};
	struct Node {
		Matrix4x4 localMatrix = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
		std::string name;
		std::vector<Node> children;
		std::vector<MeshInfo> meshes;
	};
	struct ModelData {
		std::vector<VertexData> vertices;
		std::vector<uint32_t> indices;
		std::vector<MaterialData> materials;
		Node rootNode;
		struct BoneData {
			std::string name;
			Matrix4x4 inverseBindPoseMatrix;//初期姿勢の逆行列
		};
		std::vector<BoneData> bones;//ボーンの配列
		std::map < std::string, uint32_t> boneIndexMap;//ボーン名からインデックスへのマップ
	};

	template <typename tValue>
	struct Keyframe {
		float time;
		tValue value;
	};
	using KeyframeVector3 = Keyframe<Vector3>;
	using KeyframeQuaternion = Keyframe<Quaternion>;

	struct NodeAnimation {
		std::vector<KeyframeVector3> translate;
		std::vector<KeyframeQuaternion> rotate;
		std::vector<KeyframeVector3> scale;
	};

	struct Animation {
		float duration;
		std::map<std::string, NodeAnimation> nodeAnimations;
	};

	static ModelData LoadModelFile(const std::string& directoryPath, const std::string& filename);
	// <summary>
	// Assimp を経由しない軽量OBJローダー
	// 地形チャンクなど大量の単純OBJを高速に読み込むためのもの
	// </summary>
	static ModelData LoadObjFileFast(const std::string& filePath);
	static Animation LoadAnimationFile(const std::string& directoryPath, const std::string& filename, const std::string& animationName);
	static std::vector<std::string> LoadAnimationNames(const std::string& directoryPath, const std::string& filename, const std::string& animationName = "");
	ModelData GetModelData() const { return modelData_; }
	const ModelData& GetModelDataRef() const { return modelData_; }

	// <summary>
	// 事前パース済みモデルデータからの初期化
	// </summary>
	void InitializeFromModelData(ModelCommon* modelCommon, ModelData modelData);

	// <summary>
	// 動的メッシュ変形用: 頂点配列を更新し、旧GPUバッファはフレーム完了後に安全解放する
	// </summary>
	void UpdateVertices(const std::vector<VertexData>& newVertices);

	// アニメーションを再生スタートする関数
	void PlayAnimation(Animation* animation);

	// 毎フレーム呼んでアニメーションを進める関数
	void Update(float deltaTime);

	// <summary>
	// モデル全体のメッシュに対するレイキャスト判定
	// </summary>
	bool IntersectRay(const Ray& ray, const Matrix4x4& worldMatrix, RaycastHit* outHit = nullptr) const;

	// <summary>
	// 特定ノードのメッシュに対するレイキャスト判定
	// </summary>
	bool IntersectRayNode(const std::string& nodeName, const Ray& ray, const Matrix4x4& nodeWorldMatrix, RaycastHit* outHit = nullptr) const;

	// マテリアルのカラーを設定
	void SetMaterialColor(uint32_t materialIndex, const Vector4& color);
	// マテリアルのライティング有効/無効を設定
	void SetMaterialEnableLighting(uint32_t materialIndex, bool enableLighting);
	// マテリアルの反射強度を設定
	void SetMaterialSpecularIntensity(uint32_t materialIndex, float intensity);
	// マテリアルの自発光を設定
	void SetMaterialEmissive(uint32_t materialIndex, const Vector3& color, float intensity);
	// マテリアルの光沢度を設定
	void SetMaterialShininess(uint32_t materialIndex, float shininess);
	// マテリアルの環境反射係数を設定
	void SetMaterialEnvironmentCoefficient(uint32_t materialIndex, float coefficient);
	// マテリアル数を取得
	size_t GetMaterialCount() const { return materialDatas_.size(); }

private:

	ModelCommon* modelCommon_ = nullptr;

	// モデルデータ
	ModelData modelData_;

	//--頂点データ--//
	// バッファリソース
	Microsoft::WRL::ComPtr<ID3D12Resource> vertexBuffer_ = nullptr;
	// バッファリソース内のデータを指すポインタ
	VertexData* vertexData_ = nullptr;
	// バッファビュー
	D3D12_VERTEX_BUFFER_VIEW vertexBufferView_{};

	// CSスキニング用リソース
	Microsoft::WRL::ComPtr<ID3D12Resource> skinnedVertexBuffer_ = nullptr;
	D3D12_VERTEX_BUFFER_VIEW skinnedVertexBufferView_{};
	Microsoft::WRL::ComPtr<ID3D12Resource> skinningParamsResource_ = nullptr;

	uint32_t rawVertexSrvIndex_ = 0;
	uint32_t skinnedVertexUavIndex_ = 0;

	//--インデックスデータ--//
	Microsoft::WRL::ComPtr<ID3D12Resource> indexBuffer_ = nullptr;
	D3D12_INDEX_BUFFER_VIEW indexBufferView_{};

	//--マテリアル--//
	std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> materialResources_;
	std::vector<Material*> materialDatas_;


	static constexpr uint32_t kMaxBoneSlotsPerFrame = 32;
	static constexpr size_t kBoneCbStride = (sizeof(BoneMatrix) + 0xffu) & ~static_cast<size_t>(0xffu);

	struct BoneLocalOverride {
		Vector3 translate = { 0.0f, 0.0f, 0.0f };
		Quaternion rotate = { 0.0f, 0.0f, 0.0f, 1.0f };
		Vector3 scale = { 1.0f, 1.0f, 1.0f };
	};

	Microsoft::WRL::ComPtr<ID3D12Resource> boneResource_;
	BoneMatrix* boneData_ = nullptr;
	uint8_t* boneResourceMapped_ = nullptr;
	uint32_t lastBoneFrameIndex_ = 0xFFFFFFFFu;
	uint32_t currentBoneSlotInFrame_ = 0;
	D3D12_GPU_VIRTUAL_ADDRESS activeBoneGpuAddress_ = 0;
	D3D12_RESOURCE_STATES skinnedVertexState_ = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
	bool skinningDirty_ = true;
	std::unordered_map<std::string, BoneLocalOverride> boneOverrides_;

	// 現在再生中のアニメーションデータ
	Animation* playingAnimation_ = nullptr;
	// 現在の再生時間（秒）
	float animationTime_ = 0.0f;
	BoneMatrix* AcquireBoneMatrixSlot(D3D12_GPU_VIRTUAL_ADDRESS* outGpuAddress = nullptr);
	void UpdateBoneHierarchyRecursive(const Node& node, const Matrix4x4& parentMatrix, BoneMatrix* targetBoneMatrix) const;
	void UpdateNodeAnimation(const Node& node, const Matrix4x4& parentMatrix);
	void UpdateNodeAnimation(const Node& node, const Matrix4x4& parentMatrix, BoneMatrix* targetBoneMatrix);
	void DebugDrawNodeSkeleton(const Node& node, const Matrix4x4& parentMatrix, const Matrix4x4& objectWorldMatrix, Camera* camera, const Vector4& color);
	void DrawNodeRecursive(const Node& node, const std::string& targetName, bool isTargetFound);
};
} // namespace dawnEngine
