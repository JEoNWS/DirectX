// pbr.hlsl과 같은 입력 구조체 → 475줄에서 이미 연결한 입력 레이아웃을 그대로 공유
struct VSInput  { float3 pos : POSITION; float2 uv : TEXCOORD0; float3 normal : NORMAL; float3 tangent : TANGENT; };
struct VSOutput { float4 pos : SV_POSITION; float3 dir : TEXCOORD0; };

cbuffer CBTransform : register(b0) { row_major float4x4 wvp; };   // CBTransform의 맨 앞 wvp만 씀
TextureCube  gEnv    : register(t2);   // 원본 큐브맵
SamplerState gLinear : register(s1);

VSOutput VSMain(VSInput input)
{
    VSOutput o;
    float4 clip = mul(float4(input.pos, 1.0f), wvp);
    clip.z = clip.w;
    o.pos = clip;
    o.dir = input.pos;   // 큐브 중심(=카메라)에서 이 정점 쪽 방향
    return o;
}

float4 PSMain(VSOutput input) : SV_Target
{
    return float4(gEnv.Sample(gLinear, normalize(input.dir)).rgb, 1.0f);
}