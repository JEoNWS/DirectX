struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Texture2D    gHdr    : register(t6);   // 읽을 원본 (hdr.rt.srv)
SamplerState gLinear : register(s1);   // Environment가 루프 밖에서 1번 연결해 둔 선형·CLAMP 샘플러 재사용

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv  = uv;                        // 새로 추가: 0~1 화면 좌표
    return o;
}

float4 PSMain(VSOut i) : SV_Target
{
    float3 c = gHdr.Sample(gLinear, i.uv).rgb;
    c = max(c - float3(1.0, 1.0, 1.0), 0.0);
    
    return float4(c, 1);
}