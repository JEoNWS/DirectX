static const float PI = 3.14159265f;

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID)   // id: GPU가 주는 정점 번호 0,1,2 (버퍼에서 읽는 값 아님)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);          // id0→(0,0), id1→(2,0), id2→(0,2)
    o.uv  = uv;
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

// 0~1 사이에 고르게 퍼진 2D 점 N개를 만드는 표준 수열 (무작위보다 빈틈이 적음)
float RadicalInverse(uint bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10f;
}
float2 Hammersley(uint i, uint n) { return float2(float(i) / float(n), RadicalInverse(i)); }

// 2D 점 하나 → GGX 분포를 따르는 하프 벡터 H (roughness가 작을수록 N 근처로 몰림)
float3 ImportanceSampleGGX(float2 Xi, float3 N, float a)
{
    float phi = 2.0f * PI * Xi.x;
    float cosTheta = sqrt((1.0f - Xi.y) / (1.0f + (a * a - 1.0f) * Xi.y));
    float sinTheta = sqrt(1.0f - cosTheta * cosTheta);
    float3 Hts = float3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);

    float3 upRef = (abs(N.z) < 0.999f) ? float3(0, 0, 1) : float3(1, 0, 0);
    float3 T = normalize(cross(upRef, N));
    float3 B = cross(N, T);
    return normalize(Hts.x * T + Hts.y * B + Hts.z * N);
}

float4 PSMain(VSOut i) : SV_Target
{
    float NdotV     = max(i.uv.x, 0.001f);   // 가로축 = N·V (0이면 나눗셈 문제라 하한)
    float roughness = i.uv.y;                // 세로축 = roughness
    float a = roughness * roughness;

    float3 N = float3(0, 0, 1);                              // 표면을 z축으로 고정
    float3 V = float3(sqrt(1.0f - NdotV * NdotV), 0, NdotV); // N과 각도가 NdotV인 V

    float k = a / 2.0f;                      // IBL용 G의 k (직접광의 (r+1)²/8과 다름)
    float A = 0, B = 0;
    const uint SAMPLE_COUNT = 1024u;
    for (uint s = 0; s < SAMPLE_COUNT; ++s)
    {
        float3 H = ImportanceSampleGGX(Hammersley(s, SAMPLE_COUNT), N, a);
        float3 L = normalize(2.0f * dot(V, H) * H - V);

        float NdotL = saturate(L.z);
        float NdotH = saturate(H.z);
        float VdotH = saturate(dot(V, H));
        if (NdotL > 0.0f)
        {
            float G = (NdotV / (NdotV * (1 - k) + k)) * (NdotL / (NdotL * (1 - k) + k));
            float G_Vis = G * VdotH / (NdotH * NdotV);
            float Fc = pow(1.0f - VdotH, 5.0f);   // Schlick의 (1-cos)^5 부분
            A += (1.0f - Fc) * G_Vis;             // F0에 곱해질 몫
            B += Fc * G_Vis;                      // F0와 무관하게 더해질 몫
        }
    }
    return float4(A / SAMPLE_COUNT, B / SAMPLE_COUNT, 0, 1);
}