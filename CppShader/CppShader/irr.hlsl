static const float PI = 3.14159265f;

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

float3 ConvolveIrradiance(float3 N)
{
    float3 upRef = (abs(N.y) < 0.999f) ? float3(0, 1, 0) : float3(1, 0, 0);
    float3 T = normalize(cross(upRef, N));
    float3 B = cross(N, T);

    const int PHI_STEPS = 64, THETA_STEPS = 16;
    float3 sum = 0;
    float count = 0;
    for (int i = 0; i < PHI_STEPS; ++i)
    {
        float phi = (i + 0.5f) / PHI_STEPS * 2.0f * PI;
        for (int j = 0; j < THETA_STEPS; ++j)
        {
            float theta = (j + 0.5f) / THETA_STEPS * 0.5f * PI;
            float3 ts  = float3(sin(theta) * cos(phi), sin(theta) * sin(phi), cos(theta));
            float3 dir = ts.x * T + ts.y * B + ts.z * N;
            sum += envMap.SampleLevel(envSamp, dir, 0).rgb * cos(theta) * sin(theta);
            count += 1.0f;
        }
    }
    return PI * sum / count;
}

#define COPY_TEST 0   // 1이면 적분 없이 환경 색을 그대로 복사 (면 방향 검증용)

float4 PSMain(VSOut i) : SV_Target
{
    float3 N = DirFromFace(i.uv, faceForward, faceRight, faceUp);

#if COPY_TEST
    return float4(envMap.SampleLevel(envSamp, N, 0).rgb, 1.0f);   // 적분 없이 그 방향 색만 복사
#endif

    return float4(ConvolveIrradiance(N), 1.0f);
}