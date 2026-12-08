#include "FullScreen.hlsli"

Texture2D<float32_t4> gTexture : register(t0);
SamplerState gSampler : register(s0);

struct PostEffectParams {
    int32_t kernelSize;
    float intensity; // 広がり半径スケール
    float dirX;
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

    uint w = 1280;
    uint h = 720;
    gTexture.GetDimensions(w, h);
    float2 texelSize = 1.0f / max(float2(w, h), float2(1.0f, 1.0f));
    float radius = clamp(gParams.intensity * 0.5f, 0.5f, 2.5f);
    float x = texelSize.x * radius;
    float y = texelSize.y * radius;
    float2 uv = input.texcoord;

    // 3x3 テントフィルタ (1,2,1 / 2,4,2 / 1,2,1) / 16
    float3 a = gTexture.Sample(gSampler, uv + float2(-x,  y)).rgb;
    float3 b = gTexture.Sample(gSampler, uv + float2( 0,  y)).rgb;
    float3 c = gTexture.Sample(gSampler, uv + float2( x,  y)).rgb;

    float3 d = gTexture.Sample(gSampler, uv + float2(-x,  0)).rgb;
    float3 e = gTexture.Sample(gSampler, uv).rgb;
    float3 f = gTexture.Sample(gSampler, uv + float2( x,  0)).rgb;

    float3 g = gTexture.Sample(gSampler, uv + float2(-x, -y)).rgb;
    float3 h_s = gTexture.Sample(gSampler, uv + float2( 0, -y)).rgb;
    float3 i = gTexture.Sample(gSampler, uv + float2( x, -y)).rgb;

    float3 upsample = e * 4.0f;
    upsample += (b + d + f + h_s) * 2.0f;
    upsample += (a + c + g + i);
    upsample *= (1.0f / 16.0f);

    output.color = float32_t4(max(upsample, 0.0f), 1.0f);
    return output;
}
