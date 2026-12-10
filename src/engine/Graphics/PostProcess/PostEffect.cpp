#include "PostEffect.h"
#include "../System/DirectXCommon.h"
#include "../System/SrvManager.h"
#include "../System/TextureManager.h"
#include <cassert>
#include <algorithm>
#include <fstream>
#include <filesystem>
#include "../../io/json.hpp"

namespace dawnEngine {

using json = nlohmann::json;

void to_json(json& j, const ActivePostEffect& effect) {
	j = json{
		{"type", static_cast<int>(effect.type)},
		{"kernelSize", effect.kernelSize},
		{"intensity", effect.intensity},
		{"dirX", effect.dirX},
		{"dirY", effect.dirY},
		{"dissolveThreshold", effect.dissolveThreshold},
		{"dissolveEdgeWidth", effect.dissolveEdgeWidth},
		{"dissolveMaskIndex", effect.dissolveMaskIndex},
		{"colorR", effect.colorR},
		{"colorG", effect.colorG},
		{"colorB", effect.colorB}
	};
}

void from_json(const json& j, ActivePostEffect& effect) {
	effect.type = static_cast<PostEffectType>(j.value("type", 0));
	effect.kernelSize = j.value("kernelSize", 3);
	effect.intensity = j.value("intensity", 1.0f);
	effect.dirX = j.value("dirX", 0.0f);
	effect.dirY = j.value("dirY", 0.0f);
	effect.dissolveThreshold = j.value("dissolveThreshold", 0.5f);
	effect.dissolveEdgeWidth = j.value("dissolveEdgeWidth", 0.05f);
	effect.dissolveMaskIndex = j.value("dissolveMaskIndex", 0);
	effect.colorR = j.value("colorR", 1.0f);
	effect.colorG = j.value("colorG", 1.0f);
	effect.colorB = j.value("colorB", 1.0f);
}

namespace {
	constexpr uint32_t kMaxPassesPerFrame = 64;
}

std::unique_ptr<PostEffect> PostEffect::sInstance_ = nullptr;

PostEffect* PostEffect::GetInstance() {
	if (sInstance_ == nullptr) {
		sInstance_ = std::make_unique<PostEffect>();
	}
	return sInstance_.get();
}

void PostEffect::Initialize(DirectXCommon* dxCommon, SrvManager* srvManager) {
	dxCommon_ = dxCommon;
	srvManager_ = srvManager;

	CreateRootSignature();
	CreateDissolveRootSignature();
	LoadDissolveMasks();
	CreateGraphicsPipelines();
	CreateBloomResources();

	size_t cbAlignedSize = (sizeof(PostEffectParams) + 0xff) & ~0xff;
	postEffectParamsBuffer_ = dxCommon_->CreateBufferResource(cbAlignedSize * kMaxPassesPerFrame * DirectXCommon::kSwapChainBufferCount_);
	HRESULT hr = postEffectParamsBuffer_->Map(0, nullptr, reinterpret_cast<void**>(&mappedPostEffectParams_));
	assert(SUCCEEDED(hr));
}

void PostEffect::Finalize() {
	sInstance_.reset();
}

void PostEffect::CreateRootSignature() {
	// ルートシグネチャ: t0 にテクスチャ、s0 にサンプラー
	D3D12_DESCRIPTOR_RANGE descriptorRange[1] = {};
	descriptorRange[0].BaseShaderRegister = 0;
	descriptorRange[0].NumDescriptors = 1;
	descriptorRange[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	descriptorRange[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

	D3D12_ROOT_PARAMETER rootParameters[2] = {};
	rootParameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[0].DescriptorTable.pDescriptorRanges = descriptorRange;
	rootParameters[0].DescriptorTable.NumDescriptorRanges = 1;

	rootParameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[1].Descriptor.ShaderRegister = 0;

	D3D12_STATIC_SAMPLER_DESC staticSamplers[1] = {};
	staticSamplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
	staticSamplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
	staticSamplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
	staticSamplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
	staticSamplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
	staticSamplers[0].MaxLOD = D3D12_FLOAT32_MAX;
	staticSamplers[0].ShaderRegister = 0;
	staticSamplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

	D3D12_ROOT_SIGNATURE_DESC desc{};
	desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
	desc.pParameters = rootParameters;
	desc.NumParameters = _countof(rootParameters);
	desc.pStaticSamplers = staticSamplers;
	desc.NumStaticSamplers = _countof(staticSamplers);

	Microsoft::WRL::ComPtr<ID3DBlob> signatureBlob;
	Microsoft::WRL::ComPtr<ID3DBlob> errorBlob;
	HRESULT hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errorBlob);
	assert(SUCCEEDED(hr));

	hr = dxCommon_->GetDevice()->CreateRootSignature(
		0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(),
		IID_PPV_ARGS(&rootSignature_));
	assert(SUCCEEDED(hr));
}

void PostEffect::CreateDissolveRootSignature() {
	D3D12_DESCRIPTOR_RANGE descriptorRange0[1] = {};
	descriptorRange0[0].BaseShaderRegister = 0;
	descriptorRange0[0].NumDescriptors = 1;
	descriptorRange0[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	descriptorRange0[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

	D3D12_DESCRIPTOR_RANGE descriptorRange1[1] = {};
	descriptorRange1[0].BaseShaderRegister = 1;
	descriptorRange1[0].NumDescriptors = 1;
	descriptorRange1[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	descriptorRange1[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

	D3D12_ROOT_PARAMETER rootParameters[3] = {};
	rootParameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[0].DescriptorTable.pDescriptorRanges = descriptorRange0;
	rootParameters[0].DescriptorTable.NumDescriptorRanges = 1;
	rootParameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[1].Descriptor.ShaderRegister = 0;
	rootParameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
	rootParameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
	rootParameters[2].DescriptorTable.pDescriptorRanges = descriptorRange1;
	rootParameters[2].DescriptorTable.NumDescriptorRanges = 1;

	D3D12_STATIC_SAMPLER_DESC staticSamplers[1] = {};
	staticSamplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
	staticSamplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
	staticSamplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
	staticSamplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
	staticSamplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
	staticSamplers[0].MaxLOD = D3D12_FLOAT32_MAX;
	staticSamplers[0].ShaderRegister = 0;
	staticSamplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

	D3D12_ROOT_SIGNATURE_DESC desc{};
	desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
	desc.pParameters = rootParameters;
	desc.NumParameters = _countof(rootParameters);
	desc.pStaticSamplers = staticSamplers;
	desc.NumStaticSamplers = _countof(staticSamplers);

	Microsoft::WRL::ComPtr<ID3DBlob> signatureBlob;
	Microsoft::WRL::ComPtr<ID3DBlob> errorBlob;
	HRESULT hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &signatureBlob, &errorBlob);
	assert(SUCCEEDED(hr));

	hr = dxCommon_->GetDevice()->CreateRootSignature(
		0, signatureBlob->GetBufferPointer(), signatureBlob->GetBufferSize(),
		IID_PPV_ARGS(&dissolveRootSignature_));
	assert(SUCCEEDED(hr));
}

void PostEffect::LoadDissolveMasks() {
	// ノイズマスクテクスチャを読み込み
	const std::string maskPaths[] = {
		"assets/masks/noise0.png",
		"assets/masks/noise1.png",
	};
	for (const auto& path : maskPaths) {
		TextureManager::GetInstance()->LoadTexture(path);
		uint32_t srvIndex = TextureManager::GetInstance()->GetTextureIndexByFilePath(path);
		dissolveMaskSrvIndices_.push_back(srvIndex);
	}
}

void PostEffect::CreateGraphicsPipelines() {
	Microsoft::WRL::ComPtr<IDxcBlob> vsBlob = dxCommon_->CompileShader(L"./assets/shaders/FullScreen.VS.hlsl", L"vs_6_0");

	// ピクセルシェーダーのコンパイル
	Microsoft::WRL::ComPtr<IDxcBlob> psNone = dxCommon_->CompileShader(L"./assets/shaders/CopyImage.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psColorTint = dxCommon_->CompileShader(L"./assets/shaders/ColorTint.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psVignette = dxCommon_->CompileShader(L"./assets/shaders/Vignette.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psBoxFilter = dxCommon_->CompileShader(L"./assets/shaders/BoxFilter.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psGaussBlur = dxCommon_->CompileShader(L"./assets/shaders/GaussBlur.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psKawaseBlur = dxCommon_->CompileShader(L"./assets/shaders/KawaseBlur.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psRadialBlur = dxCommon_->CompileShader(L"./assets/shaders/RadialBlur.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psDissolve = dxCommon_->CompileShader(L"./assets/shaders/Dissolve.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psRandom = dxCommon_->CompileShader(L"./assets/shaders/Random.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psScanLine = dxCommon_->CompileShader(L"./assets/shaders/ScanLine.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psLightAmp = dxCommon_->CompileShader(L"./assets/shaders/LightAmp.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psLensDistortion = dxCommon_->CompileShader(L"./assets/shaders/LensDistortion.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psChromaticAberration = dxCommon_->CompileShader(L"./assets/shaders/ChromaticAberration.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psBloom = dxCommon_->CompileShader(L"./assets/shaders/Bloom.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psColorIsolation = dxCommon_->CompileShader(L"./assets/shaders/ColorIsolation.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psLuminanceOutline = dxCommon_->CompileShader(L"./assets/shaders/LuminanceBasedOutline.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psDepthOutline = dxCommon_->CompileShader(L"./assets/shaders/DepthBasedOutline.PS.hlsl", L"ps_6_0");

	Microsoft::WRL::ComPtr<IDxcBlob> pixelShaders[static_cast<size_t>(PostEffectType::kCountOfPostEffects)];
	pixelShaders[static_cast<size_t>(PostEffectType::kNone)] = psNone;
	pixelShaders[static_cast<size_t>(PostEffectType::kColorTint)] = psColorTint;
	pixelShaders[static_cast<size_t>(PostEffectType::kVignette)] = psVignette;
	pixelShaders[static_cast<size_t>(PostEffectType::kBoxFilter)] = psBoxFilter;
	pixelShaders[static_cast<size_t>(PostEffectType::kGaussBlur)] = psGaussBlur;
	pixelShaders[static_cast<size_t>(PostEffectType::kKawaseBlur)] = psKawaseBlur;
	pixelShaders[static_cast<size_t>(PostEffectType::kRadialBlur)] = psRadialBlur;
	pixelShaders[static_cast<size_t>(PostEffectType::kDissolve)] = psDissolve;
	pixelShaders[static_cast<size_t>(PostEffectType::kRandom)] = psRandom;
	pixelShaders[static_cast<size_t>(PostEffectType::kScanLine)] = psScanLine;
	pixelShaders[static_cast<size_t>(PostEffectType::kLightAmp)] = psLightAmp;
	pixelShaders[static_cast<size_t>(PostEffectType::kLensDistortion)] = psLensDistortion;
	pixelShaders[static_cast<size_t>(PostEffectType::kChromaticAberration)] = psChromaticAberration;
	pixelShaders[static_cast<size_t>(PostEffectType::kBloom)] = psBloom;
	pixelShaders[static_cast<size_t>(PostEffectType::kColorIsolation)] = psColorIsolation;
	pixelShaders[static_cast<size_t>(PostEffectType::kLuminanceOutline)] = psLuminanceOutline;
	pixelShaders[static_cast<size_t>(PostEffectType::kDepthOutline)] = psDepthOutline;

	D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
	psoDesc.pRootSignature = rootSignature_.Get();

	// フルスクリーン三角形: 頂点入力なし
	psoDesc.InputLayout = { nullptr, 0 };

	psoDesc.VS = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };

	// ラスタライザ
	D3D12_RASTERIZER_DESC rasterizer{};
	rasterizer.CullMode = D3D12_CULL_MODE_NONE;
	rasterizer.FillMode = D3D12_FILL_MODE_SOLID;
	psoDesc.RasterizerState = rasterizer;

	// ブレンド
	D3D12_BLEND_DESC blendDesc{};
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
	psoDesc.BlendState = blendDesc;

	// 深度なし
	D3D12_DEPTH_STENCIL_DESC depthStencil{};
	depthStencil.DepthEnable = false;
	psoDesc.DepthStencilState = depthStencil;

	psoDesc.NumRenderTargets = 1;
	psoDesc.RTVFormats[0] = dxCommon_->GetSceneRTVFormat();
	psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	psoDesc.SampleDesc.Count = 1;
	psoDesc.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;

	// 各エフェクト用の PSO を生成 (HDR RenderTexture 出力)
	for (size_t i = 0; i < static_cast<size_t>(PostEffectType::kCountOfPostEffects); ++i) {
		if (i == static_cast<size_t>(PostEffectType::kDissolve)) { continue; }
		psoDesc.PS = { pixelShaders[i]->GetBufferPointer(), pixelShaders[i]->GetBufferSize() };
		HRESULT hr = dxCommon_->GetDevice()->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&pipelineStates_[i]));
		assert(SUCCEEDED(hr));
	}

	psoDesc.pRootSignature = dissolveRootSignature_.Get();
	psoDesc.PS = { psDissolve->GetBufferPointer(), psDissolve->GetBufferSize() };
	HRESULT hrDissolve = dxCommon_->GetDevice()->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dissolvePSO_));
	assert(SUCCEEDED(hrDissolve));

	// マルチパス HDR ブルーム用 PSO 群
	Microsoft::WRL::ComPtr<IDxcBlob> psBloomPrefilter = dxCommon_->CompileShader(L"./assets/shaders/BloomPrefilter.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psBloomDownsample = dxCommon_->CompileShader(L"./assets/shaders/BloomDownsample.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psBloomUpsample = dxCommon_->CompileShader(L"./assets/shaders/BloomUpsample.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psBloomComposite = dxCommon_->CompileShader(L"./assets/shaders/BloomComposite.PS.hlsl", L"ps_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> psToneMapping = dxCommon_->CompileShader(L"./assets/shaders/ToneMapping.PS.hlsl", L"ps_6_0");

	// Prefilter / Downsample (通常上書き, HDR RT)
	psoDesc.pRootSignature = rootSignature_.Get();
	psoDesc.RTVFormats[0] = dxCommon_->GetSceneRTVFormat();
	psoDesc.BlendState = blendDesc;
	psoDesc.PS = { psBloomPrefilter->GetBufferPointer(), psBloomPrefilter->GetBufferSize() };
	HRESULT hrBloom = dxCommon_->GetDevice()->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&bloomPrefilterPSO_));
	assert(SUCCEEDED(hrBloom));

	psoDesc.PS = { psBloomDownsample->GetBufferPointer(), psBloomDownsample->GetBufferSize() };
	hrBloom = dxCommon_->GetDevice()->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&bloomDownsamplePSO_));
	assert(SUCCEEDED(hrBloom));

	// Upsample (加算ブレンド, HDR RT)
	D3D12_BLEND_DESC addBlendDesc{};
	addBlendDesc.RenderTarget[0].BlendEnable = TRUE;
	addBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
	addBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
	addBlendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
	addBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
	addBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
	addBlendDesc.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
	addBlendDesc.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
	psoDesc.BlendState = addBlendDesc;
	psoDesc.PS = { psBloomUpsample->GetBufferPointer(), psBloomUpsample->GetBufferSize() };
	hrBloom = dxCommon_->GetDevice()->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&bloomUpsamplePSO_));
	assert(SUCCEEDED(hrBloom));

	// Composite (t0: シーン, t1: ブルーム Mip0, HDR RT)
	psoDesc.pRootSignature = dissolveRootSignature_.Get();
	psoDesc.BlendState = blendDesc;
	psoDesc.PS = { psBloomComposite->GetBufferPointer(), psBloomComposite->GetBufferSize() };
	hrBloom = dxCommon_->GetDevice()->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&bloomCompositePSO_));
	assert(SUCCEEDED(hrBloom));

	// 最終 ACES トーンマッピング (R8G8B8A8_UNORM_SRGB バックバッファ出力)
	psoDesc.pRootSignature = rootSignature_.Get();
	psoDesc.RTVFormats[0] = dxCommon_->GetRTVFormat();
	psoDesc.BlendState = blendDesc;
	psoDesc.PS = { psToneMapping->GetBufferPointer(), psToneMapping->GetBufferSize() };
	HRESULT hrTone = dxCommon_->GetDevice()->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&toneMappingPSO_));
	assert(SUCCEEDED(hrTone));
}

