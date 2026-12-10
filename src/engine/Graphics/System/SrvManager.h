#pragma once
#include <cstdint>
#include <wrl/client.h>
#include <d3d12.h>

namespace dawnEngine {
class DirectXCommon;

/// <summary>
/// SRVやUAVのデスクリプタヒープを管理するクラス
/// </summary>
class SrvManager {
public:
	/// <summary>最大SRV数</summary>
	static const uint32_t kMaxSRVCount_ = 2048;

	/// <summary>初期化処理</summary>
	void Initialize(DirectXCommon* dxCommon);
	void Finalize();
	void PreDraw();

	void SetGraphicsRootDescriptorTable(UINT RootParameterIndex, uint32_t srvIndex);
	void SetComputeRootDescriptorTable(UINT RootParameterIndex, uint32_t srvIndex);

	/// <summary>デスクリプタヒープの空きインデックスを1つ割り当てる</summary>
	uint32_t Allocate();

	//テクスチャ枚数上限チェック
	bool CanAllocate() const;

	D3D12_CPU_DESCRIPTOR_HANDLE GetCPUDescriptorHandle(uint32_t index);
	D3D12_GPU_DESCRIPTOR_HANDLE GetGPUDescriptorHandle(uint32_t index);
	uint32_t GetDescriptorSize() const { return descriptorSize_; }
	ID3D12DescriptorHeap* GetDescriptorHeap() const { return descriptorHeap_.Get(); }

	void CreateSRVforTexture2D(uint32_t srvIndex, ID3D12Resource* pResource, DXGI_FORMAT Format, UINT MipLevels);
	void CreateSRVforTextureCube(uint32_t srvIndex, ID3D12Resource* pResource, DXGI_FORMAT Format, UINT MipLevels);
	void CreateSRVforStructuredBuffer(uint32_t srvIndex, ID3D12Resource* pResource, UINT numElements, UINT structureByteStride);
	void CreateUAVforStructuredBuffer(uint32_t srvIndex, ID3D12Resource* pResource, UINT numElements, UINT structureByteStride);
private:
	DirectXCommon* dxCommon_ = nullptr;
	uint32_t descriptorSize_ = 0;
	Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> descriptorHeap_;
	//次に使用するSRVインデックス
	uint32_t useIndex_ = 0;
};

} // namespace dawnEngine
