struct VSInput  { float3 pos : POSITION; float2 uv : TEXCOORD0; float3 normal : NORMAL; float3 tangent : TANGENT; };
struct VSOutput { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float3 normal : TEXCOORD1; float3 worldPos : TEXCOORD2; float3 tangent : TEXCOORD3; float4 lightPos : TEXCOORD4; nointerpolation float2 mr : TEXCOORD5;};

Texture2D    gTex  : register(t0);   // SRV가 연결될 슬롯 t0
SamplerState gSamp : register(s0);   // 샘플러가 연결될 슬롯 s0
Texture2D gNormalTex : register(t1);   // C++ 슬롯 1과 대응. 샘플러는 gSamp(s0)를 그대로 사용

cbuffer CBTransform : register(b0) // C++의 슬롯 0과 대응
{
    row_major float4x4 wvp;
    row_major float4x4 world;   // C++ 쪽 순서와 같아야 해요
    float3 cameraPos;   // C++ 필드와 같은 순서
    float  pad;
    row_major float4x4 lightViewProj;
};

cbuffer CBMaterial : register(b1)
{
    float metallic;
    float roughness;
    float useAlbedoTex;
    float useNormalMap;
};

cbuffer CBInstance : register(b5)
{
    uint instanceOffset;
    uint3 padI;
}

struct InstanceData                 // C++ InstanceData와 같은 배치 (80바이트)
{
    row_major float4x4 world;       // ★ row_major 필수 (C++이 행 단위로 저장)
    float  metallic;
    float  roughness;
    float2 pad;
};
StructuredBuffer<InstanceData> gInstances : register(t9);   // C++ VSSetShaderResources(9, ...)

TextureCube gEnv : register(t2);   // 원본 환경 큐브맵 (C++ t2). Texture2D가 아니라 TextureCube
TextureCube gIrr : register(t3);   // 구운 irradiance 큐브맵 (C++ t3)
TextureCube gPref : register(t4);   // 구운 prefilter 큐브맵 (C++ t4)
Texture2D gBrdf : register(t5);   // 구운 brdf lut 큐브맵 (C++ t5)
Texture2D gShadow : register(t6); // shadow 맵 (C++ t6)
SamplerState gLinear : register(s1);   // IBL 조회용
SamplerComparisonState gShadowCmp : register(s2);   // 일반 SamplerState와 타입이 다름

VSOutput VSMain(VSInput input, uint instanceId : SV_InstanceID)
{
    InstanceData inst = gInstances[instanceId + instanceOffset];
    VSOutput output;
    output.worldPos = mul(float4(input.pos, 1.0f), inst.world).xyz;
    output.pos = mul(float4(output.worldPos, 1.0f), wvp);
    output.uv = input.uv;
    output.normal = mul(input.normal, inst.world).xyz;
    output.lightPos = mul(float4(output.worldPos, 1.0f), lightViewProj);
    output.tangent = mul(float4(input.tangent, 0.0f), inst.world).xyz;
    output.mr = float2(inst.metallic, inst.roughness);
    return output;
}

