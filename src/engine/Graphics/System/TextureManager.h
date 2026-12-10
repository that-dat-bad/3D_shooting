#pragma once
#include <string>
#include <array>
#include "../../../external/DirectXTex/DirectXTex.h"
#include <wrl/client.h>
#include <d3d12.h>
#include<unordered_map>
#include "../base/Math/MyMath.h"
#include <memory>
using namespace MyMath;

namespace dawnEngine {

class SrvManager;
class DirectXCommon;

/// <summary>
/// テクスチャ管理クラス
/// </summary>
class TextureManager {
public:
	/// <summary>
	/// シングルトンインスタンスの取得
	/// </summary>
	/// <returns>インスタンスポインタ</returns>
	static TextureManager* GetInstance();

	/// <summary>
	/// デフォルトコンストラクタ
	/// </summary>
	TextureManager() = default;

	/// <summary>初期化処理</summary>
	void Initialize(DirectXCommon* dxCommon,SrvManager* srvManager);

	/// <summary>終了処理</summary>
	void Finalize();

	/// <summary>
	/// テクスチャ読み込み
	/// </summary>
	/// <param name="filePath">ファイルパス</param>
	void LoadTexture(const std::string& filePath);

	/// <summary>メモリからテクスチャ読み込み</summary>
	void LoadTextureFromMemory(const std::string& textureName, const void* data, size_t size);

	/// <summary>生ピクセルデータからテクスチャ読み込み</summary>
	void LoadTextureFromRawPixels(const std::string& textureName, uint32_t width, uint32_t height, DXGI_FORMAT format, const void* pixels);

	/// <summary>動的部分更新用の空2Dテクスチャを作成する（中間Uploadバッファは保持しない）</summary>
	uint32_t CreateDynamicTexture(
		const std::string& textureName,
		uint32_t width,
		uint32_t height,
		DXGI_FORMAT format,
		D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COPY_DEST
	);

	D3D12_GPU_DESCRIPTOR_HANDLE GetSrvHandleGPU(uint32_t textureIndex);

	SrvManager* GetSrvManager() const { return srvManager_; }

	// メタデータを取得
	const DirectX::TexMetadata& GetMetaData(const std::string& filePath);

	uint32_t GetTextureIndexByFilePath(const std::string& filePath);

	const DirectX::TexMetadata& GetMetaData(uint32_t textureIndex);

	// レンダーテクスチャを作成
	void CreateRenderTexture(const std::string& name, uint32_t width, uint32_t height, DXGI_FORMAT format, const Vector4& clearColor);

	// レンダーテクスチャの RTV ハンドルを取得
	D3D12_CPU_DESCRIPTOR_HANDLE GetRtvHandle(const std::string& name);

	// リソースを取得
	ID3D12Resource* GetResource(const std::string& name);

	// フォールバック用 1x1 白 Cubemap の SRV インデックスを取得
	uint32_t GetFallbackCubemapIndex() const { return fallbackCubemapSrvIndex_; }

	~TextureManager() = default;

private:

	static std::unique_ptr<TextureManager> sInstance_;
	TextureManager(const TextureManager&) = delete;
	TextureManager& operator=(const TextureManager&) = delete;

	struct TextureData {
		std::string filePath;
		DirectX::TexMetadata metadata{};
		Microsoft::WRL::ComPtr<ID3D12Resource> resource;
		Microsoft::WRL::ComPtr<ID3D12Resource> intermediateResource;
		uint32_t srvIndex = 0;
		D3D12_CPU_DESCRIPTOR_HANDLE srvHandleCPU{};
		D3D12_GPU_DESCRIPTOR_HANDLE srvHandleGPU{};
		// レンダーテクスチャ用
		D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle{};
		bool isRenderTexture = false;
	};
	std::unordered_map<std::string,TextureData> textureDatas_;

	DirectXCommon* dxCommon_ = nullptr;
	SrvManager* srvManager_ = nullptr;

	// レンダーテクスチャ用 RTV インデックス
	uint32_t rtvNextIndex_ = 2;

	// O(1) 高速アクセスメタデータキャッシュ
	std::array<const DirectX::TexMetadata*, 2048> metadataByIndex_{};

	uint32_t fallbackCubemapSrvIndex_ = 0;
	void CreateFallbackWhiteCubemap();
};
} // namespace dawnEngine
