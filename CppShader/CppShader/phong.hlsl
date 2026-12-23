struct VSInput  { float3 pos : POSITION; float2 uv : TEXCOORD0; float3 normal : NORMAL; float3 tangent : TANGENT; };
struct VSOutput { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float3 normal : TEXCOORD1; float3 worldPos : TEXCOORD2; float3 tangent : TEXCOORD3; };

Texture2D    gTex  : register(t0);   // SRV가 연결될 슬롯 t0
SamplerState gSamp : register(s0);   // 샘플러가 연결될 슬롯 s0
Texture2D gNormalTex : register(t1);   // C++ 슬롯 1과 대응. 샘플러는 gSamp(s0)를 그대로 사용

cbuffer CBTransform : register(b0) // C++의 슬롯 0과 대응
{
    row_major float4x4 wvp;
    row_major float4x4 world;   // C++ 쪽 순서와 같아야 해요
    float3 cameraPos;   // C++ 필드와 같은 순서
    float  pad;
};

cbuffer CBMaterial : register(b1)
{
    float metallic;
    float roughness;
    float2 pad2;
};
TextureCube gEnv : register(t2);   // 큐브맵. Texture2D가 아니라 TextureCube

VSOutput VSMain(VSInput input)
{
    VSOutput output;
    output.pos = mul(float4(input.pos, 1.0f), wvp);
    output.uv = input.uv;
    output.normal = mul(input.normal, world).xyz;
    output.worldPos = mul(float4(input.pos, 1.0f), world).xyz;
    output.tangent = mul(float4(input.tangent, 0.0f), world).xyz;
    return output;
}

float4 PSMain(VSOutput input) : SV_Target
{
    float3 raw = gNormalTex.Sample(gSamp, input.uv).rgb;   // 0~1로 읽힌 텍스처 색
    float3 N0 = normalize(input.normal);
    float3 T = normalize(input.tangent);
    T = normalize(T - dot(T, N0) * N0);
    float3 B = cross(N0, T);
        
    float3 nTS = raw * 2 - 1.0f;
    float3 N = normalize(nTS.x * T + nTS.y * B + nTS.z * N0);
        
    float3 L = normalize(-float3(-1.0f, -1.0f, 1.5f));       // 빛이 가는 방향 (-1,-1,1.5)의 반대 = 표면에서 광원 쪽
    float diffuse = max(dot(N, L), 0.0f);
        
    float3 V = normalize(cameraPos - input.worldPos);   // 표면 점에서 카메라 쪽
    float3 R = reflect(-L, N);                          // 빛이 표면에 맞고 튕겨 나가는 방향 (들어오는 빛 -L을 N 기준으로 반사)
    float shininess = 4.0f;
    float spec = 0.0f;
    if (diffuse > 0.0f)                                 // 빛이 닿는 면만
    spec = pow(max(dot(R, V), 0.0f), shininess);
        
    float ambient = 0.1f;                                    // 빛이 안 닿는 면도 완전히 까맣지 않게 하는 최소 밝기
    float4 tex = gTex.Sample(gSamp, input.uv);
        
    return float4(tex.rgb * (ambient + diffuse) + spec, 1.0f);   // 하이라이트는 흰색
}