cbuffer CBTransform : register(b0)
{
    row_major float4x4 wvp;     // 인스턴싱 경로에선 viewProj만 들어 있음
    row_major float4x4 world;
    float3 cameraPos;
    float  pad;
};

struct InstanceData                 // C++ InstanceData와 같은 배치 (80바이트)
{
    row_major float4x4 world;       // ★ row_major 필수 (C++이 행 단위로 저장)
    float  metallic;
    float  roughness;
    float2 pad;
};

cbuffer InstanceCB : register(b5)
{
    uint instanceOffset;
    uint3 padI;
};

StructuredBuffer<InstanceData> gInstances : register(t9);   // C++ VSSetShaderResources(9, ...)

float4 VSMain(float3 pos : POSITION, uint instanceID : SV_InstanceID) : SV_Position
{
    float4 worldPos = mul(float4(pos, 1.0f), gInstances[instanceID + instanceOffset].world);
    return mul(worldPos, wvp);      // 월드 → 광원 클립
}

float4 PSMain() : SV_Target { return 0; }