void PostEffect::CreateBloomResources() {
	D3D12_VIEWPORT vp = dxCommon_->GetViewport();
	uint32_t baseWidth = (std::max)(1u, static_cast<uint32_t>(vp.Width));
	uint32_t baseHeight = (std::max)(1u, static_cast<uint32_t>(vp.Height));

	bloomRtvHeap_ = dxCommon_->CreateDescriptorHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kBloomMipCount, false);
	uint32_t rtvStep = dxCommon_->GetDevice()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	DXGI_FORMAT hdrFormat = dxCommon_->GetSceneRTVFormat();

	D3D12_RENDER_TARGET_VIEW_DESC rtvDesc{};
	rtvDesc.Format = hdrFormat;
	rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
	srvDesc.Format = hdrFormat;
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	srvDesc.Texture2D.MipLevels = 1;

	for (uint32_t i = 0; i < kBloomMipCount; ++i) {
		uint32_t mipW = (std::max)(1u, baseWidth >> (i + 1));
		uint32_t mipH = (std::max)(1u, baseHeight >> (i + 1));

		bloomMips_[i].width = mipW;
		bloomMips_[i].height = mipH;
		bloomMips_[i].resource = dxCommon_->CreateRenderTextureResource(
			dxCommon_->GetDevice(), mipW, mipH, hdrFormat, { 0.0f, 0.0f, 0.0f, 1.0f });
		bloomMips_[i].rtvHandle = DirectXCommon::GetCPUDescriptorHandle(bloomRtvHeap_.Get(), rtvStep, i);
		dxCommon_->GetDevice()->CreateRenderTargetView(bloomMips_[i].resource.Get(), &rtvDesc, bloomMips_[i].rtvHandle);

		bloomMips_[i].srvIndex = srvManager_->Allocate();
		dxCommon_->GetDevice()->CreateShaderResourceView(
			bloomMips_[i].resource.Get(), &srvDesc, srvManager_->GetCPUDescriptorHandle(bloomMips_[i].srvIndex));
	}
}