float4 PSMain(VSOutput input) : SV_Target
{
    float instMetallic  = input.mr.x;
    float instRoughness = input.mr.y;
    
    // ── 준비: 법선 (노멀맵) ──
    float3 raw = gNormalTex.Sample(gSamp, input.uv).rgb;   // 0~1로 읽힌 텍스처 색
    float3 N0 = normalize(input.normal);
    float3 T = normalize(input.tangent);
    T = normalize(T - dot(T, N0) * N0);
    float3 B = cross(N0, T);
    
    float3 nTS = raw * 2 - 1.0f;
    
    // 법선: 노멀맵 적용 전(메시 법선)과 적용 후를 useNormalMap으로 섞은 뒤 normalize
    float3 N = normalize(lerp(N0, nTS.x * T + nTS.y * B + nTS.z * N0, useNormalMap));

    // ── 준비: 방향 벡터, 알베도, F0 (직접광·간접광 공통) ──
    float3 L = normalize(-float3(-1.0f, -1.0f, 1.5f));       // 빛이 가는 방향 (-1,-1,1.5)의 반대 = 표면에서 광원 쪽
    
    float3 V = normalize(cameraPos - input.worldPos);   // 표면 점에서 카메라 쪽
    float3 R = reflect(-L, N);                          // 빛이 표면에 맞고 튕겨 나가는 방향 (들어오는 빛 -L을 N 기준으로 반사)
    float4 tex = gTex.Sample(gSamp, input.uv);
    
    // 알베도: 텍스처 색과 회색 상수(0.8)를 useAlbedoTex로 섞기
    float3 albedo = lerp(float3(0.8, 0.8, 0.8), tex, useAlbedoTex);    
    float3 F0 = lerp(0.04f, albedo, instMetallic);       // 정면에서 볼 때의 반사율: 비금속은 0.04, 금속은 알베도 색, 그 사이는 metallic으로 섞기

    // ── 직접광: 반사 (Cook-Torrance, D·F·G) ──
    float3 H = normalize(L + V);                     // L과 V의 중간 방향
    float cosTheta = saturate(dot(H, V));
    float3 F = F0 + (1 - F0) * pow(1.0 - cosTheta, 5.0); // Schlick
    
    static const float PI = 3.14159265f;

    float rough = max(instRoughness, 0.05f);                 // 0이면 나눗셈이 터져서 하한을 둬요 (실무 관례)
    float a  = rough * rough;                            // α
    float a2 = a * a;                                    // α²
    float NdotH = saturate(dot(N, H));                   // N은 노멀 맵으로 만든 그 N
    float denom = pow(NdotH, 2) * (a2 - 1) + 1;          // (N·H)² · (α²−1) + 1
    float D = a2 / (PI * denom * denom);
    
    float NdotL = saturate(dot(N, L));
    float NdotV = saturate(dot(N, V));
    float k = (instRoughness + 1) * (instRoughness + 1) / 8;    // (roughness + 1)² / 8
    float G1L = NdotL / (NdotL * (1.0f - k) + k);
    float G1V = NdotV / (NdotV * (1.0f - k) + k);
    float G = G1L * G1V;

    float3 spec = (D * F * G) / max(4.0f * NdotL * NdotV, 0.001f);

    // ── 직접광: 확산 ──
    float3 kD = (1.0f - F) * (1.0f - instMetallic);         // 확산으로 가는 몫 (반사되고 남은 빛 1-F, 금속은 확산이 없어서 metallic=1이면 0)
    float3 diffuse = kD * albedo / PI;                  // /π는 확산을 에너지 보존에 맞추는 값

    float3 lightColor = float3(3.0f, 3.0f, 3.0f);       // 광원 세기 (눈에 맞춰 조절하는 값이에요)
    float lightIntensity = 1.0f;
    float3 direct = (diffuse + spec) * lightColor * NdotL * lightIntensity;
    
    // ── 간접광: 확산 ──
    float3 F_amb = F0 + (max(1.0f - instRoughness, F0) - F0) * pow(1.0f - NdotV, 5.0f);
    float3 kD_amb = (1.0f - F_amb) * (1.0f - instMetallic);
    float3 irradiance = gIrr.Sample(gLinear, N).rgb;
    float3 diffIBL = kD_amb * irradiance * albedo;

    // ── 간접광: 반사 ──
    float3 Renv = reflect(-V, N);                                         // 조회 키 = R
    float3 prefColor = gPref.SampleLevel(gLinear, Renv, instRoughness * 4.0f).rgb;   // roughness → 밉 (밉 5개라 최대 4)
    float2 ab = gBrdf.Sample(gLinear, float2(NdotV, instRoughness)).rg;       // LUT: 가로 NdotV, 세로 roughness
    float3 specIBL = prefColor * (F0 * ab.x + ab.y);                      // split-sum

    float3 ambient = diffIBL + specIBL;

    // ── 그림자 기본 ──
    float3 ndc = (input.lightPos / input.lightPos.w).xyz;
    float2 uv  = float2(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f);
    static const float bias = 0.001f;   // 깊이를 이만큼 봐줌
    
    // float mapDepth = gShadow.SampleLevel(gSamp, uv, 0).r;   // gSamp는 POINT. 선형 보간하면 4-1에서 본 '실재하지 않는 깊이'가 됨
    // float shadow = (mapDepth < ndc.z - bias) ? 1.0f : 0.0f;
    //
    // if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f)
    //     shadow = 0.0f;
    
    // ── 그림자 PCF ──
    static const float texel = 1.0f / 2048.0f;
    float lit = 0.0f;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            lit += gShadow.SampleCmpLevelZero(gShadowCmp, uv + float2(x, y) * texel, ndc.z - bias);
    lit /= 9.0f;
    float shadow = 1.0f - lit;
    
    // ── 합치기: 직접광 + 간접광 ──
    float3 color = direct * (1-shadow) + ambient;
    return float4(color, 1.0f);
}

