#include "FullScreen.hlsli"

Texture2D<float32_t4> gTexture : register(t0);      // 元 HDR シーン
Texture2D<float32_t4> gBloomTexture : register(t1); // 合成済みブルーム Mip0
SamplerState gSampler : register(s0);

struct PostEffectParams {
    int32_t kernelSize;
    float intensity;
    float dirX; // ブルーム強度
    float dirY;
    float time;
    float3 colorTint;
};
ConstantBuffer<PostEffectParams> gParams : register(b0);

struct PixelShaderOutput {
    float32_t4 color : SV_TARGET0;
};

PixelShaderOutput main(VertexShaderOutput input) {
    PixelShaderOutput output;

    float32_t4 baseColor = gTexture.Sample(gSampler, input.texcoord);
    float3 bloom = gBloomTexture.Sample(gSampler, input.texcoord).rgb;
    float strength = max(gParams.dirX, 0.0f) * 0.35f;

    output.color = float32_t4(baseColor.rgb + bloom * strength, baseColor.a);
    return output;
}
