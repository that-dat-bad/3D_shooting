struct PixelShaderOutput
{
    float32_t4 color : SV_TARGET;
};

struct Material
{
    float32_t4 color;
    int enableLighting;
    float shininess;               // < 50: 海モード, >= 50: 川モード
    float environmentCoefficient;
    float specularIntensity;
    float32_t3 emissiveColor;
    float emissiveIntensity;       // timeSec
    matrix uvTransform;
};

struct DirectionalLight
{
    float32_t4 color;
    float32_t3 direction;
    float intensity;
};

struct LightingSettings
{
    int shadingModel;
    int specularModel;
    int lightType;
    float padding;
    float32_t3 cameraPosition;
    float emissiveIntensityScale;
};

ConstantBuffer<Material> gMaterial : register(b0);
ConstantBuffer<DirectionalLight> gDirectionalLight : register(b2);
ConstantBuffer<LightingSettings> gLightingSettings : register(b3);

Texture2D<float32_t4> gTexture : register(t0);     // shore_sdf.png または汎用テクスチャ
TextureCube<float32_t4> gEnvTexture : register(t1);
SamplerState gSampler : register(s0);

struct PixelInput
{
    float32_t4 position : SV_POSITION;
    float32_t2 texcoord : TEXCOORD0;
    float32_t3 normal : NORMAL0;
    float32_t3 worldPosition : WORLDPOSITION0;
};

float Hash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float ValueNoise2D(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = Hash21(i);
    float b = Hash21(i + float2(1.0f, 0.0f));
    float c = Hash21(i + float2(0.0f, 1.0f));
    float d = Hash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float3 EvaluateCascadeWaveNormal(float2 xz, float timeSec)
{
    const float2 dirs[4] = {
        float2(0.866f, 0.500f),
        float2(0.422f, -0.906f),
        float2(-0.707f, 0.707f),
        float2(0.965f, -0.258f)
    };
    const float freqs[4] = { 0.018f, 0.037f, 0.082f, 0.175f };
    const float amps[4]  = { 0.85f,  0.42f,  0.18f,  0.07f };
    const float speeds[4]= { 1.15f,  1.65f,  2.40f,  3.20f };

    float dx = 0.0f;
    float dz = 0.0f;

    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        float phase = dot(xz, dirs[i]) * freqs[i] + timeSec * speeds[i];
        float deriv = amps[i] * freqs[i] * cos(phase);
        dx += deriv * dirs[i].x;
        dz += deriv * dirs[i].y;
    }

    return normalize(float3(-dx, 1.0f, -dz));
}

float3 ComputeMicroWaveNormal(float2 uv, float timeSec, float strength)
{
    float e = 0.15f;
    float h0 = ValueNoise2D(uv * 0.18f + float2(timeSec * 0.45f, timeSec * 0.25f))
             + 0.5f * ValueNoise2D(uv * 0.43f - float2(timeSec * 0.65f, -timeSec * 0.35f));
    float hx = ValueNoise2D((uv + float2(e, 0.0f)) * 0.18f + float2(timeSec * 0.45f, timeSec * 0.25f))
             + 0.5f * ValueNoise2D((uv + float2(e, 0.0f)) * 0.43f - float2(timeSec * 0.65f, -timeSec * 0.35f));
    float hz = ValueNoise2D((uv + float2(0.0f, e)) * 0.18f + float2(timeSec * 0.45f, timeSec * 0.25f))
             + 0.5f * ValueNoise2D((uv + float2(0.0f, e)) * 0.43f - float2(timeSec * 0.65f, -timeSec * 0.35f));
    float dx = (hx - h0) / e;
    float dz = (hz - h0) / e;
    return normalize(float3(-dx * strength, 1.0f, -dz * strength));
}

