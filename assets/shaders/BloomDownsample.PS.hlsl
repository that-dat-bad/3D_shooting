#include "FullScreen.hlsli"

Texture2D<float32_t4> gTexture : register(t0);
SamplerState gSampler : register(s0);

struct PostEffectParams {
    int32_t kernelSize;
    float intensity;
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
    float x = texelSize.x;
    float y = texelSize.y;
    float2 uv = input.texcoord;

    // Jimenez (Call of Duty: Advanced Warfare) 13タップ ダウンサンプリング
    float3 a = gTexture.Sample(gSampler, uv + float2(-2.0f * x,  2.0f * y)).rgb;
    float3 b = gTexture.Sample(gSampler, uv + float2( 0.0f,      2.0f * y)).rgb;
    float3 c = gTexture.Sample(gSampler, uv + float2( 2.0f * x,  2.0f * y)).rgb;

    float3 d = gTexture.Sample(gSampler, uv + float2(-2.0f * x,  0.0f)).rgb;
    float3 e = gTexture.Sample(gSampler, uv).rgb;
    float3 f = gTexture.Sample(gSampler, uv + float2( 2.0f * x,  0.0f)).rgb;

    float3 g = gTexture.Sample(gSampler, uv + float2(-2.0f * x, -2.0f * y)).rgb;
    float3 h_s = gTexture.Sample(gSampler, uv + float2( 0.0f,    -2.0f * y)).rgb;
    float3 i = gTexture.Sample(gSampler, uv + float2( 2.0f * x, -2.0f * y)).rgb;

    float3 j = gTexture.Sample(gSampler, uv + float2(-1.0f * x,  1.0f * y)).rgb;
    float3 k = gTexture.Sample(gSampler, uv + float2( 1.0f * x,  1.0f * y)).rgb;
    float3 l = gTexture.Sample(gSampler, uv + float2(-1.0f * x, -1.0f * y)).rgb;
    float3 m = gTexture.Sample(gSampler, uv + float2( 1.0f * x, -1.0f * y)).rgb;

    float3 downsample = e * 0.125f;
    downsample += (a + c + g + i) * 0.03125f;
    downsample += (b + d + f + h_s) * 0.0625f;
    downsample += (j + k + l + m) * 0.125f;

    output.color = float32_t4(max(downsample, 0.0f), 1.0f);
    return output;
}
