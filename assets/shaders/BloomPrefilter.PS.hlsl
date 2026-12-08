#include "FullScreen.hlsli"

Texture2D<float32_t4> gTexture : register(t0);
SamplerState gSampler : register(s0);

struct PostEffectParams {
    int32_t kernelSize;
    float intensity;
    float dirX;
    float dirY; // 輝度しきい値 (threshold)
    float time;
    float3 colorTint;
};
ConstantBuffer<PostEffectParams> gParams : register(b0);

struct PixelShaderOutput {
    float32_t4 color : SV_TARGET0;
};

float3 SafeHDR(float3 c) {
    if (any(isnan(c)) || any(isinf(c))) {
        return float3(0.0f, 0.0f, 0.0f);
    }
    return clamp(c, 0.0f, 64.0f);
}

float KarisWeight(float3 c) {
    float lum = dot(c, float3(0.2125f, 0.7154f, 0.0721f));
    return 1.0f / (1.0f + lum);
}

float3 ExtractBloom(float3 c, float threshold, float knee) {
    c = SafeHDR(c);
    float br = max(c.r, max(c.g, c.b));
    float soft = clamp(br - threshold + knee, 0.0f, 2.0f * knee);
    soft = (soft * soft) / (4.0f * knee + 1e-5f);
    float contrib = max(soft, br - threshold) / max(br, 1e-5f);
    return max(c * contrib, 0.0f);
}

PixelShaderOutput main(VertexShaderOutput input) {
    PixelShaderOutput output;

    uint w = 1280;
    uint h = 720;
    gTexture.GetDimensions(w, h);
    float2 texelSize = 1.0f / max(float2(w, h), float2(1.0f, 1.0f));

    float threshold = max(gParams.dirY, 0.0f);
    float knee = max(threshold * 0.5f, 0.1f);

    float3 s0 = ExtractBloom(gTexture.Sample(gSampler, input.texcoord + texelSize * float2(-0.5f, -0.5f)).rgb, threshold, knee);
    float3 s1 = ExtractBloom(gTexture.Sample(gSampler, input.texcoord + texelSize * float2( 0.5f, -0.5f)).rgb, threshold, knee);
    float3 s2 = ExtractBloom(gTexture.Sample(gSampler, input.texcoord + texelSize * float2(-0.5f,  0.5f)).rgb, threshold, knee);
    float3 s3 = ExtractBloom(gTexture.Sample(gSampler, input.texcoord + texelSize * float2( 0.5f,  0.5f)).rgb, threshold, knee);

    float w0 = KarisWeight(s0);
    float w1 = KarisWeight(s1);
    float w2 = KarisWeight(s2);
    float w3 = KarisWeight(s3);
    float weightSum = max(w0 + w1 + w2 + w3, 1e-5f);

    float3 result = (s0 * w0 + s1 * w1 + s2 * w2 + s3 * w3) / weightSum;
    output.color = float32_t4(min(result, 64.0f), 1.0f);
    return output;
}
