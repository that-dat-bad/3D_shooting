struct VertexInput
{
    float32_t4 position : POSITION0;
    float2 texcoord : TEXCOORD0;
    float32_t3 normal : NORMAL0;
    float32_t4 weight : WEIGHT0;
    int4 indices : BLENDINDICES0;
};

struct VertexOutput
{
    float32_t4 position : SV_POSITION;
    float2 texcoord : TEXCOORD0;
    float32_t3 normal : NORMAL0;
    float32_t3 worldPosition : WORLDPOSITION0;
};

struct Material
{
    float32_t4 color;
    int enableLighting;
    float shininess;               // < 50: 海モード, >= 50: 川モード
    float environmentCoefficient;
    float specularIntensity;
    float32_t3 emissiveColor;
    float emissiveIntensity;       // timeSec として使用
    matrix uvTransform;
};

struct TransformationMatrix
{
    matrix WVP;
    matrix World;
    matrix WorldInverseTranspose;
};

ConstantBuffer<Material> gMaterial : register(b0);
ConstantBuffer<TransformationMatrix> gTransformationMatrix : register(b1);

VertexOutput main(VertexInput input)
{
    VertexOutput output;

    float4 worldPos = mul(input.position, gTransformationMatrix.World);
    float3 worldNormal = normalize(mul(input.normal, (float3x3)gTransformationMatrix.WorldInverseTranspose));

    output.worldPosition = worldPos.xyz;
    output.normal = worldNormal;
    output.texcoord = input.texcoord;
    output.position = mul(input.position, gTransformationMatrix.WVP);
    return output;
}
