static const float PI = 3.14159265f;

cbuffer CBRough : register(b1)
{
    float roughness;      // 지금 굽는 밉의 roughness (C++ 바깥 루프에서 넣음)
    float3 padR;
};

cbuffer CBFace : register(b0)
{
    float3 faceForward; float pad0;   // 이 면이 바라보는 방향 (예: +X 면이면 (1,0,0))
    float3 faceRight;   float pad1;   // 이 면에서 u가 커지는 방향
    float3 faceUp;      float pad2;   // 이 면에서 "위쪽" 방향
};

TextureCube  envMap  : register(t0);  // 원본 환경 큐브맵 (C++의 env.cubeSRV)
SamplerState envSamp : register(s0);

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

float3 DirFromFace(float2 uv, float3 forward, float3 right, float3 up)
{
    float2 p = uv * 2.0f - 1.0f;
    return normalize(forward + p.x * right + (-p.y) * up);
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
    float3 N = DirFromFace(i.uv, faceForward, faceRight, faceUp);
    float3 V = N;                  // split-sum 가정: N = V = R
    float a = roughness * roughness;

    const uint SAMPLE_COUNT = 1024u;
    float3 sum = 0;
    float weight = 0;
    for (uint k = 0; k < SAMPLE_COUNT; ++k)
    {
        float3 H = ImportanceSampleGGX(Hammersley(k, SAMPLE_COUNT), N, a);
        float3 L = normalize(2.0f * dot(V, H) * H - V);   // V를 H에 대해 반사 = 빛이 들어오는 방향
        float NdotL = saturate(dot(N, L));
        if (NdotL > 0.0f)
        {
            sum += envMap.SampleLevel(envSamp, L, 0).rgb * NdotL;
            weight += NdotL;
        }
    }
    return float4(sum / weight, 1.0f);
}