PixelShaderOutput main(PixelInput input)
{
    PixelShaderOutput output;

    float timeSec = gMaterial.emissiveIntensity;
    bool isRiver = (gMaterial.emissiveColor.x > 0.5f);

    float3 camVec = gLightingSettings.cameraPosition - input.worldPosition;
    float distToCam = length(camVec);
    float3 V = (distToCam > 0.001f) ? (camVec / distToCam) : float3(0.0f, 1.0f, 0.0f);
    float3 L = normalize(-gDirectionalLight.direction);
    if (length(gDirectionalLight.direction) < 0.001f)
    {
        L = normalize(float3(0.5f, 0.8f, 0.4f));
    }

    float3 N;
    float3 waterBodyColor;
    float foam = 0.0f;
    float alpha = 0.92f;

    if (isRiver)
    {
        // Dagor 式 2相フェーズシフト Flowmap スクロール
        float flowSpeed = 0.42f;
        float phase0 = frac(timeSec * flowSpeed);
        float phase1 = frac(timeSec * flowSpeed + 0.5f);
        float blendW = abs(2.0f * phase0 - 1.0f);

        float2 uv0 = float2(input.texcoord.x * 3.0f, input.texcoord.y * 2.0f - phase0 * 2.0f);
        float2 uv1 = float2(input.texcoord.x * 3.0f + 0.37f, input.texcoord.y * 2.0f - phase1 * 2.0f);

        float3 n0 = ComputeMicroWaveNormal(uv0 * 14.0f, timeSec * 0.3f, 0.38f);
        float3 n1 = ComputeMicroWaveNormal(uv1 * 14.0f, timeSec * 0.3f, 0.38f);
        N = normalize(lerp(n0, n1, blendW));

        // 岸辺の白泡とフェード
        float edgeDist = min(input.texcoord.x, 1.0f - input.texcoord.x);
        float bankMask = saturate(edgeDist / 0.14f);
        float foamNoise = lerp(ValueNoise2D(uv0 * 6.0f), ValueNoise2D(uv1 * 6.0f), blendW);
        foam = saturate((1.0f - bankMask) * foamNoise * 1.4f);

        waterBodyColor = lerp(float3(0.05f, 0.24f, 0.26f), float3(0.03f, 0.14f, 0.20f), bankMask);
        alpha = saturate(0.55f + 0.40f * bankMask);
    }
    else
    {
        // 海モード: LoadObjFileFast の V反転を戻して shore_sdf.png と地形海岸線を一致させる
        float2 rawUv = float2(input.texcoord.x, 1.0f - input.texcoord.y);
        float2 sdfUv = clamp(rawUv, float2(0.002f, 0.002f), float2(0.998f, 0.998f));
        float shoreDist = gTexture.Sample(gSampler, sdfUv).r;

        float outX = max(0.0f - rawUv.x, rawUv.x - 1.0f);
        float outY = max(0.0f - rawUv.y, rawUv.y - 1.0f);
        float outsideDist = max(outX, outY);
        float outerOceanMask = smoothstep(0.0f, 0.08f, outsideDist);
        shoreDist = lerp(shoreDist, 1.0f, outerOceanMask);

        // ピクセル単位でうねりと細波法線を合成（遠景はエイリアシング防止のため減衰）
        float waveDetailFade = saturate(1.0f - distToCam / 14000.0f);
        float3 macroN = EvaluateCascadeWaveNormal(input.worldPosition.xz, timeSec);
        float waveDamp = lerp(0.35f, 1.0f, saturate(shoreDist * 2.5f));
        float3 microN = ComputeMicroWaveNormal(input.worldPosition.xz * 0.22f, timeSec, 0.32f * waveDamp * waveDetailFade);
        float3 baseN = normalize(lerp(float3(0.0f, 1.0f, 0.0f), macroN, 0.85f * waveDetailFade));
        N = normalize(lerp(baseN, microN, 0.65f * waveDetailFade));

        // 水深グラデーション
        float3 shallowCol = float3(0.06f, 0.32f, 0.36f);
        float3 deepCol    = float3(0.015f, 0.065f, 0.14f);
        waterBodyColor = lerp(shallowCol, deepCol, saturate(shoreDist * 2.2f));

        // 岸辺の波打ち際白波
        float shoreWave = sin(shoreDist * 38.0f - timeSec * 2.4f) * 0.5f + 0.5f;
        float foamNoise = ValueNoise2D(input.worldPosition.xz * 0.04f + float2(timeSec * 0.2f, 0.0f));
        foam = saturate((1.0f - saturate(shoreDist / 0.16f)) * shoreWave * foamNoise * 1.6f);

        // 海面を完全不透明にし、水面下にある海底地形や10kmカリング境界の透けを防止
        alpha = 1.0f;
    }

    // Schlick フレネル
    float NdotV = saturate(dot(N, V));
    float fresnel = 0.02f + 0.98f * pow(1.0f - NdotV, 5.0f);

    // Skybox 環境反射
    float3 R = reflect(-V, N);
    R.y = abs(R.y);
    float3 skyReflect = gEnvTexture.Sample(gSampler, R).rgb;
    if (dot(skyReflect, skyReflect) < 0.001f)
    {
        skyReflect = float3(0.45f, 0.62f, 0.85f);
    }

    // 太陽スペキュラ・時間帯連動ライティング
    float3 H = normalize(L + V);
    float spec = pow(saturate(dot(N, H)), 180.0f) * 1.4f;
    float NdotL = saturate(dot(N, L));

    float dayFactor = saturate(gDirectionalLight.intensity * 1.3f);
    float3 waterAmbient = lerp(float3(0.05f, 0.07f, 0.12f), float3(0.22f, 0.28f, 0.36f), dayFactor);
    float3 litWater = waterBodyColor * (waterAmbient + gDirectionalLight.color.rgb * (NdotL * gDirectionalLight.intensity));
    float3 finalCol = lerp(litWater, skyReflect * lerp(0.18f, 1.0f, dayFactor), fresnel * 0.85f)
                    + gDirectionalLight.color.rgb * (spec * gDirectionalLight.intensity);
    finalCol = lerp(finalCol, float3(0.92f, 0.96f, 0.99f), foam * 0.75f);

    // Terrain.PS.hlsl と同じ大気遠景フォグを適用して地平線・地形と統一
    float fogFactor = saturate((distToCam - 1500.0f) / 22000.0f);
    fogFactor = pow(fogFactor, 1.4f);
    float3 fogColor = lerp(float3(0.05f, 0.06f, 0.10f), float3(0.18f, 0.24f, 0.34f), dayFactor);
    finalCol = lerp(finalCol, fogColor, fogFactor);

    output.color = float4(finalCol, alpha);
    return output;
}
