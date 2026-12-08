#include "Skybox.hlsli"

struct PixelShaderOutput {
    float32_t4 color : SV_TARGET;
};

// マテリアル情報
struct Material {
    float32_t4 color;
    int enableLighting;
    float shininess;
    float32_t2 padding;
    matrix uvTransform;
};

ConstantBuffer<Material> gMaterial : register(b0);

// Cubemapテクスチャとしてサンプリング
TextureCube<float32_t4> gTexture : register(t0);
SamplerState gSampler : register(s0);

PixelShaderOutput main(VertexShaderOutput input) {
    PixelShaderOutput output;
    
    // 3次元方向ベクトルを正規化してCubemapを直接サンプリング
    float3 dir = normalize(input.texcoord);
    float32_t4 textureColor = gTexture.Sample(gSampler, dir);
    output.color = textureColor * gMaterial.color;
    
    return output;
}
