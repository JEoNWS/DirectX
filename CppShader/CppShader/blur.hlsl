struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Texture2D    gSrc    : register(t7);
SamplerState gLinear : register(s1);

cbuffer CBBlur : register(b3)      // b0·b1은 루프 밖 고정, b2는 cbPost라 b3
{
    float2 texelDir;               // 한 칸 이동량: 가로면 (1/640, 0), 세로면 (0, 1/360)
    float2 padB;
};

static const float w[5] = { 0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216 };
// w[0] = 가운데, w[1~4] = 양옆으로 1~4칸 (좌우 대칭이라 5개로 9칸을 커버, 합 ≈ 1)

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
    float3 sum = gSrc.Sample(gLinear, i.uv).rgb * w[0];
    for (int k = 1; k <=4; ++k)
    {
        sum += gSrc.Sample(gLinear, i.uv + texelDir * k).rgb * w[k];
        sum += gSrc.Sample(gLinear, i.uv - texelDir * k).rgb * w[k];
    }
    
    return float4(sum, 1);
}