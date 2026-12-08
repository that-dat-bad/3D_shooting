#include "FullScreen.hlsli"

Texture2D<float32_t4> gTexture : register(t0);
SamplerState gSampler : register(s0);

struct PostEffectParams {
    int32_t kernelSize; // 1: ACES Filmic ON, 0: Linear Clamp OFF
    float intensity;    // exposure
    float dirX;
    float dirY;
    float time;
    float3 colorTint;
};
ConstantBuffer<PostEffectParams> gParams : register(b0);

struct PixelShaderOutput {
    float32_t4 color : SV_TARGET0;
};

// Narkowicz (2015) ACES Filmic Tone Mapping 近似
float3 ACESFilm(float3 x) {
    const float a = 2.51f;
    const float b = 0.03f;
    const float c = 2.43f;
    const float d = 0.59f;
    const float e = 0.14f;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

PixelShaderOutput main(VertexShaderOutput input) {
    PixelShaderOutput output;

    float32_t4 baseColor = gTexture.Sample(gSampler, input.texcoord);
    float3 hdr = baseColor.rgb;
    if (any(isnan(hdr)) || any(isinf(hdr))) {
        hdr = float3(0.0f, 0.0f, 0.0f);
    }
    hdr = max(hdr, 0.0f);

    float exposure = max(gParams.intensity, 0.01f);
    float3 exposed = hdr * exposure;
    float3 mapped = (gParams.kernelSize != 0) ? ACESFilm(exposed) : saturate(exposed);

    // 出力先は R8G8B8A8_UNORM_SRGB のためハードウェアで自動 sRGB エンコードされる
    output.color = float32_t4(mapped, baseColor.a);
    return output;
}