void PostEffect::Draw(ID3D12Resource* renderTextureResource, uint32_t renderTextureSrvIndex) {
	(void)renderTextureResource;
	(void)renderTextureSrvIndex;

	ID3D12GraphicsCommandList* commandList = dxCommon_->GetCommandList();
	time_ += 0.016f;

	D3D12_VIEWPORT viewport = dxCommon_->GetViewport();
	commandList->RSSetViewports(1, &viewport);

	D3D12_RECT scissor = dxCommon_->GetScissorRect();
	commandList->RSSetScissorRects(1, &scissor);

	commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

	ID3D12DescriptorHeap* heaps[] = { srvManager_->GetDescriptorHeap() };
	commandList->SetDescriptorHeaps(1, heaps);

	uint32_t currentSrcIndex = 0;
	uint32_t passIndex = 0;

	if (activeEffects_.empty()) {
		// 後方互換モード（すべて HDR RT 間で実行し、最後にトーンマッピングでバックバッファへ出力）
		if (currentEffect_ != PostEffectType::kNone) {
			ActivePostEffect legacyEffect;
			legacyEffect.type = currentEffect_;
			legacyEffect.kernelSize = kernelSize_;
			legacyEffect.intensity = intensity_;
			legacyEffect.dirX = dirX_;
			legacyEffect.dirY = dirY_;
			legacyEffect.colorR = colorR_;
			legacyEffect.colorG = colorG_;
			legacyEffect.colorB = colorB_;

			if (legacyEffect.type == PostEffectType::kBloom) {
				DrawBloomPass(commandList, legacyEffect, 0, 1, passIndex);
				currentSrcIndex = 1;
			} else if (legacyEffect.type == PostEffectType::kGaussBlur) {
				DrawSinglePass(commandList, legacyEffect, 0, 1, false, passIndex++, 1.0f, 0.0f);
				DrawSinglePass(commandList, legacyEffect, 1, 0, false, passIndex++, 0.0f, 1.0f);
				currentSrcIndex = 0;
			} else if (legacyEffect.type == PostEffectType::kKawaseBlur) {
				int passes = legacyEffect.kernelSize;
				if (passes < 1) passes = 1;
				if (passes > 10) passes = 10;
				uint32_t tempSrc = 0;
				uint32_t tempDst = 1;
				for (int j = 0; j < passes; ++j) {
					float kawaseOffset = (float)j + 0.5f;
					DrawSinglePass(commandList, legacyEffect, tempSrc, tempDst, false, passIndex++, 0.0f, 0.0f, kawaseOffset);
					std::swap(tempSrc, tempDst);
				}
				currentSrcIndex = tempSrc;
			} else {
				DrawSinglePass(commandList, legacyEffect, 0, 1, false, passIndex++);
				currentSrcIndex = 1;
			}
		}

		DrawToneMappingPass(commandList, currentSrcIndex, passIndex);
		return;
	}

	for (size_t i = 0; i < activeEffects_.size(); ++i) {
		const ActivePostEffect& effect = activeEffects_[i];
		uint32_t dstIndex = 1 - currentSrcIndex;

		if (effect.type == PostEffectType::kBloom) {
			DrawBloomPass(commandList, effect, currentSrcIndex, dstIndex, passIndex);
			currentSrcIndex = dstIndex;
		} else if (effect.type == PostEffectType::kGaussBlur) {
			DrawSinglePass(commandList, effect, currentSrcIndex, dstIndex, false, passIndex++, 1.0f, 0.0f);
			DrawSinglePass(commandList, effect, dstIndex, currentSrcIndex, false, passIndex++, 0.0f, 1.0f);
		} else if (effect.type == PostEffectType::kKawaseBlur) {
			int passes = effect.kernelSize;
			if (passes < 1) passes = 1;
			if (passes > 10) passes = 10;
			uint32_t tempSrc = currentSrcIndex;
			uint32_t tempDst = dstIndex;
			for (int j = 0; j < passes; ++j) {
				float kawaseOffset = (float)j + 0.5f;
				DrawSinglePass(commandList, effect, tempSrc, tempDst, false, passIndex++, 0.0f, 0.0f, kawaseOffset);
				std::swap(tempSrc, tempDst);
			}
			currentSrcIndex = tempSrc;
		} else if (effect.type != PostEffectType::kNone) {
			DrawSinglePass(commandList, effect, currentSrcIndex, dstIndex, false, passIndex++);
			currentSrcIndex = dstIndex;
		}
	}

	// 最終出力：ACES Filmic トーンマッピングを掛けてバックバッファへ書き出す
	DrawToneMappingPass(commandList, currentSrcIndex, passIndex);
}

