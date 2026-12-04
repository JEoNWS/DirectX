struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Texture2D    gSrc    : register(t8);   // ldr.srv (톤 매핑 결과)
SamplerState gLinear : register(s1);

cbuffer CBFxaa : register(b4)
{
    float2 rcpFrame;
    float  enabled;
    float  padF;
};

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv  = uv;                        // 0~1 화면 좌표
    return o;
}

float Luma(float3 c)   // 선형 색 → 눈이 느끼는 밝기에 가깝게 (sqrt로 대략 감마)
{
    return sqrt(dot(c, float3(0.299, 0.587, 0.114)));
}

float3 Tap(float2 uv) { return gSrc.SampleLevel(gLinear, uv, 0).rgb; }

float4 PSMain(VSOut i) : SV_Target
{
    float3 rgbM = Tap(i.uv);
    if (enabled < 0.5) return float4(rgbM, 1);

    float2 px = rcpFrame;
    float lumaNW = Luma(Tap(i.uv + float2(-1, -1) * px));
    float lumaNE = Luma(Tap(i.uv + float2( 1, -1) * px));
    float lumaSW = Luma(Tap(i.uv + float2(-1,  1) * px));
    float lumaSE = Luma(Tap(i.uv + float2( 1,  1) * px));
    float lumaM  = Luma(rgbM);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));

    // ── 엣지 판정──
    // 대비(lumaMax - lumaMin)가 max(0.0312, lumaMax * 0.125)보다 작으면
    // 엣지가 아니므로 rgbM을 그대로 반환
    if (lumaMax - lumaMin < max(0.0312, lumaMax * 0.125))
        return float4(rgbM, 1);

    // ── 방향 ──
    float2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));   // 위아래 밝기 차 → 가로 경계 → x로 섞기
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));   // 좌우 밝기 차 → 세로 경계 → y로 섞기
    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * 0.25 * (1.0 / 8.0), 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, -8.0, 8.0) * px;       // 최대 8픽셀까지

    // ── 섞기: 가까운 2탭(A), 넓은 4탭(B) ──
    float3 rgbA = 0.5 * (Tap(i.uv + dir * (1.0 / 3.0 - 0.5)) + Tap(i.uv + dir * (2.0 / 3.0 - 0.5)));
    float3 rgbB = rgbA * 0.5 + 0.25 * (Tap(i.uv + dir * -0.5) + Tap(i.uv + dir * 0.5));
    float lumaB = Luma(rgbB);
    if (lumaB < lumaMin || lumaB > lumaMax) return float4(rgbA, 1);   // 넓게 섞다 경계를 넘었으면 좁은 쪽
    return float4(rgbB, 1);
}