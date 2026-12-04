struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

Texture2D gHdr : register(t6);
Texture2D    gBloom  : register(t7);   // 블러 끝난 bloom.a (640×360)
SamplerState gLinear : register(s1);   // 해상도가 달라서 Load 대신 Sample

cbuffer CBPost : register(b2)
{
    float exposure;   // 노출 배율 (1 = 그대로)
    float mode;       // 0 = 톤 매핑 없이 잘림 (비교용), 1 = Reinhard
    float bloomStrength;
    float pad;
};

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = uv;
    return o;
}

float3 ACESApprox(float3 x)
{
    return saturate((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

float4 PSMain(VSOut i) : SV_Target
{
    // PS에서 SV_Position.xy = 픽셀 좌표 (예: 640.5, 360.5)
    // Load = 샘플러 없이 그 칸을 그대로 읽기 (화면과 1:1이라 보간 필요 없음)
    float3 hdr = gHdr.Load(int3(i.pos.xy, 0)).rgb;
    float3 bloom = gBloom.Sample(gLinear, i.uv).rgb * bloomStrength;
    float3 c = (hdr + bloom) * exposure; 
    if (mode == 1)
        c = c / (1 + c);
    else if (mode == 2)
        c = ACESApprox(c);
    return float4(c, 1);
}