void PostEffect::DrawBloomPass(ID3D12GraphicsCommandList* commandList, const ActivePostEffect& effect, uint32_t srcIndex, uint32_t dstIndex, uint32_t& passIndex) {
	const size_t cbAlignedSize = (sizeof(PostEffectParams) + 0xff) & ~0xff;
	const uint32_t clampedPass = (passIndex >= kMaxPassesPerFrame) ? (kMaxPassesPerFrame - 1) : passIndex;
	const size_t slot = static_cast<size_t>(dxCommon_->GetCurrentFrameIndex()) * kMaxPassesPerFrame + clampedPass;
	const size_t offset = cbAlignedSize * slot;
	++passIndex;

	PostEffectParams* param = reinterpret_cast<PostEffectParams*>(reinterpret_cast<uint8_t*>(mappedPostEffectParams_) + offset);
	param->kernelSize = effect.kernelSize;
	param->intensity = effect.intensity;
	param->dirX = effect.dirX;
	param->dirY = effect.dirY;
	param->time = time_;
	param->colorR = effect.colorR;
	param->colorG = effect.colorG;
	param->colorB = effect.colorB;
	const D3D12_GPU_VIRTUAL_ADDRESS cbGpuAddr = postEffectParamsBuffer_->GetGPUVirtualAddress() + offset;

	auto transition = [&](ID3D12Resource* res, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
		D3D12_RESOURCE_BARRIER barrier{};
		barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		barrier.Transition.pResource = res;
		barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		barrier.Transition.StateBefore = before;
		barrier.Transition.StateAfter = after;
		commandList->ResourceBarrier(1, &barrier);
	};

	auto setMipViewport = [&](const BloomMip& mip) {
		D3D12_VIEWPORT vp{};
		vp.TopLeftX = 0.0f;
		vp.TopLeftY = 0.0f;
		vp.Width = static_cast<float>(mip.width);
		vp.Height = static_cast<float>(mip.height);
		vp.MinDepth = 0.0f;
		vp.MaxDepth = 1.0f;
		D3D12_RECT sc{ 0, 0, static_cast<LONG>(mip.width), static_cast<LONG>(mip.height) };
		commandList->RSSetViewports(1, &vp);
		commandList->RSSetScissorRects(1, &sc);
	};

	// 1. Prefilter: シーン -> Mip[0]
	commandList->SetGraphicsRootSignature(rootSignature_.Get());
	commandList->SetPipelineState(bloomPrefilterPSO_.Get());
	transition(bloomMips_[0].resource.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
	setMipViewport(bloomMips_[0]);
	commandList->OMSetRenderTargets(1, &bloomMips_[0].rtvHandle, false, nullptr);
	commandList->SetGraphicsRootDescriptorTable(0, srvManager_->GetGPUDescriptorHandle(dxCommon_->GetRenderTextureSrvIndex(srcIndex)));
	commandList->SetGraphicsRootConstantBufferView(1, cbGpuAddr);
	commandList->DrawInstanced(3, 1, 0, 0);
	transition(bloomMips_[0].resource.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

	// 2. Downsample: Mip[i-1] -> Mip[i]
	commandList->SetPipelineState(bloomDownsamplePSO_.Get());
	for (uint32_t i = 1; i < kBloomMipCount; ++i) {
		transition(bloomMips_[i].resource.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
		setMipViewport(bloomMips_[i]);
		commandList->OMSetRenderTargets(1, &bloomMips_[i].rtvHandle, false, nullptr);
		commandList->SetGraphicsRootDescriptorTable(0, srvManager_->GetGPUDescriptorHandle(bloomMips_[i - 1].srvIndex));
		commandList->SetGraphicsRootConstantBufferView(1, cbGpuAddr);
		commandList->DrawInstanced(3, 1, 0, 0);
		transition(bloomMips_[i].resource.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	}

	// 3. Upsample (Additive): Mip[i+1] -> Mip[i]
	commandList->SetPipelineState(bloomUpsamplePSO_.Get());
	for (int i = static_cast<int>(kBloomMipCount) - 2; i >= 0; --i) {
		BloomMip& dstMip = bloomMips_[i];
		const BloomMip& srcMip = bloomMips_[i + 1];
		transition(dstMip.resource.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
		setMipViewport(dstMip);
		commandList->OMSetRenderTargets(1, &dstMip.rtvHandle, false, nullptr);
		commandList->SetGraphicsRootDescriptorTable(0, srvManager_->GetGPUDescriptorHandle(srcMip.srvIndex));
		commandList->SetGraphicsRootConstantBufferView(1, cbGpuAddr);
		commandList->DrawInstanced(3, 1, 0, 0);
		transition(dstMip.resource.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	}

	// 4. Composite: フル解像度ビューポート復元後、元シーン(t0) + Mip[0](t1) -> dstIndex
	D3D12_VIEWPORT fullVp = dxCommon_->GetViewport();
	D3D12_RECT fullSc = dxCommon_->GetScissorRect();
	commandList->RSSetViewports(1, &fullVp);
	commandList->RSSetScissorRects(1, &fullSc);

	commandList->SetGraphicsRootSignature(dissolveRootSignature_.Get());
	commandList->SetPipelineState(bloomCompositePSO_.Get());
	transition(dxCommon_->GetRenderTexture(dstIndex), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
	D3D12_CPU_DESCRIPTOR_HANDLE dstRtv = dxCommon_->GetRenderTextureRTVHandle(dstIndex);
	commandList->OMSetRenderTargets(1, &dstRtv, false, nullptr);
	commandList->SetGraphicsRootDescriptorTable(0, srvManager_->GetGPUDescriptorHandle(dxCommon_->GetRenderTextureSrvIndex(srcIndex)));
	commandList->SetGraphicsRootConstantBufferView(1, cbGpuAddr);
	commandList->SetGraphicsRootDescriptorTable(2, srvManager_->GetGPUDescriptorHandle(bloomMips_[0].srvIndex));
	commandList->DrawInstanced(3, 1, 0, 0);
	transition(dxCommon_->GetRenderTexture(dstIndex), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

void PostEffect::DrawToneMappingPass(ID3D12GraphicsCommandList* commandList, uint32_t srcIndex, uint32_t& passIndex) {
	D3D12_VIEWPORT fullVp = dxCommon_->GetViewport();
	D3D12_RECT fullSc = dxCommon_->GetScissorRect();
	commandList->RSSetViewports(1, &fullVp);
	commandList->RSSetScissorRects(1, &fullSc);

	commandList->SetGraphicsRootSignature(rootSignature_.Get());
	commandList->SetPipelineState(toneMappingPSO_.Get());

	D3D12_CPU_DESCRIPTOR_HANDLE destRtv = dxCommon_->GetCurrentRTVHandle();
	commandList->OMSetRenderTargets(1, &destRtv, false, nullptr);

	uint32_t srvIndex = dxCommon_->GetRenderTextureSrvIndex(srcIndex);
	commandList->SetGraphicsRootDescriptorTable(0, srvManager_->GetGPUDescriptorHandle(srvIndex));

	const size_t cbAlignedSize = (sizeof(PostEffectParams) + 0xff) & ~0xff;
	const uint32_t clampedPass = (passIndex >= kMaxPassesPerFrame) ? (kMaxPassesPerFrame - 1) : passIndex;
	const size_t slot = static_cast<size_t>(dxCommon_->GetCurrentFrameIndex()) * kMaxPassesPerFrame + clampedPass;
	const size_t offset = cbAlignedSize * slot;
	++passIndex;

	PostEffectParams* param = reinterpret_cast<PostEffectParams*>(reinterpret_cast<uint8_t*>(mappedPostEffectParams_) + offset);
	param->kernelSize = toneMappingEnabled_ ? 1 : 0;
	param->intensity = exposure_;
	param->dirX = 0.0f;
	param->dirY = 0.0f;
	param->time = time_;
	param->colorR = 1.0f;
	param->colorG = 1.0f;
	param->colorB = 1.0f;

	commandList->SetGraphicsRootConstantBufferView(1, postEffectParamsBuffer_->GetGPUVirtualAddress() + offset);
	commandList->DrawInstanced(3, 1, 0, 0);
}

void PostEffect::DrawSinglePass(ID3D12GraphicsCommandList* commandList, const ActivePostEffect& effect, uint32_t srcIndex, uint32_t dstIndex, bool isOutputToBackBuffer, uint32_t passIndex, float customDirX, float customDirY, float customIntensity) {
	size_t cbAlignedSize = (sizeof(PostEffectParams) + 0xff) & ~0xff;
	size_t effectIndex = static_cast<size_t>(effect.type);

	if (effect.type == PostEffectType::kDissolve) {
		commandList->SetGraphicsRootSignature(dissolveRootSignature_.Get());
		commandList->SetPipelineState(dissolvePSO_.Get());
	} else {
		commandList->SetGraphicsRootSignature(rootSignature_.Get());
		commandList->SetPipelineState(pipelineStates_[effectIndex].Get());
	}

	// Set Render Target
	if (!isOutputToBackBuffer) {
		D3D12_RESOURCE_BARRIER barrierRT = {};
		barrierRT.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		barrierRT.Transition.pResource = dxCommon_->GetRenderTexture(dstIndex);
		barrierRT.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		barrierRT.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		barrierRT.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
		commandList->ResourceBarrier(1, &barrierRT);

		D3D12_CPU_DESCRIPTOR_HANDLE rtv = dxCommon_->GetRenderTextureRTVHandle(dstIndex);
		commandList->OMSetRenderTargets(1, &rtv, false, nullptr);
	} else {
		D3D12_CPU_DESCRIPTOR_HANDLE destRtv = dxCommon_->GetCurrentRTVHandle();
		commandList->OMSetRenderTargets(1, &destRtv, false, nullptr);
	}

	// Set SRV Input
	uint32_t srvIndex = dxCommon_->GetRenderTextureSrvIndex(srcIndex);
	commandList->SetGraphicsRootDescriptorTable(0, srvManager_->GetGPUDescriptorHandle(srvIndex));

	// Set Parameters
	const uint32_t clampedPass = (passIndex >= kMaxPassesPerFrame) ? (kMaxPassesPerFrame - 1) : passIndex;
	const size_t slot = static_cast<size_t>(dxCommon_->GetCurrentFrameIndex()) * kMaxPassesPerFrame + clampedPass;
	const size_t offset = cbAlignedSize * slot;
	PostEffectParams* param = reinterpret_cast<PostEffectParams*>(reinterpret_cast<uint8_t*>(mappedPostEffectParams_) + offset);
	
	param->time = time_;
	param->colorR = effect.colorR;
	param->colorG = effect.colorG;
	param->colorB = effect.colorB;

	if (effect.type == PostEffectType::kDissolve) {
		param->kernelSize = 0;
		param->intensity = effect.dissolveThreshold;
		param->dirX = effect.dissolveEdgeWidth;
		param->dirY = 0.0f;
		commandList->SetGraphicsRootConstantBufferView(1, postEffectParamsBuffer_->GetGPUVirtualAddress() + offset);

		int maskIdx = effect.dissolveMaskIndex;
		if (maskIdx < 0 || maskIdx >= static_cast<int>(dissolveMaskSrvIndices_.size())) maskIdx = 0;
		if (dissolveMaskSrvIndices_.size() > 0) {
			commandList->SetGraphicsRootDescriptorTable(2, srvManager_->GetGPUDescriptorHandle(dissolveMaskSrvIndices_[maskIdx]));
		}
	} else {
		param->kernelSize = effect.kernelSize;
		param->intensity = (customIntensity >= 0.0f) ? customIntensity : effect.intensity;
		param->dirX = (customDirX != -999999.0f) ? customDirX : effect.dirX;
		param->dirY = (customDirY != -999999.0f) ? customDirY : effect.dirY;
		commandList->SetGraphicsRootConstantBufferView(1, postEffectParamsBuffer_->GetGPUVirtualAddress() + offset);
	}

	commandList->DrawInstanced(3, 1, 0, 0);

	// Revert Render Target back to SRV if not last pass
	if (!isOutputToBackBuffer) {
		D3D12_RESOURCE_BARRIER barrierSRV = {};
		barrierSRV.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		barrierSRV.Transition.pResource = dxCommon_->GetRenderTexture(dstIndex);
		barrierSRV.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		barrierSRV.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
		barrierSRV.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		commandList->ResourceBarrier(1, &barrierSRV);
	}
}

void PostEffect::ApplyBuiltInPreset(const std::string& presetName) {
	activeEffects_.clear();
	if (presetName == "NVD (Night Vision)") {
		ActivePostEffect amp;
		amp.type = PostEffectType::kLightAmp;
		amp.intensity = 4.0f;
		amp.colorR = 0.15f;
		amp.colorG = 1.0f;
		amp.colorB = 0.3f;
		activeEffects_.push_back(amp);

		ActivePostEffect bloom;
		bloom.type = PostEffectType::kBloom;
		bloom.intensity = 4.5f;
		bloom.dirX = 2.0f;
		bloom.dirY = 0.5f; // 輝度閾値を低めにして空などの広範囲を鮮烈に発光させる
		activeEffects_.push_back(bloom);

		ActivePostEffect noise;
		noise.type = PostEffectType::kRandom;
		noise.intensity = 0.10f;
		activeEffects_.push_back(noise);

		ActivePostEffect scan;
		scan.type = PostEffectType::kScanLine;
		scan.kernelSize = 0;
		scan.intensity = 0.15f;
		scan.dirX = 600.0f;
		scan.dirY = 5.0f;
		activeEffects_.push_back(scan);

		ActivePostEffect ab;
		ab.type = PostEffectType::kChromaticAberration;
		ab.intensity = 0.015f;
		activeEffects_.push_back(ab);

		ActivePostEffect dist;
		dist.type = PostEffectType::kLensDistortion;
		dist.intensity = 0.18f;
		activeEffects_.push_back(dist);

		ActivePostEffect vig;
		vig.type = PostEffectType::kVignette;
		vig.intensity = 3.5f;
		activeEffects_.push_back(vig);
	}
	else if (presetName == "VHS Retro") {
		ActivePostEffect tint;
		tint.type = PostEffectType::kColorTint;
		tint.colorR = 1.0f;
		tint.colorG = 0.92f;
		tint.colorB = 0.82f;
		activeEffects_.push_back(tint);

		ActivePostEffect noise;
		noise.type = PostEffectType::kRandom;
		noise.intensity = 0.1f;
		activeEffects_.push_back(noise);

		ActivePostEffect scan;
		scan.type = PostEffectType::kScanLine;
		scan.kernelSize = 0;
		scan.intensity = 0.12f;
		scan.dirX = 400.0f;
		scan.dirY = 2.0f;
		activeEffects_.push_back(scan);

		ActivePostEffect ab;
		ab.type = PostEffectType::kChromaticAberration;
		ab.intensity = 0.02f;
		activeEffects_.push_back(ab);

		ActivePostEffect vig;
		vig.type = PostEffectType::kVignette;
		vig.intensity = 1.2f;
		activeEffects_.push_back(vig);
	}
	else if (presetName == "Cinematic Bloom") {
		ActivePostEffect bloom;
		bloom.type = PostEffectType::kBloom;
		bloom.intensity = 4.0f;
		bloom.dirX = 2.0f;
		bloom.dirY = 0.7f;
		activeEffects_.push_back(bloom);

		ActivePostEffect vig;
		vig.type = PostEffectType::kVignette;
		vig.intensity = 1.0f;
		activeEffects_.push_back(vig);
	}
	else if (presetName == "Digital Glitch") {
		ActivePostEffect noise;
		noise.type = PostEffectType::kRandom;
		noise.intensity = 0.25f;
		activeEffects_.push_back(noise);

		ActivePostEffect ab;
		ab.type = PostEffectType::kChromaticAberration;
		ab.intensity = 0.04f;
		activeEffects_.push_back(ab);

		ActivePostEffect scan;
		scan.type = PostEffectType::kScanLine;
		scan.kernelSize = 0;
		scan.intensity = 0.25f;
		scan.dirX = 800.0f;
		scan.dirY = -10.0f;
		activeEffects_.push_back(scan);

		ActivePostEffect dist;
		dist.type = PostEffectType::kLensDistortion;
		dist.intensity = 0.1f;
		activeEffects_.push_back(dist);
	}
	else if (presetName == "Color Isolation (Red Focus)") {
		ActivePostEffect iso;
		iso.type = PostEffectType::kColorIsolation;
		iso.colorR = 0.9f;
		iso.colorG = 0.1f;
		iso.colorB = 0.1f;
		iso.intensity = 0.45f; // Tolerance
		iso.dirX = 0.15f;      // Smoothness
		iso.dirY = 1.0f;       // Desaturation
		activeEffects_.push_back(iso);
	}
}

bool PostEffect::SavePreset(const std::string& presetName) {
	try {
		std::filesystem::create_directories("assets/presets");
		std::string filepath = "assets/presets/" + presetName + ".json";
		std::ofstream file(filepath);
		if (!file.is_open()) return false;

		json j = activeEffects_;
		file << j.dump(4);
		return true;
	}
	catch (...) {
		return false;
	}
}

bool PostEffect::LoadPreset(const std::string& presetName) {
	try {
		std::string filepath = "assets/presets/" + presetName + ".json";
		std::ifstream file(filepath);
		if (!file.is_open()) return false;

		json j;
		file >> j;
		activeEffects_ = j.get<std::vector<ActivePostEffect>>();
		return true;
	}
	catch (...) {
		return false;
	}
}
} // namespace dawnEngine
